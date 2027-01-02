#include "net/auth_session.h"
#include "config/nvs_store.h"

#include <Arduino.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <stdio.h>
#include <string.h>

namespace {

constexpr int      kMaxSessions      = 4;
constexpr uint32_t kSessionTtlMs     = 24u * 3600u * 1000u;
constexpr uint8_t  kMaxFailedLogins  = 5;
constexpr uint32_t kLockoutMs        = 30000u;

struct SessionSlot {
    bool     used;
    char     token[33];
    uint32_t last_seen_ms;
};

SemaphoreHandle_t g_auth_mutex     = nullptr;
SessionSlot       g_slots[kMaxSessions]{};
uint8_t           g_failed_count   = 0;
uint32_t          g_lockout_until  = 0;

bool constantTimeEq32(const char* a, const char* b) {
    uint8_t diff = 0;
    for (int i = 0; i < 32; ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

}  // namespace

namespace AuthSession {

bool init() {
    if (!g_auth_mutex) {
        g_auth_mutex = xSemaphoreCreateMutex();
    }
    return g_auth_mutex != nullptr;
}

bool loginWithPin(const char* pin, char* out_token, size_t out_size, uint32_t* retry_after_sec) {
    if (!out_token || out_size < 33 || !g_auth_mutex) return false;
    if (xSemaphoreTake(g_auth_mutex, pdMS_TO_TICKS(200)) != pdTRUE) return false;

    const uint32_t now_ms = millis();
    if (g_lockout_until != 0u) {
        if (static_cast<int32_t>(now_ms - g_lockout_until) < 0) {
            if (retry_after_sec) {
                *retry_after_sec = (g_lockout_until - now_ms + 999u) / 1000u;
            }
            xSemaphoreGive(g_auth_mutex);
            return false;
        }
        g_lockout_until = 0u;
    }

    if (!NvsStore::verifyPin(pin)) {
        ++g_failed_count;
        if (g_failed_count >= kMaxFailedLogins) {
            g_lockout_until = now_ms + kLockoutMs;
            g_failed_count  = 0;
            if (retry_after_sec) *retry_after_sec = kLockoutMs / 1000u;
        }
        xSemaphoreGive(g_auth_mutex);
        return false;
    }

    g_failed_count  = 0;
    g_lockout_until = 0;

    // Pick a free slot or evict oldest session (rollover-safe age comparison)
    int      target     = 0;
    uint32_t max_age_ms = 0;
    for (int i = 0; i < kMaxSessions; ++i) {
        if (!g_slots[i].used) {
            target = i;
            break;
        }
        const uint32_t age = now_ms - g_slots[i].last_seen_ms;
        if (age >= max_age_ms) {
            max_age_ms = age;
            target     = i;
        }
    }

    uint8_t rnd[16];
    esp_fill_random(rnd, sizeof(rnd));
    for (int i = 0; i < 16; ++i) {
        snprintf(g_slots[target].token + i * 2, 3, "%02x", rnd[i]);
    }
    g_slots[target].token[32]     = '\0';
    g_slots[target].used          = true;
    g_slots[target].last_seen_ms  = now_ms;

    memcpy(out_token, g_slots[target].token, 33);
    xSemaphoreGive(g_auth_mutex);
    return true;
}

bool validateToken(const char* token) {
    if (!token || strlen(token) != 32 || !g_auth_mutex) return false;
    if (xSemaphoreTake(g_auth_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return false;

    const uint32_t now_ms = millis();
    bool           valid  = false;
    for (int i = 0; i < kMaxSessions; ++i) {
        if (!g_slots[i].used) continue;
        if ((now_ms - g_slots[i].last_seen_ms) > kSessionTtlMs) {
            g_slots[i].used = false;
            continue;
        }
        if (constantTimeEq32(g_slots[i].token, token)) {
            g_slots[i].last_seen_ms = now_ms;
            valid                   = true;
            break;
        }
    }
    xSemaphoreGive(g_auth_mutex);
    return valid;
}

bool isRequestAuthorized(httpd_req_t* req, bool allow_query_token) {
    if (!req) return false;

    // 1. Check Authorization: Bearer <32-hex> (Flutter native app)
    char hdr[160]{};
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) == ESP_OK) {
        if (strncmp(hdr, "Bearer ", 7) == 0 && validateToken(hdr + 7)) {
            return true;
        }
    }

    // 2. Check Cookie: ... neko_sid=<32-hex> ... (strict name & 32-char boundary check)
    char cookie[256]{};
    if (httpd_req_get_hdr_value_str(req, "Cookie", cookie, sizeof(cookie)) == ESP_OK) {
        const char* cur = cookie;
        while ((cur = strstr(cur, "neko_sid=")) != nullptr) {
            const bool start_ok = (cur == cookie) || (cur[-1] == ' ') || (cur[-1] == ';');
            const char* val     = cur + 9;
            if (start_ok && strlen(val) >= 32) {
                const char end_ch = val[32];
                if (end_ch == '\0' || end_ch == ';' || end_ch == ' ') {
                    char tok[33]{};
                    memcpy(tok, val, 32);
                    tok[32] = '\0';
                    if (validateToken(tok)) {
                        return true;
                    }
                }
            }
            cur += 9;
        }
    }

    // 3. Optional ?token=<32-hex> query parameter ONLY on WS / MJPEG endpoints (prevents URL/log leaks on REST APIs)
    if (allow_query_token) {
        char qs[128]{};
        if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) == ESP_OK) {
            char tok[40]{};
            if (httpd_query_key_value(qs, "token", tok, sizeof(tok)) == ESP_OK) {
                if (validateToken(tok)) {
                    return true;
                }
            }
        }
    }
    return false;
}

void clearAllSessions() {
    if (!g_auth_mutex) return;
    if (xSemaphoreTake(g_auth_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
        memset(g_slots, 0, sizeof(g_slots));
        xSemaphoreGive(g_auth_mutex);
    }
}

}  // namespace AuthSession

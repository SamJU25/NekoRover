#include "config/nvs_store.h"
#include "core/shared_state.h"

#include <Arduino.h>
#include <Preferences.h>
#include <cstddef>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <math.h>
#include <mbedtls/sha256.h>
#include <stdio.h>
#include <string.h>

namespace {

constexpr const char* kNvsNamespace = "neko_cfg";
constexpr const char* kNvsKeyBlob   = "blob";
SemaphoreHandle_t     g_nvs_mutex       = nullptr;
bool                  g_nvs_dirty       = false;
bool                  g_nvs_force_flush = false;
uint32_t              g_nvs_dirty_ms    = 0;

uint32_t crc32Bytes(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            const uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

void hashPinSha256(const char* pin, uint8_t out_hash[32]) {
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    mbedtls_sha256_update(&ctx, reinterpret_cast<const unsigned char*>(pin), strlen(pin));
    mbedtls_sha256_finish(&ctx, out_hash);
    mbedtls_sha256_free(&ctx);
}

template <typename T>
T clampVal(T v, T lo, T hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

}  // namespace

NekoConfig makeDefaultConfig() {
    NekoConfig cfg{};
    cfg.magic              = NEKO_CONFIG_MAGIC;
    cfg.schema_ver         = NEKO_CONFIG_SCHEMA_VER;
    cfg.motor_trim_l       = 0;
    cfg.motor_trim_r       = 0;
    cfg.motor_invert_l     = 0;
    cfg.motor_invert_r     = 0;
    cfg.max_pwm_duty       = NEKO_HARD_MAX_PWM;  // 70% cap on 2S VBAT
    cfg.min_breakaway_pwm  = 330;
    cfg.accel_ms           = 180;
    cfg.turn90_ms          = 340;
    cfg.cliff_band_safe_mv = 550;
    cfg.cliff_band_r_mv    = 1450;
    cfg.cliff_band_l_mv    = 2500;
    cfg.cliff_enabled      = 1;
    cfg.tof_stop_mm        = 75;
    cfg.tof_slow_mm        = 300;
    cfg.tof_offset_mm      = 0;
    cfg.vbat_cal_mult      = 1.00f;
    cfg.mic_clap_thresh    = 2600;
    cfg.display_rotation   = 1;  // Landscape 280x240
    cfg.audio_volume       = 65;
    cfg.audio_mute         = 0;
    cfg.cam_res            = 1;  // QVGA
    cfg.cam_quality        = 14;
    cfg.cam_vflip          = 0;
    cfg.cam_hmirror        = 0;
    cfg.cam_brightness     = 0;
    cfg.cam_soft_sleep_ok  = 0;
    cfg.pin_initialized    = 0;
    cfg.affection          = 0.50f;
    cfg.trait_playful      = 0.50f;
    cfg.trait_cuddly       = 0.50f;
    cfg.trait_bold         = 0.50f;
    cfg.pet_count          = 0;
    cfg.voice_cmd_count    = 0;
    cfg.uptime_minutes     = 0;
    cfg.crc32              = 0;
    return cfg;
}

uint32_t computeConfigCrc32(const NekoConfig& cfg) {
    return crc32Bytes(reinterpret_cast<const uint8_t*>(&cfg), offsetof(NekoConfig, crc32));
}

void clampConfig(NekoConfig& cfg) {
    cfg.motor_trim_l      = clampVal<int8_t>(cfg.motor_trim_l, -20, 20);
    cfg.motor_trim_r      = clampVal<int8_t>(cfg.motor_trim_r, -20, 20);
    cfg.motor_invert_l    = cfg.motor_invert_l ? 1 : 0;
    cfg.motor_invert_r    = cfg.motor_invert_r ? 1 : 0;
    cfg.max_pwm_duty      = clampVal<uint16_t>(cfg.max_pwm_duty, 200, NEKO_HARD_MAX_PWM);
    cfg.min_breakaway_pwm = clampVal<uint16_t>(cfg.min_breakaway_pwm, 150, 500);
    cfg.accel_ms          = clampVal<uint16_t>(cfg.accel_ms, 60, 600);
    cfg.turn90_ms         = clampVal<uint16_t>(cfg.turn90_ms, 120, 1200);
    // Cliff ladder thresholds must be strictly increasing so every 4-state band stays reachable.
    cfg.cliff_band_safe_mv = clampVal<uint16_t>(cfg.cliff_band_safe_mv, 50, 2500);
    cfg.cliff_band_r_mv    = clampVal<uint16_t>(cfg.cliff_band_r_mv,
                                                static_cast<uint16_t>(cfg.cliff_band_safe_mv + 50), 3000);
    cfg.cliff_band_l_mv    = clampVal<uint16_t>(cfg.cliff_band_l_mv,
                                                static_cast<uint16_t>(cfg.cliff_band_r_mv + 50), 3100);
    cfg.cliff_enabled     = cfg.cliff_enabled ? 1 : 0;
    cfg.tof_stop_mm       = clampVal<uint16_t>(cfg.tof_stop_mm, 50, 250);
    cfg.tof_slow_mm       = clampVal<uint16_t>(cfg.tof_slow_mm, cfg.tof_stop_mm + 40, 800);
    cfg.tof_offset_mm     = clampVal<int16_t>(cfg.tof_offset_mm, -80, 80);
    if (!isfinite(cfg.vbat_cal_mult)) cfg.vbat_cal_mult = 1.0f;
    cfg.vbat_cal_mult     = clampVal<float>(cfg.vbat_cal_mult, 0.85f, 1.15f);
    cfg.mic_clap_thresh   = clampVal<uint16_t>(cfg.mic_clap_thresh, 500, 12000);
    cfg.display_rotation  = (cfg.display_rotation == 3) ? 3 : 1;
    cfg.audio_volume      = clampVal<uint8_t>(cfg.audio_volume, 0, 100);
    cfg.audio_mute        = cfg.audio_mute ? 1 : 0;
    cfg.cam_res           = clampVal<uint8_t>(cfg.cam_res, 0, 2);
    cfg.cam_quality       = clampVal<uint8_t>(cfg.cam_quality, 10, 63);
    cfg.cam_brightness    = clampVal<int8_t>(cfg.cam_brightness, -2, 2);
    if (!isfinite(cfg.affection)) cfg.affection = 0.50f;
    if (!isfinite(cfg.trait_playful)) cfg.trait_playful = 0.50f;
    if (!isfinite(cfg.trait_cuddly)) cfg.trait_cuddly = 0.50f;
    if (!isfinite(cfg.trait_bold)) cfg.trait_bold = 0.50f;
    cfg.affection         = clampVal<float>(cfg.affection, 0.0f, 1.0f);
    cfg.trait_playful     = clampVal<float>(cfg.trait_playful, 0.0f, 1.0f);
    cfg.trait_cuddly      = clampVal<float>(cfg.trait_cuddly, 0.0f, 1.0f);
    cfg.trait_bold        = clampVal<float>(cfg.trait_bold, 0.0f, 1.0f);
    for (int i = 0; i < 3; ++i) {
        cfg.wifi_slots[i].ssid[32] = '\0';
        cfg.wifi_slots[i].pass[64] = '\0';
    }
    cfg.setup_pin_plain[6] = '\0';
}

namespace NvsStore {

void generateRandomPin(NekoConfig& cfg) {
    const uint32_t code = esp_random() % 1000000u;
    snprintf(cfg.setup_pin_plain, sizeof(cfg.setup_pin_plain), "%06lu", static_cast<unsigned long>(code));
    hashPinSha256(cfg.setup_pin_plain, cfg.pin_sha256);
    cfg.pin_initialized = 1;
}

bool init() {
    if (!g_nvs_mutex) {
        g_nvs_mutex = xSemaphoreCreateMutex();
    }
    Preferences prefs;
    NekoConfig cfg = makeDefaultConfig();
    bool loaded    = false;

    bool migrated  = false;
    if (prefs.begin(kNvsNamespace, true)) {
        const size_t stored_len = prefs.getBytesLength(kNvsKeyBlob);
        if (stored_len == sizeof(NekoConfig)) {
            NekoConfig tmp{};
            prefs.getBytes(kNvsKeyBlob, &tmp, sizeof(NekoConfig));
            if (tmp.magic == NEKO_CONFIG_MAGIC &&
                tmp.schema_ver == NEKO_CONFIG_SCHEMA_VER &&
                tmp.crc32 == computeConfigCrc32(tmp) &&
                tmp.pin_initialized == 1) {
                cfg    = tmp;
                loaded = true;
            }
        } else {
            // Backward-compatible OTA migration from v1.2 schema (preserves Wi-Fi, PIN & calibrations!)
            struct NekoConfigV1 {
                uint32_t magic;
                uint16_t schema_ver;
                int8_t   motor_trim_l, motor_trim_r;
                uint8_t  motor_invert_l, motor_invert_r;
                uint16_t max_pwm_duty, min_breakaway_pwm, accel_ms, turn90_ms;
                uint16_t cliff_band_safe_mv, cliff_band_r_mv, cliff_band_l_mv;
                uint8_t  cliff_enabled;
                uint16_t tof_stop_mm, tof_slow_mm;
                int16_t  tof_offset_mm;
                float    vbat_cal_mult;
                uint16_t mic_clap_thresh;
                uint8_t  display_rotation, audio_volume, audio_mute;
                uint8_t  cam_res, cam_quality, cam_vflip, cam_hmirror;
                int8_t   cam_brightness;
                uint8_t  cam_soft_sleep_ok;
                WifiSlot wifi_slots[3];
                uint8_t  pin_sha256[32];
                char     setup_pin_plain[7];
                uint8_t  pin_initialized;
                float    affection;
                uint32_t pet_count;
                uint32_t uptime_minutes;
                uint32_t crc32;
            };
            static_assert(offsetof(NekoConfig, affection) == offsetof(NekoConfigV1, affection),
                          "NekoConfigV1 layout mismatch!");
            if (stored_len == sizeof(NekoConfigV1)) {
                NekoConfigV1 v1{};
                prefs.getBytes(kNvsKeyBlob, &v1, sizeof(NekoConfigV1));
                const uint32_t v1_crc = crc32Bytes(reinterpret_cast<const uint8_t*>(&v1), offsetof(NekoConfigV1, crc32));
                if (v1.magic == NEKO_CONFIG_MAGIC && v1.schema_ver == 1 &&
                    v1.crc32 == v1_crc && v1.pin_initialized == 1) {
                    memcpy(&cfg, &v1, offsetof(NekoConfigV1, affection));
                    cfg.schema_ver      = NEKO_CONFIG_SCHEMA_VER;
                    cfg.affection       = v1.affection;
                    cfg.trait_playful   = 0.50f;
                    cfg.trait_cuddly    = 0.50f;
                    cfg.trait_bold      = 0.50f;
                    cfg.pet_count       = v1.pet_count;
                    cfg.voice_cmd_count = 0;
                    cfg.uptime_minutes  = v1.uptime_minutes;
                    loaded              = true;
                    migrated            = true;
                }
            }
        }
        prefs.end();
    }

    if (!loaded) {
        generateRandomPin(cfg);
        if (!save(cfg)) {
            clampConfig(cfg);
            cfg.crc32 = computeConfigCrc32(cfg);
            g_state.config.write(cfg);
        }
    } else if (migrated) {
        save(cfg);
    } else {
        clampConfig(cfg);
        g_state.config.write(cfg);
    }
    return loaded;
}

bool save(const NekoConfig& in_cfg) {
    if (g_nvs_mutex) xSemaphoreTake(g_nvs_mutex, portMAX_DELAY);
    NekoConfig cfg{};
    memcpy(&cfg, &in_cfg, sizeof(NekoConfig));
    cfg.magic      = NEKO_CONFIG_MAGIC;
    cfg.schema_ver = NEKO_CONFIG_SCHEMA_VER;
    clampConfig(cfg);
    cfg.crc32 = computeConfigCrc32(cfg);

    Preferences prefs;
    bool        ok = false;
    if (prefs.begin(kNvsNamespace, false)) {
        const size_t written = prefs.putBytes(kNvsKeyBlob, &cfg, sizeof(NekoConfig));
        prefs.end();
        if (written == sizeof(NekoConfig)) {
            g_state.config.write(cfg);
            g_nvs_dirty = false;
            ok          = true;
        }
    }
    if (g_nvs_mutex) xSemaphoreGive(g_nvs_mutex);
    return ok;
}

bool update(void (*mutator)(NekoConfig& cfg, void* ctx), void* ctx) {
    if (!mutator) return false;
    if (g_nvs_mutex) xSemaphoreTake(g_nvs_mutex, portMAX_DELAY);
    NekoConfig cfg = g_state.config.read();
    mutator(cfg, ctx);
    cfg.magic      = NEKO_CONFIG_MAGIC;
    cfg.schema_ver = NEKO_CONFIG_SCHEMA_VER;
    clampConfig(cfg);
    cfg.crc32 = computeConfigCrc32(cfg);

    Preferences prefs;
    bool        ok = false;
    if (prefs.begin(kNvsNamespace, false)) {
        const size_t written = prefs.putBytes(kNvsKeyBlob, &cfg, sizeof(NekoConfig));
        prefs.end();
        if (written == sizeof(NekoConfig)) {
            g_state.config.write(cfg);
            g_nvs_dirty = false;
            ok          = true;
        }
    }
    if (g_nvs_mutex) xSemaphoreGive(g_nvs_mutex);
    return ok;
}

bool updateLive(void (*mutator)(NekoConfig& cfg, void* ctx), void* ctx) {
    if (!mutator) return false;
    if (g_nvs_mutex) xSemaphoreTake(g_nvs_mutex, portMAX_DELAY);
    NekoConfig cfg = g_state.config.read();
    mutator(cfg, ctx);
    cfg.magic      = NEKO_CONFIG_MAGIC;
    cfg.schema_ver = NEKO_CONFIG_SCHEMA_VER;
    clampConfig(cfg);
    cfg.crc32 = computeConfigCrc32(cfg);
    g_state.config.write(cfg);
    if (!g_nvs_dirty) {
        g_nvs_dirty    = true;
        g_nvs_dirty_ms = millis();
    }
    if (g_nvs_mutex) xSemaphoreGive(g_nvs_mutex);
    return true;
}

bool flushIfDirty(uint32_t now_ms, bool stationary_safe) {
    if (!g_nvs_mutex) return false;
    if (xSemaphoreTake(g_nvs_mutex, pdMS_TO_TICKS(10)) != pdTRUE) return false;
    const bool forced = g_nvs_force_flush;
    if (!g_nvs_dirty || (!forced && (!stationary_safe || (now_ms - g_nvs_dirty_ms) < 1000u))) {
        xSemaphoreGive(g_nvs_mutex);
        return false;
    }
    NekoConfig cfg = g_state.config.read();
    cfg.magic      = NEKO_CONFIG_MAGIC;
    cfg.schema_ver = NEKO_CONFIG_SCHEMA_VER;
    clampConfig(cfg);
    cfg.crc32 = computeConfigCrc32(cfg);

    Preferences prefs;
    bool        ok = false;
    if (prefs.begin(kNvsNamespace, false)) {
        const size_t written = prefs.putBytes(kNvsKeyBlob, &cfg, sizeof(NekoConfig));
        prefs.end();
        if (written == sizeof(NekoConfig)) {
            g_state.config.write(cfg);
            g_nvs_dirty       = false;
            g_nvs_force_flush = false;
            ok                = true;
        }
    }
    xSemaphoreGive(g_nvs_mutex);
    return ok;
}

void requestImmediateFlush() {
    if (!g_nvs_mutex) return;
    if (xSemaphoreTake(g_nvs_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        g_nvs_force_flush = true;
        xSemaphoreGive(g_nvs_mutex);
    }
}

bool isDirty() {
    return g_nvs_dirty;
}

bool factoryReset() {
    NekoConfig cfg = makeDefaultConfig();
    generateRandomPin(cfg);
    return save(cfg);
}

bool verifyPin(const char* pin) {
    if (!pin || strlen(pin) != 6) {
        return false;
    }
    uint8_t cand[32]{};
    hashPinSha256(pin, cand);
    const NekoConfig cfg = g_state.config.read();
    uint8_t diff         = 0;
    for (int i = 0; i < 32; ++i) {
        diff |= static_cast<uint8_t>(cand[i] ^ cfg.pin_sha256[i]);
    }
    return diff == 0;
}

}  // namespace NvsStore

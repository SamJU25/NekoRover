#include "net/ota_manager.h"
#include "core/shared_state.h"
#include "drivers/camera_ov2640.h"
#include "safety/safety_task.h"

#include <Arduino.h>
#include <Update.h>
#include <atomic>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <stdio.h>

namespace {

std::atomic<uint8_t> g_ota_overlay{static_cast<uint8_t>(OverlayMode::None)};
std::atomic<uint8_t> g_ota_pct{0};
std::atomic<bool>    g_roof_confirmed{false};
std::atomic<bool>    g_ota_busy{false};

}  // namespace

namespace OtaManager {

void markBootHealthy() {
    const esp_partition_t* running = esp_ota_get_running_partition();
    esp_ota_img_states_t   state{};
    if (running && esp_ota_get_state_partition(running, &state) == ESP_OK) {
        if (state == ESP_OTA_IMG_PENDING_VERIFY) {
            if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
                Serial.println("[OTA] 10s healthy boot confirmed — rollback cancelled.");
            }
        }
    }
}

void confirmByRoofTap() {
    g_roof_confirmed.store(true);
}

esp_err_t handleHttpOtaUpload(httpd_req_t* req) {
    if (g_ota_busy.exchange(true)) {
        httpd_resp_set_hdr(req, "Connection", "close");
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA already in progress");
        return ESP_FAIL;
    }

    // 1. Pre-OTA Battery Gate (fail-closed: >= 25%, or confirmed charging >= 7.20 V; no low-voltage bypass)
    const SensorSnapshot sens = g_state.sensors.read();
    const bool batt_ok = (sens.battery_pct >= 25) ||
                         (sens.charging && sens.vbat_v >= 7.20f);
    if (!batt_ok) {
        g_ota_busy.store(false);
        httpd_resp_set_hdr(req, "Connection", "close");
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "LOW_BATT: Charge >= 25% before OTA");
        return ESP_FAIL;
    }

    if (req->content_len <= 0 || req->content_len > (4 * 1024 * 1024)) {
        g_ota_busy.store(false);
        httpd_resp_set_hdr(req, "Connection", "close");
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid firmware size");
        return ESP_FAIL;
    }

    // 2. Safe Halt Motors & Camera IMMEDIATELY so user taps a stationary robot!
    SafetyTask::setOtaActive(true);
    CameraOv2640::setMode(CameraMode::Off);

    // 3. Physical-Presence Gate: 15 s window to tap NekoRover's roof (TTP223)
    g_roof_confirmed.store(false);
    SafetyTask::setOtaConfirmPending(true);
    g_ota_overlay.store(static_cast<uint8_t>(OverlayMode::OtaConfirmTap));

    const uint32_t wait_start = millis();
    while (!g_roof_confirmed.load() && (millis() - wait_start) < 15000u) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    SafetyTask::setOtaConfirmPending(false);

    if (!g_roof_confirmed.load()) {
        SafetyTask::setOtaActive(false);
        g_ota_overlay.store(static_cast<uint8_t>(OverlayMode::None));
        g_ota_busy.store(false);
        httpd_resp_set_hdr(req, "Connection", "close");
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "OTA roof-tap confirmation timed out");
        return ESP_FAIL;
    }

    vTaskDelay(pdMS_TO_TICKS(80));
    g_ota_pct.store(0);
    g_ota_overlay.store(static_cast<uint8_t>(OverlayMode::OtaProgress));

    if (!Update.begin(static_cast<size_t>(req->content_len), U_FLASH)) {
        SafetyTask::setOtaActive(false);
        g_ota_overlay.store(static_cast<uint8_t>(OverlayMode::None));
        g_ota_busy.store(false);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Update.begin failed");
        return ESP_FAIL;
    }

    constexpr size_t kChunkSize = 2048;
    uint8_t*         buf        = static_cast<uint8_t*>(
        heap_caps_malloc(kChunkSize, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!buf) {
        Update.abort();
        SafetyTask::setOtaActive(false);
        g_ota_overlay.store(static_cast<uint8_t>(OverlayMode::None));
        g_ota_busy.store(false);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA buffer OOM");
        return ESP_FAIL;
    }

    size_t         remaining     = static_cast<size_t>(req->content_len);
    const size_t   total         = remaining;
    size_t         written       = 0;
    uint8_t        consec_tout   = 0;
    const uint32_t xfer_start_ms = millis();
    bool           ok            = true;

    while (remaining > 0) {
        if ((millis() - xfer_start_ms) > 90000u) {
            ok = false;
            break;
        }
        const size_t to_read = (remaining < kChunkSize) ? remaining : kChunkSize;
        const int    r       = httpd_req_recv(req, reinterpret_cast<char*>(buf), to_read);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT && ++consec_tout <= 3) {
                continue;
            }
            ok = false;
            break;
        }
        consec_tout = 0;
        if (Update.write(buf, static_cast<size_t>(r)) != static_cast<size_t>(r)) {
            ok = false;
            break;
        }
        remaining -= static_cast<size_t>(r);
        written += static_cast<size_t>(r);
        g_ota_pct.store(static_cast<uint8_t>((written * 100u) / total));
    }
    heap_caps_free(buf);

    if (ok && Update.end(true)) {
        g_ota_pct.store(100);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"status\":\"rebooting\"}");
        vTaskDelay(pdMS_TO_TICKS(400));
        ESP.restart();
        return ESP_OK;
    }

    Update.abort();
    SafetyTask::setOtaActive(false);
    g_ota_overlay.store(static_cast<uint8_t>(OverlayMode::None));
    g_ota_busy.store(false);
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA write/verify failed");
    return ESP_FAIL;
}

OverlayMode getOverlayOverride() {
    return static_cast<OverlayMode>(g_ota_overlay.load());
}

uint8_t getProgressPct() {
    return g_ota_pct.load();
}

}  // namespace OtaManager

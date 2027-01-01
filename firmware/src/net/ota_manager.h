#pragma once
#include "core/shared_state.h"
#include <esp_http_server.h>
#include <stdint.h>

namespace OtaManager {

// Call once after 10 s of healthy uptime to cancel bootloader auto-rollback.
void markBootHealthy();

// Called by BehaviorBrain when user taps roof (TTP223) during the 15 s OTA confirm window.
void confirmByRoofTap();

// Streaming HTTP POST /api/ota handler (checks battery >= 25%, awaits roof tap, flashes Update).
esp_err_t handleHttpOtaUpload(httpd_req_t* req);

// Atomic overlay hooks read lock-free by Core 1 EyeRenderTask (preserves SeqLock single-writer!).
OverlayMode getOverlayOverride();
uint8_t     getProgressPct();

}  // namespace OtaManager

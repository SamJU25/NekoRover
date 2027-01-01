#pragma once
#include "config/neko_config.h"
#include <esp_camera.h>
#include <stddef.h>
#include <stdint.h>

enum class CameraMode : uint8_t {
    Off = 0,     // Default on boot: saves 150-250 mA & heat
    AutoCv,      // 8 Hz QQVGA Grayscale -> ambient luma + 20x15 motion centroid
    FpvJpeg      // On-demand QVGA/VGA JPEG for Port 81 MJPEG stream
};

namespace CameraOv2640 {

// Spawns Core 0 CameraTask (Priority 3). Camera starts in CameraMode::Off by default.
bool start();

// Requests a mode transition (executed safely under camera mutex).
void       setMode(CameraMode mode);
CameraMode getMode();
CameraMode getRequestedMode();

// Applies live NVS camera settings (vflip, hmirror, brightness, quality, resolution).
void applySettings(const NekoConfig& cfg);

// Thread-safe FPV frame grab for Port 81 MJPEG task (returns nullptr if not in FpvJpeg mode).
// Caller MUST call releaseFpvFrame(fb) promptly!
camera_fb_t* grabFpvFrame(uint32_t timeout_ms = 200);
void         releaseFpvFrame(camera_fb_t* fb);

// Thread-safe high-res snapshot capture into PSRAM buffer (caller frees via heap_caps_free).
// Temporarily powers up camera if currently Off, fires shutter SFX, then restores previous mode.
bool captureSnapshot(uint8_t** out_buf, size_t* out_len);

// Safe hardware probe for sys.selftest: verifies whether this OV2640 silicon wakes cleanly
// from COM2 (0x09=0x10) soft-sleep. Returns true only if wake + frame capture succeeds.
bool probeSoftSleep();

}  // namespace CameraOv2640

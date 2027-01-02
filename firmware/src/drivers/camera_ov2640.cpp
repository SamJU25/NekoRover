#include "drivers/camera_ov2640.h"
#include "config/pins.h"
#include "core/shared_state.h"
#include "drivers/audio_full_duplex.h"
#include "drivers/motor_drv8833.h"
#include "drivers/person_detector_ai.h"

#include <Arduino.h>
#include <atomic>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <math.h>
#include <string.h>

namespace {

constexpr int kGridW = 20;  // 160 / 8
constexpr int kGridH = 15;  // 120 / 8

SemaphoreHandle_t    g_cam_mutex    = nullptr;
std::atomic<uint8_t> g_req_mode{static_cast<uint8_t>(CameraMode::Off)};
std::atomic<uint8_t> g_cur_mode{static_cast<uint8_t>(CameraMode::Off)};
std::atomic<bool>    g_settings_dirty{false};
bool                 g_cam_inited   = false;
bool                 g_prev_valid   = false;
uint8_t              g_warmup_left  = 0;
uint8_t              g_prev_grid[kGridW * kGridH]{};
bool                 g_hum_locked   = false;
float                g_hum_lock_x   = 0.0f;
uint32_t             g_hum_lock_ms  = 0;
uint32_t             g_last_mov_ms  = 0;
uint32_t             g_ai_person_ms = 0;
uint8_t              g_ai_frame_div = 0;

framesize_t mapRes(uint8_t cam_res) {
    if (cam_res == 0) return FRAMESIZE_QQVGA;
    if (cam_res == 2) return FRAMESIZE_VGA;
    return FRAMESIZE_QVGA;
}

void publishNeutralVision(bool cam_active) {
    VisionSnapshot vs{};
    vs.cam_active      = cam_active;
    vs.luma_valid      = false;  // Warmup/neutral frames MUST NOT clear dark_since_ms!
    vs.ambient_luma    = 128;
    vs.motion_detected = false;
    vs.motion_x        = 0.0f;
    vs.motion_y        = 0.0f;
    vs.timestamp_ms    = millis();
    g_state.vision.write(vs);
}

void applySensorRegsLocked(const NekoConfig& cfg) {
    sensor_t* s = esp_camera_sensor_get();
    if (!s) return;
    s->set_vflip(s, cfg.cam_vflip ? 1 : 0);
    s->set_hmirror(s, cfg.cam_hmirror ? 1 : 0);
    s->set_brightness(s, cfg.cam_brightness);
    s->set_quality(s, cfg.cam_quality);
}

bool initCameraLocked(CameraMode mode, const NekoConfig& cfg) {
    if (g_cam_inited) {
        esp_camera_deinit();
        g_cam_inited = false;
        vTaskDelay(pdMS_TO_TICKS(15));
    }
    if (mode == CameraMode::Off) {
        return true;
    }

    camera_config_t c{};
    c.ledc_channel = LEDC_CHANNEL_7;  // Dedicated XCLK channel (motors use 0..3)
    c.ledc_timer   = LEDC_TIMER_3;
    c.pin_d0       = Pins::CAM_Y2;
    c.pin_d1       = Pins::CAM_Y3;
    c.pin_d2       = Pins::CAM_Y4;
    c.pin_d3       = Pins::CAM_Y5;
    c.pin_d4       = Pins::CAM_Y6;
    c.pin_d5       = Pins::CAM_Y7;
    c.pin_d6       = Pins::CAM_Y8;
    c.pin_d7       = Pins::CAM_Y9;
    c.pin_xclk     = Pins::CAM_XCLK;
    c.pin_pclk     = Pins::CAM_PCLK;
    c.pin_vsync    = Pins::CAM_VSYNC;
    c.pin_href     = Pins::CAM_HREF;
    c.pin_sccb_sda = Pins::CAM_SIOD;
    c.pin_sccb_scl = Pins::CAM_SIOC;
    c.pin_pwdn     = Pins::CAM_PWDN;
    c.pin_reset    = Pins::CAM_RESET;
    // Half XCLK (10 MHz) in AutoCv cuts sensor heat & PSRAM DMA contention in half!
    c.xclk_freq_hz = (mode == CameraMode::AutoCv) ? 10000000 : 20000000;
    c.fb_location  = CAMERA_FB_IN_PSRAM;  // 8 MB Octal PSRAM (saves internal SRAM!)
    c.grab_mode    = CAMERA_GRAB_LATEST;
    c.fb_count     = 2;

    if (mode == CameraMode::AutoCv) {
        c.pixel_format = PIXFORMAT_RGB565;
        c.frame_size   = FRAMESIZE_QQVGA;  // 160x120x2 = 38.4 KB in Octal PSRAM (enables YCbCr human/hand + motion!)
        c.jpeg_quality = 16;
    } else {
        c.pixel_format = PIXFORMAT_JPEG;
        c.frame_size   = mapRes(cfg.cam_res);
        c.jpeg_quality = cfg.cam_quality;
    }

    if (esp_camera_init(&c) != ESP_OK) {
        Serial.println("[CAM] esp_camera_init failed!");
        return false;
    }

    // Clear ONLY bit 4 (COM2_SOFT_SLEEP_MODE) in Bank 1 (0x109 = Sensor Bank bit 8 set!), preserving drive-strength [1:0]
    sensor_t* s = esp_camera_sensor_get();
    if (s) {
        s->set_reg(s, 0x109, 0x10, 0x00);
        applySensorRegsLocked(cfg);
    }

    g_cam_inited   = true;
    g_prev_valid   = false;
    g_warmup_left  = (mode == CameraMode::AutoCv) ? 3u : 0u;
    g_hum_locked   = false;
    g_hum_lock_ms  = 0;
    g_ai_person_ms = 0;
    g_ai_frame_div = 1;  // Run AI on the very first post-warmup frame!
    return true;
}

void deinitCameraLocked(const NekoConfig& cfg) {
    if (!g_cam_inited) return;
    sensor_t* s = esp_camera_sensor_get();
    if (s) {
        if (cfg.cam_soft_sleep_ok) {
            // Set ONLY bit 4 (COM2 soft-sleep) in Bank 1 (0x109 = Sensor Bank bit 8 set!)
            s->set_reg(s, 0x109, 0x10, 0x10);
            vTaskDelay(pdMS_TO_TICKS(10));
        } else {
            // Bank 1 CLKRC (0x111) divider fallback
            s->set_reg(s, 0x111, 0xFF, 0x3F);
        }
    }
    esp_camera_deinit();
    g_cam_inited   = false;
    g_prev_valid   = false;
    g_hum_locked   = false;
    g_hum_lock_ms  = 0;
    g_ai_person_ms = 0;
    g_ai_frame_div = 1;
}

void markCameraFailedLocked() {
    g_cam_inited   = false;
    g_prev_valid   = false;
    g_hum_locked   = false;
    g_hum_lock_ms  = 0;
    g_ai_person_ms = 0;
    g_ai_frame_div = 1;
    g_req_mode.store(static_cast<uint8_t>(CameraMode::Off));
    g_cur_mode.store(static_cast<uint8_t>(CameraMode::Off));
    publishNeutralVision(false);
}

bool processRgb565Cv(const camera_fb_t* fb, uint32_t now_ms) {
    if (!fb || !fb->buf || fb->format != PIXFORMAT_RGB565 ||
        fb->width != 160 || fb->height != 120 || fb->len < (160u * 120u * 2u)) {
        return false;
    }

    const uint8_t* raw = fb->buf;
    uint8_t  cur_grid[kGridW * kGridH];
    uint8_t  skin_grid[kGridW * kGridH]{};
    uint8_t  mot_grid[kGridW * kGridH]{};
    uint32_t luma_sum        = 0;
    int      total_skin_cells = 0;
    int      total_mot_cells  = 0;
    float    mot_sum_w       = 0.0f;
    float    mot_sum_x       = 0.0f;
    float    mot_sum_y       = 0.0f;

    // Track robot ego-motion (including SafetyTask reflexes & ramp-down) so chassis motion NEVER poisons skin lock!
    const MotionIntent mi = g_state.motion.read();
    if (fabsf(mi.linear) > 0.04f || fabsf(mi.angular) > 0.04f || MotorDrive::isMoving()) {
        g_last_mov_ms = now_ms;
    }
    const bool ego_moving = (g_last_mov_ms != 0u && (now_ms - g_last_mov_ms) <= 250u);

    // 8x8 block subsampling (4 RGB565 pixels/block = 1,200 reads -> ~1.5 ms on Core 0)
    // Computes luma + motion centroid + luminance-proportional YCbCr spatial skin cluster
    for (int gy = 0; gy < kGridH; ++gy) {
        const int y0 = gy * 8;
        for (int gx = 0; gx < kGridW; ++gx) {
            const int x0 = gx * 8;
            static constexpr int kOff[4][2] = {{2, 2}, {5, 2}, {2, 5}, {5, 5}};
            uint32_t cell_y    = 0;
            int      skin_hits = 0;
            for (int k = 0; k < 4; ++k) {
                const size_t px_off = (static_cast<size_t>(y0 + kOff[k][1]) * 160u +
                                       static_cast<size_t>(x0 + kOff[k][0])) * 2u;
                // OV2640 RGB565 is big-endian: high byte first
                const uint16_t p16 = (static_cast<uint16_t>(raw[px_off]) << 8) | raw[px_off + 1u];
                const int r = ((p16 >> 11) & 0x1F) << 3;
                const int g = ((p16 >> 5) & 0x3F) << 2;
                const int b = (p16 & 0x1F) << 3;

                const int y  = (77 * r + 150 * g + 29 * b) >> 8;
                const int cb = 128 + ((-43 * r - 85 * g + 128 * b) >> 8);
                const int cr = 128 + ((128 * r - 107 * g - 21 * b) >> 8);
                cell_y += static_cast<uint32_t>(y);

                // Chai & Ngan YCbCr + luminance-proportional RGB margins (works on South Asian / dark skin & 80 lux / 3000K!)
                if (y > 32 && y < 235 && cb >= 77 && cb <= 127 && cr >= 133 && cr <= 173 &&
                    (r * 10 > g * 11) && (r > g + 5) && (r > b + 9)) {
                    ++skin_hits;
                }
            }

            const uint8_t avg = static_cast<uint8_t>(cell_y >> 2);
            const int     idx = gy * kGridW + gx;
            cur_grid[idx]     = avg;
            luma_sum += avg;

            // Drop only bottommost row (gy == 14) so low hands at 120..180 mm stay visible!
            if (gy < 14 && skin_hits >= 2) {
                skin_grid[idx] = static_cast<uint8_t>(skin_hits);
                ++total_skin_cells;
            }

            if (g_prev_valid && g_warmup_left == 0u) {
                const int diff = abs(static_cast<int>(avg) - static_cast<int>(g_prev_grid[idx]));
                if (diff > 18) {
                    mot_grid[idx] = 1;
                    ++total_mot_cells;
                    const float nx = (static_cast<float>(gx) + 0.5f) / static_cast<float>(kGridW) * 2.0f - 1.0f;
                    const float ny = (static_cast<float>(gy) + 0.5f) / static_cast<float>(kGridH) * 2.0f - 1.0f;
                    const float w  = static_cast<float>(diff - 18);
                    mot_sum_w += w;
                    mot_sum_x += w * nx;
                    mot_sum_y += w * ny;
                }
            }
        }
    }

    // Discard first 3 cold-start frames while OV2640 AE/AWB settles (prevents false motion spikes!)
    if (g_warmup_left > 0u) {
        --g_warmup_left;
        if (g_warmup_left == 0u) {
            memcpy(g_prev_grid, cur_grid, sizeof(cur_grid));
            g_prev_valid = true;
        }
        publishNeutralVision(true);
        return false;
    }

    memcpy(g_prev_grid, cur_grid, sizeof(cur_grid));
    g_prev_valid = true;

    // Spatial compactness: find densest 5x5 skin window in gy 0..13
    int   best_cells = 0;
    int   best_mot   = 0;
    float best_w     = 0.0f;
    float best_x     = 0.0f;
    float best_y     = 0.0f;
    for (int wy = 0; wy <= 14 - 5; ++wy) {
        for (int wx = 0; wx <= kGridW - 5; ++wx) {
            int   cnt = 0;
            int   mc  = 0;
            float sw  = 0.0f, sx = 0.0f, sy = 0.0f;
            for (int dy = 0; dy < 5; ++dy) {
                for (int dx = 0; dx < 5; ++dx) {
                    const int gx  = wx + dx;
                    const int gy  = wy + dy;
                    const int idx = gy * kGridW + gx;
                    if (skin_grid[idx] > 0) {
                        ++cnt;
                        if (mot_grid[idx] > 0) ++mc;
                        const float w = static_cast<float>(skin_grid[idx]);
                        sw += w;
                        sx += w * ((static_cast<float>(gx) + 0.5f) / static_cast<float>(kGridW) * 2.0f - 1.0f);
                        sy += w * ((static_cast<float>(gy) + 0.5f) / static_cast<float>(kGridH) * 2.0f - 1.0f);
                    }
                }
            }
            if (cnt > best_cells) {
                best_cells = cnt;
                best_mot   = mc;
                best_w     = sw;
                best_x     = (sw > 0.0f) ? (sx / sw) : 0.0f;
                best_y     = (sw > 0.0f) ? (sy / sw) : 0.0f;
            }
        }
    }

    // Prepare 96x96 int8 TFLite input in ~0.8 ms while holding fb; actual Invoke() runs AFTER fb+mutex release!
    bool need_ai_invoke = false;
    if (PersonDetectorAi::isReady() && ((++g_ai_frame_div & 1u) == 0u)) {
        need_ai_invoke = PersonDetectorAi::prepareInputFromRgb565(raw);
    }
    const bool ai_person_active = (g_ai_person_ms != 0u && (now_ms - g_ai_person_ms) <= 900u);

    // Block ego-motion / global scene shift (>15% frame moving) from spoofing motion-gated lock!
    const bool motion_clean = !ego_moving && (total_mot_cells <= 45);
    if (g_hum_locked && (now_ms - g_hum_lock_ms) > 2500u) {
        g_hum_locked = false;
    }
    bool  human_ok = false;
    float out_hx   = 0.0f;
    float out_hy   = 0.0f;

    const bool has_skin    = (best_cells >= 6 && best_w > 0.0f);
    const bool near_lock   = has_skin && g_hum_locked && (fabsf(best_x - g_hum_lock_x) < 0.38f);
    const bool moving_skin = has_skin && motion_clean && (best_mot >= 2);

    if (ai_person_active) {
        // Real Neural Network confirmed a human! Works even in RGB lighting / backlit rooms!
        human_ok = true;
        if (has_skin) {
            out_hx        = best_x;
            out_hy        = best_y;
            g_hum_locked  = true;
            g_hum_lock_x  = best_x;
            g_hum_lock_ms = now_ms;
        } else if (motion_clean && mot_sum_w > 140.0f) {
            out_hx = mot_sum_x / mot_sum_w;
            out_hy = mot_sum_y / mot_sum_w;
        }
    } else if (PersonDetectorAi::isReady()) {
        // AI says NO full person -> veto static wood/cardboard/mugs; allow ONLY close-up waving hand!
        if (moving_skin && best_cells >= 10) {
            human_ok      = true;
            out_hx        = best_x;
            out_hy        = best_y;
            g_hum_locked  = true;
            g_hum_lock_x  = best_x;
            g_hum_lock_ms = now_ms;
        }
    } else if (has_skin) {
        // Fallback if TFLite Micro unavailable
        const bool compact_static = !ego_moving && (best_cells >= 10) && (total_skin_cells <= best_cells + 16);
        if (moving_skin || near_lock || compact_static) {
            human_ok      = true;
            out_hx        = best_x;
            out_hy        = best_y;
            g_hum_locked  = true;
            g_hum_lock_x  = best_x;
            g_hum_lock_ms = now_ms;
        }
    }

    VisionSnapshot vs{};
    vs.cam_active      = true;
    vs.luma_valid      = true;
    vs.ambient_luma    = static_cast<uint8_t>(luma_sum / (kGridW * kGridH));
    vs.motion_detected = motion_clean && (mot_sum_w > 140.0f);
    if (vs.motion_detected) {
        vs.motion_x = mot_sum_x / mot_sum_w;
        vs.motion_y = mot_sum_y / mot_sum_w;
    }
    vs.human_detected = human_ok;
    if (human_ok) {
        vs.human_x = out_hx;
        vs.human_y = out_hy;
    }
    vs.timestamp_ms = now_ms;
    g_state.vision.write(vs);
    return need_ai_invoke;
}

void cameraTask(void* /*param*/) {
    while (true) {
        const CameraMode want = static_cast<CameraMode>(g_req_mode.load());
        const CameraMode cur  = static_cast<CameraMode>(g_cur_mode.load());

        if (want != cur) {
            if (xSemaphoreTake(g_cam_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
                const NekoConfig cfg = g_state.config.read();
                if (want == CameraMode::Off) {
                    deinitCameraLocked(cfg);
                    g_cur_mode.store(static_cast<uint8_t>(CameraMode::Off));
                    publishNeutralVision(false);
                } else if (initCameraLocked(want, cfg)) {
                    g_cur_mode.store(static_cast<uint8_t>(want));
                    if (want == CameraMode::FpvJpeg) {
                        publishNeutralVision(true);
                    }
                } else {
                    markCameraFailedLocked();
                }
                xSemaphoreGive(g_cam_mutex);
            }
        }

        // Apply live settings (including resolution re-init in FpvJpeg) only after acquiring mutex!
        if (g_settings_dirty.load()) {
            if (xSemaphoreTake(g_cam_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
                g_settings_dirty.store(false);
                if (g_cam_inited) {
                    const NekoConfig fresh_cfg = g_state.config.read();
                    sensor_t*        s         = esp_camera_sensor_get();
                    if (static_cast<CameraMode>(g_cur_mode.load()) == CameraMode::FpvJpeg &&
                        s && s->status.framesize != mapRes(fresh_cfg.cam_res)) {
                        if (!initCameraLocked(CameraMode::FpvJpeg, fresh_cfg)) {
                            markCameraFailedLocked();
                        }
                    } else {
                        applySensorRegsLocked(fresh_cfg);
                    }
                }
                xSemaphoreGive(g_cam_mutex);
            }
        }

        if (static_cast<CameraMode>(g_cur_mode.load()) == CameraMode::AutoCv) {
            // Lazy-init TFLite Micro OUTSIDE g_cam_mutex so snapshots/FPV never stall!
            PersonDetectorAi::init();
            bool run_ai_now = false;
            if (xSemaphoreTake(g_cam_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                if (g_cam_inited) {
                    camera_fb_t* fb = esp_camera_fb_get();
                    if (fb) {
                        run_ai_now = processRgb565Cv(fb, millis());
                        esp_camera_fb_return(fb);
                    }
                }
                xSemaphoreGive(g_cam_mutex);
            }
            // Run ~100 ms ESP-NN TFLite Invoke() AFTER releasing fb + g_cam_mutex!
            if (run_ai_now) {
                int8_t p_score = -128, np_score = 127;
                if (PersonDetectorAi::runInference(p_score, np_score)) {
                    g_ai_person_ms = millis();
                }
            }
            vTaskDelay(pdMS_TO_TICKS(g_warmup_left > 0u ? 60 : 125));  // Fast warmup, then 8 Hz CV
        } else {
            vTaskDelay(pdMS_TO_TICKS(60));
        }
    }
}

}  // namespace

namespace CameraOv2640 {

bool start() {
    g_cam_mutex = xSemaphoreCreateMutex();
    if (!g_cam_mutex) return false;

    publishNeutralVision(false);

    const BaseType_t ok = xTaskCreatePinnedToCore(
        cameraTask, "CameraTask", 12288, nullptr, 3, nullptr, 0);
    return ok == pdPASS;
}

void setMode(CameraMode mode) {
    g_req_mode.store(static_cast<uint8_t>(mode));
}

CameraMode getMode() {
    return static_cast<CameraMode>(g_cur_mode.load());
}

CameraMode getRequestedMode() {
    return static_cast<CameraMode>(g_req_mode.load());
}

void applySettings(const NekoConfig& /*cfg*/) {
    g_settings_dirty.store(true);
}

// Note: grabFpvFrame() & releaseFpvFrame() MUST be called from the same FreeRTOS task
// with a short HTTP socket timeout so g_cam_mutex is never held indefinitely.
camera_fb_t* grabFpvFrame(uint32_t timeout_ms) {
    if (static_cast<CameraMode>(g_cur_mode.load()) != CameraMode::FpvJpeg) return nullptr;
    if (!g_cam_mutex || xSemaphoreTake(g_cam_mutex, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) return nullptr;
    if (!g_cam_inited || static_cast<CameraMode>(g_cur_mode.load()) != CameraMode::FpvJpeg) {
        xSemaphoreGive(g_cam_mutex);
        return nullptr;
    }
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) {
        xSemaphoreGive(g_cam_mutex);
        return nullptr;
    }
    if (!fb->buf || fb->len == 0 || fb->format != PIXFORMAT_JPEG) {
        esp_camera_fb_return(fb);
        xSemaphoreGive(g_cam_mutex);
        return nullptr;
    }
    return fb;
}

void releaseFpvFrame(camera_fb_t* fb) {
    if (fb) {
        esp_camera_fb_return(fb);
        if (g_cam_mutex) xSemaphoreGive(g_cam_mutex);
    }
}

bool captureSnapshot(uint8_t** out_buf, size_t* out_len) {
    if (!out_buf || !out_len || !g_cam_mutex) return false;
    *out_buf = nullptr;
    *out_len = 0;

    if (xSemaphoreTake(g_cam_mutex, pdMS_TO_TICKS(800)) != pdTRUE) return false;

    const NekoConfig cfg       = g_state.config.read();
    const CameraMode prev_mode = static_cast<CameraMode>(g_cur_mode.load());
    bool             temp_init = false;

    if (prev_mode != CameraMode::FpvJpeg) {
        if (!initCameraLocked(CameraMode::FpvJpeg, cfg)) {
            markCameraFailedLocked();
            xSemaphoreGive(g_cam_mutex);
            return false;
        }
        temp_init = true;
        // Discard 3 warmup frames so OV2640 AE/AWB settles (prevents dark/green snapshots!)
        for (int w = 0; w < 3; ++w) {
            vTaskDelay(pdMS_TO_TICKS(80));
            camera_fb_t* warm = esp_camera_fb_get();
            if (warm) esp_camera_fb_return(warm);
        }
    }

    AudioFullDuplex::playCue(AudioCueId::ShutterClick, 1.0f);
    camera_fb_t* fb = esp_camera_fb_get();
    bool         ok = false;
    if (fb) {
        if (fb->buf && fb->len > 0 && fb->format == PIXFORMAT_JPEG) {
            uint8_t* copy = static_cast<uint8_t*>(
                heap_caps_malloc(fb->len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (copy) {
                memcpy(copy, fb->buf, fb->len);
                *out_buf = copy;
                *out_len = fb->len;
                ok       = true;
            } else {
                Serial.printf("[CAM] Snapshot PSRAM alloc failed (%u B)\n", static_cast<unsigned>(fb->len));
            }
        }
        esp_camera_fb_return(fb);  // Always return DMA framebuffer!
    }

    if (temp_init) {
        if (prev_mode == CameraMode::Off) {
            deinitCameraLocked(cfg);
        } else if (!initCameraLocked(prev_mode, cfg)) {
            markCameraFailedLocked();
        }
    }
    xSemaphoreGive(g_cam_mutex);
    return ok;
}

bool probeSoftSleep() {
    if (!g_cam_mutex || xSemaphoreTake(g_cam_mutex, pdMS_TO_TICKS(1000)) != pdTRUE) return false;
    const NekoConfig cfg       = g_state.config.read();
    const CameraMode prev_mode = static_cast<CameraMode>(g_cur_mode.load());

    bool ok = false;
    if (initCameraLocked(CameraMode::AutoCv, cfg)) {
        NekoConfig test_cfg        = cfg;
        test_cfg.cam_soft_sleep_ok = 1;
        deinitCameraLocked(test_cfg);
        vTaskDelay(pdMS_TO_TICKS(50));
        if (initCameraLocked(CameraMode::AutoCv, cfg)) {
            camera_fb_t* fb = esp_camera_fb_get();
            if (fb) {
                ok = (fb->len > 0);
                esp_camera_fb_return(fb);
            }
        }
    }

    if (prev_mode == CameraMode::Off) {
        NekoConfig restore_cfg        = cfg;
        restore_cfg.cam_soft_sleep_ok = ok ? 1 : 0;
        deinitCameraLocked(restore_cfg);
    } else if (!initCameraLocked(prev_mode, cfg)) {
        markCameraFailedLocked();
    }
    xSemaphoreGive(g_cam_mutex);
    return ok;
}

}  // namespace CameraOv2640

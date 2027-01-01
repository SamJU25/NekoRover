#include "behavior/eye_renderer.h"
#include "assets/otto_gifs.h"
#include "drivers/display_st7789.h"

#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef NEKO_SIM_HOST
#include <AnimatedGIF.h>
#endif

namespace {

// =============================================================================
// 1. 256-Level Glowing EMO Cyan-Blue RGB565 Palette LUT (#000000 -> #00E5FF -> #B8FAFF)
// =============================================================================
uint16_t g_blue_lut[256];  // Little-endian RGB565 for LovyanGFX pushImage()

void buildCyanBlueLut() {
    g_blue_lut[0] = 0x0000;
    for (int i = 1; i < 256; ++i) {
        const float   t  = static_cast<float>(i) / 255.0f;
        const float   hi = (i > 200) ? (static_cast<float>(i - 200) / 55.0f) : 0.0f;
        const uint8_t r  = static_cast<uint8_t>(184.0f * hi);
        const uint8_t g  = static_cast<uint8_t>(229.0f * powf(t, 0.85f) + 21.0f * hi);
        const uint8_t b  = static_cast<uint8_t>(fminf(255.0f, 255.0f * powf(t, 0.80f)));
        g_blue_lut[i]    = static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
    }
}

// =============================================================================
// 2. Rounded-Corner-Safe Top HUD & System Overlays (safe_x: 44..236)
// =============================================================================
OverlayMode g_last_ov_mode  = OverlayMode::None;
uint8_t     g_last_ov_pct   = 255;
uint8_t     g_last_hud_batt = 255;
bool        g_last_hud_cam  = false;
bool        g_last_hud_chg  = false;
bool        g_last_hud_wifi = false;
bool        g_last_hud_ble  = false;
uint32_t    g_last_hud_ms   = 0;
float       g_fps_ema       = 30.0f;
uint32_t    g_last_frame_us = 0;

void drawTopHud(const OverlayState& ov) {
    auto& tft = Display::gfx();
    tft.startWrite();
    tft.fillRect(42, 6, 196, 20, 0x0000);

    if (ov.cam_live) {
        tft.fillCircle(52, 16, 4, tft.color565(255, 32, 32));
        tft.setTextColor(tft.color565(255, 70, 70), 0x0000);
        tft.setTextSize(1);
        tft.setCursor(62, 12);
        tft.print("LIVE");
    } else {
        const uint16_t c_wifi = ov.wifi_ok ? tft.color565(0, 229, 255) : tft.color565(45, 55, 65);
        const uint16_t c_ble  = ov.ble_ok ? tft.color565(90, 175, 255) : tft.color565(45, 55, 65);
        tft.fillCircle(50, 16, 3, c_wifi);
        tft.fillCircle(62, 16, 3, c_ble);
    }

    const int      bx   = 206;
    const int      by   = 10;
    const uint16_t bcol = (ov.battery_pct <= 10)
                              ? tft.color565(255, 60, 60)
                              : ((ov.battery_pct <= 20) ? tft.color565(255, 185, 30)
                                                        : tft.color565(0, 229, 255));
    tft.drawRect(bx, by, 24, 12, bcol);
    tft.fillRect(bx + 24, by + 3, 2, 6, bcol);
    const int fill_w = (static_cast<int>(ov.battery_pct) * 20) / 100;
    if (fill_w > 0) {
        tft.fillRect(bx + 2, by + 2, fill_w, 8, bcol);
    }
    char buf[8];
    snprintf(buf, sizeof(buf), "%u%%", static_cast<unsigned>(ov.battery_pct));
    tft.setTextColor(tft.color565(170, 215, 230), 0x0000);
    tft.setTextSize(1);
    tft.setCursor(174, 12);
    tft.print(buf);
    tft.endWrite();
}

void drawSystemOverlay(const OverlayState& ov) {
    auto& tft = Display::gfx();
    tft.startWrite();
    tft.fillScreen(0x0000);
    tft.setTextDatum(lgfx::middle_center);

    switch (ov.mode) {
        case OverlayMode::PairingPin: {
            tft.setTextColor(tft.color565(0, 229, 255), 0x0000);
            tft.setTextSize(2);
            tft.drawString("PAIRING PIN", 140, 66);
            tft.drawRoundRect(54, 96, 172, 54, 10, tft.color565(0, 229, 255));
            tft.setTextColor(0xFFFF, 0x0000);
            tft.setTextSize(3);
            tft.drawString(ov.pin_text, 140, 123);
            tft.setTextColor(tft.color565(140, 175, 190), 0x0000);
            tft.setTextSize(1);
            tft.drawString("WiFi: NekoRover-Setup | BLE Ready", 140, 178);
            break;
        }
        case OverlayMode::OtaConfirmTap: {
            tft.setTextColor(tft.color565(0, 229, 255), 0x0000);
            tft.setTextSize(2);
            tft.drawString("UPDATE READY", 140, 82);
            tft.setTextColor(0xFFFF, 0x0000);
            tft.setTextSize(2);
            tft.drawString("TAP ROOF TO OK", 140, 128);
            break;
        }
        case OverlayMode::OtaProgress: {
            tft.setTextColor(tft.color565(0, 229, 255), 0x0000);
            tft.setTextSize(2);
            tft.drawString("UPDATING...", 140, 80);
            tft.drawRoundRect(50, 114, 180, 24, 6, tft.color565(0, 229, 255));
            const int w = (static_cast<int>(ov.progress_pct) * 174) / 100;
            if (w > 0) tft.fillRoundRect(53, 117, w, 18, 4, tft.color565(0, 229, 255));
            char pbuf[12];
            snprintf(pbuf, sizeof(pbuf), "%u%%", static_cast<unsigned>(ov.progress_pct));
            tft.setTextColor(0xFFFF, 0x0000);
            tft.setTextSize(2);
            tft.drawString(pbuf, 140, 166);
            break;
        }
        case OverlayMode::FactoryResetCountdown: {
            tft.setTextColor(tft.color565(255, 80, 60), 0x0000);
            tft.setTextSize(2);
            tft.drawString("FACTORY RESET", 140, 80);
            tft.drawRoundRect(50, 114, 180, 24, 6, tft.color565(255, 80, 60));
            const int w = (static_cast<int>(ov.progress_pct) * 174) / 100;
            if (w > 0) tft.fillRoundRect(53, 117, w, 18, 4, tft.color565(255, 80, 60));
            tft.setTextColor(tft.color565(190, 190, 190), 0x0000);
            tft.setTextSize(1);
            tft.drawString("Release roof to cancel", 140, 166);
            break;
        }
        case OverlayMode::LowBatteryHalt: {
            tft.setTextColor(tft.color565(255, 65, 65), 0x0000);
            tft.setTextSize(2);
            tft.drawString("BATTERY < 5%", 140, 86);
            tft.setTextColor(0xFFFF, 0x0000);
            tft.setTextSize(2);
            tft.drawString("PLUG USB-C", 140, 128);
            tft.setTextColor(tft.color565(150, 165, 175), 0x0000);
            tft.setTextSize(1);
            tft.drawString("Entering Deep Sleep...", 140, 168);
            break;
        }
        default:
            break;
    }
    tft.setTextDatum(lgfx::top_left);
    tft.endWrite();
}

#ifndef NEKO_SIM_HOST
// =============================================================================
// 3. Zero-Malloc ESP32-S3 AnimatedGIF Decoder with Real-Time Cyan-Blue Tint
// =============================================================================
AnimatedGIF g_gif;
bool        g_gif_open     = false;
EmotionId   g_cur_emo      = EmotionId::Count;
uint32_t    g_next_gif_ms  = 0;
uint16_t    g_line_buf[280];
float       g_gx_smooth    = 0.0f;
float       g_gy_smooth    = 0.0f;
float       g_idle_sx      = 0.0f;
float       g_idle_sy      = 0.0f;
uint32_t    g_next_sacc_ms = 1800u;
uint32_t    g_sacc_rng     = 0x7A31C95Eu;
int         g_draw_dx      = 0;
int         g_draw_dy      = 0;

void gifDrawCb(GIFDRAW* pDraw) {
    const int y = pDraw->iY + pDraw->y + g_draw_dy;
    if (y < 26 || y >= Display::kScreenH) return;  // Preserve rounded-corner-safe Top HUD!

    const int       w    = (pDraw->iWidth > 280) ? 280 : pDraw->iWidth;
    const uint8_t*  s    = pDraw->pPixels;
    const uint16_t* pal  = pDraw->pPalette;
    auto&           tft  = Display::gfx();
    const int       xoff = pDraw->iX + g_draw_dx;

    // Clip horizontally to 0..279 when live gaze shifts the GIF left/right
    int x0 = 0;
    int x1 = w;
    if (xoff < 0) x0 = -xoff;
    if (xoff + x1 > Display::kScreenW) x1 = Display::kScreenW - xoff;
    if (x0 >= x1) return;

    if (pDraw->ucHasTransparency) {
        const uint8_t transp = pDraw->ucTransparent;
        int           x      = x0;
        while (x < x1) {
            while (x < x1 && s[x] == transp) ++x;
            const int run_start = x;
            while (x < x1 && s[x] != transp) {
                const uint16_t raw        = pal[s[x]];
                const uint8_t  lum        = static_cast<uint8_t>(((raw >> 5) & 0x3Fu) << 2);
                g_line_buf[x - run_start] = g_blue_lut[lum];
                ++x;
            }
            const int run_len = x - run_start;
            if (run_len > 0) {
                tft.pushImage(xoff + run_start, y, run_len, 1, g_line_buf);
            }
        }
    } else {
        const int draw_w = x1 - x0;
        for (int x = x0; x < x1; ++x) {
            const uint16_t raw = pal[s[x]];
            const uint8_t  lum = static_cast<uint8_t>(((raw >> 5) & 0x3Fu) << 2);
            g_line_buf[x - x0] = g_blue_lut[lum];
        }
        tft.pushImage(xoff + x0, y, draw_w, 1, g_line_buf);
    }
}

void openEmotionGif(EmotionId emo) {
    if (g_gif_open) {
        g_gif.close();
        g_gif_open = false;
    }
    const OttoGifAsset& asset = getOttoGifAsset(static_cast<OttoGifId>(emo));
    auto&               tft   = Display::gfx();
    tft.startWrite();
    tft.fillRect(0, 26, Display::kScreenW, Display::kScreenH - 26, 0x0000);
    tft.endWrite();

    if (g_gif.open(const_cast<uint8_t*>(asset.data), static_cast<int>(asset.size), gifDrawCb)) {
        g_gif_open = true;
        g_cur_emo  = emo;
    }
}
#endif

}  // namespace

namespace EyeRenderer {

void init() {
    buildCyanBlueLut();
#ifndef NEKO_SIM_HOST
    g_gif.begin(GIF_PALETTE_RGB565_LE);
    g_gif_open    = false;
    g_cur_emo     = EmotionId::Count;
    g_next_gif_ms = 0;
#endif
    g_last_ov_mode  = OverlayMode::None;
    g_last_ov_pct   = 255;
    g_last_hud_batt = 255;
    g_last_hud_ms   = 0;
}

void renderFrame(float dt_sec, uint32_t now_ms, const EyeStateSnapshot& eye, const OverlayState& ov) {
    const uint32_t t0 = micros();
    if (dt_sec < 0.001f) dt_sec = 0.016f;
    if (dt_sec > 0.100f) dt_sec = 0.100f;

    // 1. Exclusive System Overlays (Pairing PIN, OTA, Factory Reset, Low-Batt Halt)
    if (ov.mode != OverlayMode::None) {
        if (ov.mode != g_last_ov_mode || ov.progress_pct != g_last_ov_pct) {
            drawSystemOverlay(ov);
            g_last_ov_mode = ov.mode;
            g_last_ov_pct  = ov.progress_pct;
        }
        g_last_frame_us = micros() - t0;
        return;
    }
    if (g_last_ov_mode != OverlayMode::None) {
        Display::gfx().fillScreen(0x0000);
        g_last_ov_mode  = OverlayMode::None;
        g_last_hud_batt = 255;
#ifndef NEKO_SIM_HOST
        g_cur_emo = EmotionId::Count;  // Force clean GIF reopen
#endif
    }

#ifndef NEKO_SIM_HOST
    // 2. Open / switch embedded 240x240 Otto Animated GIF when emotion changes
    if (eye.emotion != g_cur_emo || !g_gif_open) {
        openEmotionGif(eye.emotion);
        g_next_gif_ms = now_ms;
    }

    // 3. Live Dynamic Gaze (1:1 turn direction) + Crisp Idle Left/Center/Right Glances!
    const bool allow_sacc = (eye.emotion != EmotionId::Sleepy && eye.emotion != EmotionId::Dizzy &&
                             eye.emotion != EmotionId::Cool);
    if (allow_sacc && static_cast<int32_t>(now_ms - g_next_sacc_ms) >= 0) {
        g_sacc_rng ^= g_sacc_rng << 13;
        g_sacc_rng ^= g_sacc_rng >> 17;
        g_sacc_rng ^= g_sacc_rng << 5;
        static constexpr float kIdleDirs[6] = {-1.0f, 0.0f, 1.0f, -0.75f, 0.75f, 0.0f};
        g_idle_sx      = kIdleDirs[g_sacc_rng % 6u];
        g_idle_sy      = (static_cast<float>((g_sacc_rng >> 8) & 0xFFu) / 127.5f - 1.0f) * 0.30f;
        g_next_sacc_ms = now_ms + 1500u + (g_sacc_rng % 1700u);
    }
    const float tgt_gx = (fabsf(eye.gaze_x) > 0.05f) ? eye.gaze_x : (allow_sacc ? g_idle_sx : 0.0f);
    const float tgt_gy = (fabsf(eye.gaze_y) > 0.05f) ? eye.gaze_y : (allow_sacc ? g_idle_sy : 0.0f);
    const float alpha  = fminf(1.0f, dt_sec * 13.0f);
    g_gx_smooth += (tgt_gx * 22.0f - g_gx_smooth) * alpha;
    g_gy_smooth += (tgt_gy * 11.0f - g_gy_smooth) * alpha;

    // 4. Advance GIF frame at natural calm EMO cadence (~1.45x gentler + natural loop hold)
    if (g_gif_open && static_cast<int32_t>(now_ms - g_next_gif_ms) >= 0) {
        const int new_dx = static_cast<int>(roundf(g_gx_smooth));
        const int new_dy = static_cast<int>(roundf(g_gy_smooth));
        auto&     tft    = Display::gfx();
        tft.startWrite();
        if (new_dx != g_draw_dx || new_dy != g_draw_dy) {
            // Clear margins cleanly when live gaze shifts position
            tft.fillRect(0, 26, Display::kScreenW, Display::kScreenH - 26, 0x0000);
            g_draw_dx = new_dx;
            g_draw_dy = new_dy;
        }
        int       frame_delay_ms = 55;
        const int rc             = g_gif.playFrame(false, &frame_delay_ms);
        tft.endWrite();
        if (rc == 0) {
            // Reached end of loop -> natural resting pause before next blink/cycle
            g_gif.reset();
            const uint32_t hold_ms = (g_cur_emo == EmotionId::Neutral) ? 1100u : 280u;
            g_next_gif_ms          = now_ms + hold_ms;
        } else {
            int paced = static_cast<int>(static_cast<float>(frame_delay_ms) * 1.45f);
            if (paced < 55) paced = 55;
            g_next_gif_ms = now_ms + static_cast<uint32_t>(paced);
        }
    }
#else
    // Host HIL simulation path: draw clean cyan-blue eye indicator band
    auto& tft = Display::gfx();
    tft.fillRect(Display::kEyeBandX + 30, Display::kEyeBandY + 30, 60, 70, g_blue_lut[230]);
    tft.fillRect(Display::kEyeBandX + 150, Display::kEyeBandY + 30, 60, 70, g_blue_lut[230]);
#endif

    // 4. Low-rate Top HUD update (2 Hz max)
    if ((now_ms - g_last_hud_ms >= 500u) &&
        (ov.battery_pct != g_last_hud_batt || ov.cam_live != g_last_hud_cam ||
         ov.charging != g_last_hud_chg || ov.wifi_ok != g_last_hud_wifi || ov.ble_ok != g_last_hud_ble)) {
        drawTopHud(ov);
        g_last_hud_batt = ov.battery_pct;
        g_last_hud_cam  = ov.cam_live;
        g_last_hud_chg  = ov.charging;
        g_last_hud_wifi = ov.wifi_ok;
        g_last_hud_ble  = ov.ble_ok;
        g_last_hud_ms   = now_ms;
    }

    g_last_frame_us      = micros() - t0;
    const float inst_fps = 1.0f / dt_sec;
    g_fps_ema            = g_fps_ema * 0.92f + inst_fps * 0.08f;
}

float getMeasuredFps() {
    return g_fps_ema;
}

uint32_t getLastFrameUs() {
    return g_last_frame_us;
}

}  // namespace EyeRenderer

#include "behavior/eye_renderer.h"
#include "assets/otto_gifs.h"
#include "drivers/audio_full_duplex.h"
#include "drivers/display_st7789.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef NEKO_SIM_HOST
#include <AnimatedGIF.h>
#endif

namespace {

// =============================================================================
// 1. 256-Level Glowing EMO Cyan-Blue Pre-Swapped RGB565 LUT (#000000 -> #00E5FF -> #B8FAFF)
//    Pre-swapped big-endian wire order matches Display::init() setSwapBytes(false) & pushStripeDma!
// =============================================================================
uint16_t        g_blue_lut_sw[256];
uint16_t        g_night_lut_sw[256];
const uint16_t* g_active_lut    = g_blue_lut_sw;
bool            g_cur_night_dim = false;

inline uint16_t swap16(uint16_t v) {
    return static_cast<uint16_t>((v >> 8) | (v << 8));
}

void buildCyanBlueLut() {
    // Vivid electric EMO/Vector cyan (#000000 -> #0094CC edge -> #00E5FF neon body -> #78F4FF core)
    // Plus a soft 32%-luminance deep-indigo night LUT for Sleep / dark-room mode (zero bedroom glare!)
    for (int i = 0; i < 256; ++i) {
        if (i < 22) {
            g_blue_lut_sw[i]  = 0x0000;
            g_night_lut_sw[i] = 0x0000;
            continue;
        }
        const float   t  = static_cast<float>(i - 22) / 233.0f;
        const float   s  = t * t * (3.0f - 2.0f * t);  // Smooth anti-aliased S-curve
        const float   hi = (i > 225) ? (static_cast<float>(i - 225) / 30.0f) : 0.0f;
        const uint8_t r  = static_cast<uint8_t>(110.0f * hi * hi);
        const uint8_t g  = static_cast<uint8_t>(fminf(255.0f, 229.0f * s + 18.0f * hi));
        const uint8_t b  = static_cast<uint8_t>(fminf(255.0f, 255.0f * powf(s, 0.85f)));
        const uint16_t c = static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
        g_blue_lut_sw[i] = swap16(c);

        const uint8_t nr  = static_cast<uint8_t>(r * 0.25f);
        const uint8_t ng  = static_cast<uint8_t>(g * 0.30f);
        const uint8_t nb  = static_cast<uint8_t>(b * 0.42f);
        const uint16_t nc = static_cast<uint16_t>(((nr & 0xF8u) << 8) | ((ng & 0xFCu) << 3) | (nb >> 3));
        g_night_lut_sw[i] = swap16(nc);
    }
    g_active_lut = g_blue_lut_sw;
}

bool isSeamlessLoop(EmotionId emo) {
    switch (emo) {
        case EmotionId::Dizzy:
        case EmotionId::Sleepy:
        case EmotionId::Crying:
        case EmotionId::Loving:
        case EmotionId::Laughing:
        case EmotionId::Shocked:
            return true;
        default:
            return false;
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
float       g_fps_ema       = 60.0f;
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
    const uint16_t bcol = ov.charging
                              ? tft.color565(46, 229, 157)
                              : ((ov.battery_pct <= 10)
                                     ? tft.color565(255, 60, 60)
                                     : ((ov.battery_pct <= 20) ? tft.color565(255, 185, 30)
                                                               : tft.color565(0, 229, 255)));
    tft.drawRect(bx, by, 24, 12, bcol);
    tft.fillRect(bx + 24, by + 3, 2, 6, bcol);
    const int fill_w = (static_cast<int>(ov.battery_pct) * 20) / 100;
    if (fill_w > 0) {
        tft.fillRect(bx + 2, by + 2, fill_w, 8, bcol);
    }
    if (ov.charging) {
        tft.drawLine(bx + 13, by + 2, bx + 9, by + 6, 0x0000);
        tft.drawLine(bx + 9, by + 6, bx + 14, by + 6, 0x0000);
        tft.drawLine(bx + 14, by + 6, bx + 10, by + 10, 0x0000);
    }
    char buf[8];
    snprintf(buf, sizeof(buf), "%u%%", static_cast<unsigned>(ov.battery_pct));
    tft.setTextColor(tft.color565(170, 215, 230), 0x0000);
    tft.setTextSize(1);
    tft.setCursor(174, 12);
    tft.print(buf);
    tft.endWrite();
}

void drawSystemOverlay(const OverlayState& ov, bool full_redraw) {
    auto& tft = Display::gfx();
    tft.startWrite();
    if (full_redraw) {
        tft.fillScreen(0x0000);
    }
    tft.setTextDatum(lgfx::middle_center);

    switch (ov.mode) {
        case OverlayMode::BootWake:
            tft.setTextColor(tft.color565(0, 229, 255), 0x0000);
            tft.setTextSize(2);
            tft.drawString("NEKOROVER", 140, 108);
            tft.setTextColor(tft.color565(140, 185, 200), 0x0000);
            tft.setTextSize(1);
            tft.drawString("Waking up...", 140, 138);
            break;
        case OverlayMode::PowerDipToast:
            tft.setTextColor(tft.color565(255, 185, 30), 0x0000);
            tft.setTextSize(2);
            tft.drawString("POWER DIP", 140, 108);
            tft.setTextColor(tft.color565(180, 195, 205), 0x0000);
            tft.setTextSize(1);
            tft.drawString("Speed capped for safety", 140, 138);
            break;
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
        case OverlayMode::OtaConfirmTap:
            tft.setTextColor(tft.color565(0, 229, 255), 0x0000);
            tft.setTextSize(2);
            tft.drawString("UPDATE READY", 140, 82);
            tft.setTextColor(0xFFFF, 0x0000);
            tft.setTextSize(2);
            tft.drawString("TAP ROOF TO OK", 140, 128);
            break;
        case OverlayMode::OtaProgress: {
            if (full_redraw) {
                tft.setTextColor(tft.color565(0, 229, 255), 0x0000);
                tft.setTextSize(2);
                tft.drawString("UPDATING...", 140, 80);
                tft.drawRoundRect(50, 114, 180, 24, 6, tft.color565(0, 229, 255));
            }
            tft.fillRect(53, 117, 174, 18, 0x0000);
            const int w = (static_cast<int>(ov.progress_pct) * 174) / 100;
            if (w > 0) tft.fillRoundRect(53, 117, w, 18, 4, tft.color565(0, 229, 255));
            tft.fillRect(96, 154, 88, 24, 0x0000);
            char pbuf[12];
            snprintf(pbuf, sizeof(pbuf), "%u%%", static_cast<unsigned>(ov.progress_pct));
            tft.setTextColor(0xFFFF, 0x0000);
            tft.setTextSize(2);
            tft.drawString(pbuf, 140, 166);
            break;
        }
        case OverlayMode::FactoryResetCountdown: {
            if (full_redraw) {
                tft.setTextColor(tft.color565(255, 80, 60), 0x0000);
                tft.setTextSize(2);
                tft.drawString("FACTORY RESET", 140, 80);
                tft.drawRoundRect(50, 114, 180, 24, 6, tft.color565(255, 80, 60));
                tft.setTextColor(tft.color565(190, 190, 190), 0x0000);
                tft.setTextSize(1);
                tft.drawString("Release roof to cancel", 140, 166);
            }
            tft.fillRect(53, 117, 174, 18, 0x0000);
            const int w = (static_cast<int>(ov.progress_pct) * 174) / 100;
            if (w > 0) tft.fillRoundRect(53, 117, w, 18, 4, tft.color565(255, 80, 60));
            break;
        }
        case OverlayMode::LowBatteryHalt:
            tft.setTextColor(tft.color565(255, 65, 65), 0x0000);
            tft.setTextSize(2);
            tft.drawString("BATTERY < 5%", 140, 78);
            tft.setTextColor(0xFFFF, 0x0000);
            tft.setTextSize(2);
            tft.drawString("PLUG USB-C", 140, 116);
            tft.setTextColor(tft.color565(150, 165, 175), 0x0000);
            tft.setTextSize(1);
            tft.drawString("or tap roof / auto-retry", 140, 154);
            tft.drawString("Entering deep sleep...", 140, 172);
            break;
        default:
            break;
    }
    tft.setTextDatum(lgfx::top_left);
    tft.endWrite();
}

#ifndef NEKO_SIM_HOST
// =============================================================================
// 3. Delta-Safe PSRAM Canvas + 60 Hz Ping-Pong DMA Blit (Zero Flicker / Zero Corruption!)
// =============================================================================
AnimatedGIF g_gif;
uint16_t*   g_psram_canvas = nullptr;  // 280x240 pre-swapped RGB565 (134.4 KB in 8MB Octal PSRAM)
bool        g_gif_open     = false;
EmotionId   g_cur_emo      = EmotionId::Count;
uint32_t    g_next_gif_ms  = 0;

// Previous frame disposal-2 tracking
bool        g_prev_disp2   = false;
int         g_prev_x       = 0;
int         g_prev_y       = 0;
int         g_prev_w       = 0;
int         g_prev_h       = 0;

// Smooth 60 Hz live gaze + idle glances + subtle emotion pop
float       g_gx_smooth    = 0.0f;
float       g_gy_smooth    = 0.0f;
float       g_idle_sx      = 0.0f;
float       g_idle_sy            = 0.0f;
uint32_t    g_next_sacc_ms       = 1800u;
uint32_t    g_sacc_rng           = 0x7A31C95Eu;
bool        g_drew_this_call     = false;
bool        g_loop_reset_pending = false;

void clearCanvasRect(int x0, int y0, int w, int h) {
    if (!g_psram_canvas) return;
    if (x0 < 0) { w += x0; x0 = 0; }
    if (y0 < 0) { h += y0; y0 = 0; }
    if (x0 + w > Display::kScreenW) w = Display::kScreenW - x0;
    if (y0 + h > Display::kScreenH) h = Display::kScreenH - y0;
    if (w <= 0 || h <= 0) return;
    for (int y = y0; y < y0 + h; ++y) {
        memset(g_psram_canvas + y * Display::kScreenW + x0, 0, static_cast<size_t>(w) * sizeof(uint16_t));
    }
}

void gifDrawToPsramCb(GIFDRAW* pDraw) {
    if (!g_psram_canvas) return;
    g_drew_this_call = true;
    if (pDraw->y == 0) {
        if (g_prev_disp2) {
            clearCanvasRect(g_prev_x, g_prev_y, g_prev_w, g_prev_h);
        }
        g_prev_disp2 = (pDraw->ucDisposalMethod == 2);
        g_prev_x     = pDraw->iX;
        g_prev_y     = pDraw->iY;
        g_prev_w     = pDraw->iWidth;
        g_prev_h     = pDraw->iHeight;
    }

    const int y = pDraw->iY + pDraw->y;
    if (y < 0 || y >= Display::kScreenH) return;

    const int       x0  = pDraw->iX;
    int             w   = pDraw->iWidth;
    if (x0 < 0 || x0 >= Display::kScreenW) return;
    if (x0 + w > Display::kScreenW) w = Display::kScreenW - x0;

    const uint8_t*  s   = pDraw->pPixels;
    const uint16_t* pal = pDraw->pPalette;
    uint16_t*       dst = g_psram_canvas + y * Display::kScreenW + x0;

    if (pDraw->ucHasTransparency) {
        const uint8_t transp = pDraw->ucTransparent;
        for (int x = 0; x < w; ++x) {
            if (s[x] == transp) continue;
            const uint16_t raw = pal[s[x]];
            const uint8_t  g6  = static_cast<uint8_t>((raw >> 5) & 0x3Fu);
            const uint8_t  lum = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
            dst[x]             = g_active_lut[lum];
        }
    } else {
        for (int x = 0; x < w; ++x) {
            const uint16_t raw = pal[s[x]];
            const uint8_t  g6  = static_cast<uint8_t>((raw >> 5) & 0x3Fu);
            const uint8_t  lum = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
            dst[x]             = g_active_lut[lum];
        }
    }
}

void openEmotionGif(EmotionId emo) {
    if (g_gif_open) {
        g_gif.close();
        g_gif_open = false;
    }
    const uint8_t idx = static_cast<uint8_t>(emo);
    const OttoGifId gid = (idx < static_cast<uint8_t>(EmotionId::Count))
                              ? static_cast<OttoGifId>(idx)
                              : OttoGifId::Neutral;
    const OttoGifAsset& asset = getOttoGifAsset(gid);

    if (g_psram_canvas) {
        memset(g_psram_canvas, 0, Display::kScreenW * Display::kScreenH * sizeof(uint16_t));
    }
    g_prev_disp2         = false;
    g_loop_reset_pending = false;

    if (g_gif.open(const_cast<uint8_t*>(asset.data), static_cast<int>(asset.size), gifDrawToPsramCb)) {
        g_gif_open = true;
        g_cur_emo  = emo;
    }
}

// Streams rows 26..239 of the PSRAM canvas shifted by (dx, dy) + vertical squash-pop scale_y via DMA!
void blitPsramCanvasDma(int dx, int dy, float scale_y) {
    if (!g_psram_canvas) return;
    if (scale_y < 0.12f) scale_y = 0.12f;
    const float inv_sy = 1.0f / scale_y;
    constexpr float kEyeMidY = 132.0f;

    Display::beginBatch();
    int stripe_idx = 0;
    for (int y_dst = Display::kEyeBandY; y_dst < Display::kScreenH; y_dst += Display::kStripeH) {
        const int h   = ((y_dst + Display::kStripeH) <= Display::kScreenH)
                            ? Display::kStripeH
                            : (Display::kScreenH - y_dst);
        uint16_t* buf = Display::getStripeBuffer(stripe_idx & 1);
        if (!buf) {
            Display::endBatch();
            return;
        }
        for (int r = 0; r < h; ++r) {
            const float yf    = static_cast<float>(y_dst + r - dy);
            const int   y_src = (fabsf(scale_y - 1.0f) < 0.01f)
                                    ? static_cast<int>(yf)
                                    : static_cast<int>(kEyeMidY + (yf - kEyeMidY) * inv_sy + 0.5f);
            uint16_t*   row   = buf + r * Display::kScreenW;
            if (y_src < Display::kEyeBandY || y_src >= Display::kScreenH) {
                memset(row, 0, Display::kScreenW * sizeof(uint16_t));
                continue;
            }
            const uint16_t* src = g_psram_canvas + y_src * Display::kScreenW;
            if (dx == 0) {
                memcpy(row, src, Display::kScreenW * sizeof(uint16_t));
            } else if (dx > 0) {
                const int cl = (dx < Display::kScreenW) ? dx : Display::kScreenW;
                memset(row, 0, static_cast<size_t>(cl) * sizeof(uint16_t));
                if (cl < Display::kScreenW) {
                    memcpy(row + cl, src, static_cast<size_t>(Display::kScreenW - cl) * sizeof(uint16_t));
                }
            } else {
                const int sh = (-dx < Display::kScreenW) ? -dx : Display::kScreenW;
                const int cp = Display::kScreenW - sh;
                if (cp > 0) {
                    memcpy(row, src + sh, static_cast<size_t>(cp) * sizeof(uint16_t));
                }
                memset(row + cp, 0, static_cast<size_t>(sh) * sizeof(uint16_t));
            }
        }
        if (stripe_idx > 0) Display::waitDma();
        Display::pushStripeDma(0, y_dst, Display::kScreenW, h, buf);
        ++stripe_idx;
    }
    Display::waitDma();
    Display::endBatch();
}
#endif

}  // namespace

namespace EyeRenderer {

void init() {
    buildCyanBlueLut();
#ifndef NEKO_SIM_HOST
    if (!g_psram_canvas) {
        g_psram_canvas = static_cast<uint16_t*>(
            heap_caps_calloc(Display::kScreenW * Display::kScreenH, sizeof(uint16_t), MALLOC_CAP_SPIRAM));
    }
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
    static char g_last_pin[7]{};
    if (ov.mode != OverlayMode::None) {
        const bool mode_changed = (ov.mode != g_last_ov_mode);
        const bool pin_changed  = (ov.mode == OverlayMode::PairingPin) && (strncmp(ov.pin_text, g_last_pin, 6) != 0);
        const bool pct_changed  = (ov.progress_pct != g_last_ov_pct);
        if (mode_changed || pin_changed || pct_changed) {
            drawSystemOverlay(ov, mode_changed || pin_changed);
            g_last_ov_mode = ov.mode;
            g_last_ov_pct  = ov.progress_pct;
            strncpy(g_last_pin, ov.pin_text, 6);
            g_last_pin[6] = '\0';
        }
        g_last_frame_us = micros() - t0;
        return;
    }
    if (g_last_ov_mode != OverlayMode::None) {
        Display::gfx().fillScreen(0x0000);
        g_last_ov_mode  = OverlayMode::None;
        g_last_hud_batt = 255;
#ifndef NEKO_SIM_HOST
        g_cur_emo = EmotionId::Count;
#endif
    }

#ifndef NEKO_SIM_HOST
    // 1b. Switch day/night LUT BEFORE decoding frame 0 so there is zero 1-frame wrong-color flash!
    if (eye.night_dim != g_cur_night_dim) {
        g_cur_night_dim      = eye.night_dim;
        g_active_lut         = g_cur_night_dim ? g_night_lut_sw : g_blue_lut_sw;
        g_loop_reset_pending = true;
        g_next_gif_ms        = now_ms;
    }

    // 2. Smooth 115 ms liquid blink-wipe / squash-pop transition between emotions (zero hard slide-cuts!)
    static uint32_t g_trans_start_ms = 0;
    if (eye.emotion != g_cur_emo || !g_gif_open) {
        openEmotionGif(eye.emotion);
        g_next_gif_ms    = now_ms;
        g_trans_start_ms = now_ms;
    }

    // 3. Advance GIF frame into persistent PSRAM canvas (zero black flash, zero stale-pixel bleed!)
    if (g_gif_open && static_cast<int32_t>(now_ms - g_next_gif_ms) >= 0) {
        if (g_loop_reset_pending) {
            if (g_psram_canvas) {
                memset(g_psram_canvas, 0, Display::kScreenW * Display::kScreenH * sizeof(uint16_t));
            }
            g_gif.reset();
            g_prev_disp2         = false;
            g_loop_reset_pending = false;
        }
        int frame_delay_ms = 65;
        g_drew_this_call   = false;
        int rc             = g_gif.playFrame(false, &frame_delay_ms);
        if (rc == 0 && !g_drew_this_call && isSeamlessLoop(g_cur_emo)) {
            if (g_psram_canvas) {
                memset(g_psram_canvas, 0, Display::kScreenW * Display::kScreenH * sizeof(uint16_t));
            }
            g_gif.reset();
            g_prev_disp2     = false;
            frame_delay_ms   = 65;
            g_drew_this_call = false;
            rc               = g_gif.playFrame(false, &frame_delay_ms);
        }
        const int paced = (frame_delay_ms < 60) ? 65 : frame_delay_ms;
        if (rc == 0) {
            // Keep final frame visible for its pause/delay; clear & reset on the NEXT scheduled tick!
            g_loop_reset_pending = true;
            if (g_cur_emo == EmotionId::Neutral) {
                g_sacc_rng ^= g_sacc_rng << 13;
                g_sacc_rng ^= g_sacc_rng >> 17;
                g_sacc_rng ^= g_sacc_rng << 5;
                const bool dbl_blink = ((g_sacc_rng & 0xFFu) < 38u);  // 15% natural double-blink
                g_next_gif_ms        = now_ms + (dbl_blink ? 180u : (1800u + (g_sacc_rng % 2600u)));
            } else if (isSeamlessLoop(g_cur_emo)) {
                g_next_gif_ms = now_ms + static_cast<uint32_t>(paced);
            } else {
                g_next_gif_ms = now_ms + 220u;
            }
        } else {
            g_next_gif_ms = now_ms + static_cast<uint32_t>(paced);
        }
    }

    // 4. Live Gaze Rules (EMO-accurate):
    //    - Idle Left/Center/Right glances ONLY during Neutral!
    //    - Turn gaze (gaze_x) during driving/turning/wave (Neutral, Cool, Happy, Winking, Confused, Angry)
    //    - Look-down gaze (gaze_y > 0.15) when lifted/cliff, EXCEPT centered affectionate/dizzy/relaxed faces
    //    - All other expressive animations stay cleanly centered at (0, 0) so they never look awkward!
    const float arousal = fmaxf(0.0f, fminf(1.0f, eye.arousal));
    const bool  is_calm_breath = (eye.emotion == EmotionId::Neutral) || (eye.emotion == EmotionId::Relaxed) ||
                                 (eye.emotion == EmotionId::Sleepy)  || (eye.emotion == EmotionId::Loving)  ||
                                 (eye.emotion == EmotionId::Happy)   || (eye.emotion == EmotionId::Sad);

    const bool is_neutral   = (eye.emotion == EmotionId::Neutral);
    const bool allow_turn_x = is_neutral || (eye.emotion == EmotionId::Cool) ||
                              (eye.emotion == EmotionId::Happy) || (eye.emotion == EmotionId::Winking) ||
                              (eye.emotion == EmotionId::Confused) || (eye.emotion == EmotionId::Angry);
    const bool lock_center_y = (eye.emotion == EmotionId::Loving) || (eye.emotion == EmotionId::Kissy) ||
                               (eye.emotion == EmotionId::Relaxed) || (eye.emotion == EmotionId::Dizzy);
    const bool allow_gaze_y = !lock_center_y && (fabsf(eye.gaze_y) > 0.15f);

    if (is_neutral && static_cast<int32_t>(now_ms - g_next_sacc_ms) >= 0) {
        g_sacc_rng ^= g_sacc_rng << 13;
        g_sacc_rng ^= g_sacc_rng >> 17;
        g_sacc_rng ^= g_sacc_rng << 5;
        static constexpr float kIdleDirs[6] = {-1.0f, 0.0f, 1.0f, -0.75f, 0.75f, 0.0f};
        g_idle_sx      = kIdleDirs[g_sacc_rng % 6u];
        g_idle_sy      = (static_cast<float>((g_sacc_rng >> 8) & 0xFFu) / 127.5f - 1.0f) * 0.20f;
        // Arousal modulates glance cadence: alert -> brisker glances, sleepy/calm -> slower
        const float pace = 1.25f - 0.45f * arousal;
        g_next_sacc_ms = now_ms + static_cast<uint32_t>((1600u + (g_sacc_rng % 1800u)) * pace);
    }

    const float tgt_gx = (allow_turn_x && fabsf(eye.gaze_x) > 0.05f) ? eye.gaze_x : (is_neutral ? g_idle_sx : 0.0f);
    const float tgt_gy = allow_gaze_y ? eye.gaze_y : (is_neutral ? g_idle_sy : 0.0f);
    const float alpha  = fminf(1.0f, dt_sec * (11.0f + 4.0f * arousal));
    g_gx_smooth += (tgt_gx * 20.0f - g_gx_smooth) * alpha;
    g_gy_smooth += (tgt_gy * 12.0f - g_gy_smooth) * alpha;

    // Subtle ±2 px voice-to-eye micro-bounce while NekoRover chirps!
    const float voice_bounce = AudioFullDuplex::isTxActive() ? (-2.0f * fabsf(sinf(now_ms * 0.025f))) : 0.0f;

    // Robot-centric +gaze_x (right turn) -> screen -X (viewer's left = robot's right!)
    const int   draw_dx   = -static_cast<int>(roundf(g_gx_smooth));
    const float breath_py = is_calm_breath ? ((eye.emotion == EmotionId::Sleepy ? 1.2f : 1.7f) * sinf(now_ms * 0.0028f)) : 0.0f;
    int         draw_dy   = static_cast<int>(roundf(g_gy_smooth + voice_bounce + breath_py));
    if (draw_dy < -6) draw_dy = -6;
    if (draw_dy > 14) draw_dy = 14;

    // 115 ms elastic squash-pop open curve (0.18 -> 1.07 overshoot -> 1.00 settle)
    float scale_y = 1.0f;
    const uint32_t trans_el = now_ms - g_trans_start_ms;
    if (trans_el < 115u) {
        const float p = static_cast<float>(trans_el) / 115.0f;
        if (p < 0.65f) {
            const float k = p / 0.65f;
            scale_y       = 0.18f + 0.89f * (1.0f - (1.0f - k) * (1.0f - k));
        } else {
            const float k = (p - 0.65f) / 0.35f;
            scale_y       = 1.07f - 0.07f * k;
        }
    }

    blitPsramCanvasDma(draw_dx, draw_dy, scale_y);
#else
    auto& tft = Display::gfx();
    tft.fillRect(Display::kEyeBandX, Display::kEyeBandY, Display::kEyeBandW, Display::kEyeBandH, 0x0000);
    const uint8_t idx = static_cast<uint8_t>(eye.emotion);
    if (idx < static_cast<uint8_t>(EmotionId::Count)) {
        const OttoGifAsset& asset = getOttoGifAsset(static_cast<OttoGifId>(idx));
        if (asset.data && asset.size > 6 && memcmp(asset.data, "GIF89a", 6) == 0) {
            tft.fillRect(50, 70, 60, 70, swap16(g_blue_lut_sw[255]));
            tft.fillRect(170, 70, 60, 70, swap16(g_blue_lut_sw[255]));
        }
    }
#endif

    // 5. Low-rate Top HUD update (2 Hz max)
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

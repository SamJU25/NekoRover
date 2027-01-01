#include "behavior/eye_renderer.h"
#include "drivers/display_st7789.h"

#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

// =============================================================================
// 1. Pre-Swapped RGB565 Palette Helper (Zero Runtime Byte-Swap Overhead)
// =============================================================================
inline uint16_t toSwap565(uint8_t r, uint8_t g, uint8_t b) {
    const uint16_t c = static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
    return static_cast<uint16_t>((c >> 8) | (c << 8));
}

// Lookup tables: Cyan-Blue (primary), Warm Pink-Rose (Shy/Love Hearts), Fiery Amber-Red (Grumpy)
uint16_t g_cyan_lut[32];
uint16_t g_pink_lut[32];
uint16_t g_amber_lut[32];

void buildPaletteLut() {
    g_cyan_lut[0]  = 0x0000;
    g_pink_lut[0]  = 0x0000;
    g_amber_lut[0] = 0x0000;
    for (int i = 1; i <= 22; ++i) {
        const float   t       = static_cast<float>(i) / 22.0f;
        const float   g_curve = powf(t, 0.85f);
        g_cyan_lut[i]         = toSwap565(0, static_cast<uint8_t>(229.0f * g_curve), static_cast<uint8_t>(255.0f * g_curve));
        g_pink_lut[i]         = toSwap565(static_cast<uint8_t>(255.0f * g_curve), static_cast<uint8_t>(86.0f * g_curve), static_cast<uint8_t>(148.0f * g_curve));
        g_amber_lut[i]        = toSwap565(static_cast<uint8_t>(255.0f * g_curve), static_cast<uint8_t>(118.0f * g_curve), static_cast<uint8_t>(36.0f * g_curve));
    }
    for (int i = 23; i < 32; ++i) {
        const float t  = static_cast<float>(i - 22) / 9.0f;
        g_cyan_lut[i]  = toSwap565(static_cast<uint8_t>(184.0f * t), static_cast<uint8_t>(229.0f + 21.0f * t), 255);
        g_pink_lut[i]  = toSwap565(255, static_cast<uint8_t>(86.0f + 135.0f * t), static_cast<uint8_t>(148.0f + 82.0f * t));
        g_amber_lut[i] = toSwap565(255, static_cast<uint8_t>(118.0f + 110.0f * t), static_cast<uint8_t>(36.0f + 110.0f * t));
    }
}

// =============================================================================
// 2. 2nd-Order Spring-Damper Physics (EMO / Pixar Organic Motion)
// =============================================================================
struct Spring {
    float val = 0.0f;
    float vel = 0.0f;

    void reset(float v) {
        val = v;
        vel = 0.0f;
    }

    float step(float target, float k, float c, float dt) {
        const float a = k * (target - val) - c * vel;
        vel += a * dt;
        val += vel * dt;
        return val;
    }
};

struct EyeTarget {
    float w;              // half-width or full width (px)
    float h;              // full height (px)
    float r;              // corner radius (px)
    float top_lid_y;      // 0.0 (open) .. 1.0 (closed)
    float top_lid_slope;  // -0.45 (sad/worried outer droop) .. +0.45 (grumpy inner V)
    float top_lid_curve;  // -1.0 (concave arch) .. +1.0 (convex)
    float bot_lid_y;      // 0.0 (open) .. 0.85 (strong cheek-push smile)
    float bot_lid_curve;  // 0.0 (flat) .. +1.0 (Duchenne convex cheek smile ^ ^)
    float glow;           // 0.30 .. 1.00
    float y_offset;       // vertical rest offset (px)
};

struct EmotionSpec {
    EyeTarget left;
    EyeTarget right;
    float     spring_k;
    float     spring_c;
    bool      allow_blink;
    bool      tremor;
    bool      zzz_fx;
    bool      sparkle_fx;
};

// Authentic EMO / Vector / Cozmo emotion presets (asymmetric where expressive, zero AI slop)
EmotionSpec getEmotionSpec(EmotionId id) {
    EmotionSpec s{};
    s.spring_k    = 185.0f;
    s.spring_c    = 22.0f;
    s.allow_blink = true;

    const EyeTarget neutral{66.0f, 80.0f, 22.0f, 0.00f, 0.00f, 0.0f, 0.00f, 0.0f, 0.95f, 0.0f};
    s.left  = neutral;
    s.right = neutral;

    switch (id) {
        case EmotionId::Neutral:
            break;

        case EmotionId::HappyPurring:
            // Classic Pixar/EMO Duchenne smile: soft arched top + strong convex lower cheek push
            s.left  = {72.0f, 74.0f, 26.0f, 0.06f, 0.00f, -0.55f, 0.54f, 0.95f, 1.00f, -3.0f};
            s.right = s.left;
            s.spring_k = 210.0f;
            s.spring_c = 20.0f;
            break;

        case EmotionId::ExcitedPlayful:
            s.left  = {74.0f, 88.0f, 24.0f, 0.00f, 0.00f, 0.0f, 0.30f, 0.70f, 1.00f, -4.0f};
            s.right = s.left;
            s.spring_k   = 260.0f;
            s.spring_c   = 19.0f;
            s.sparkle_fx = true;
            break;

        case EmotionId::CuriousInspecting:
            // Organic pet head-tilt asymmetry: left eye wider & raised, right eye slightly squinted
            s.left  = {72.0f, 86.0f, 24.0f, 0.00f, -0.05f, 0.0f, 0.06f, 0.15f, 1.00f, -3.0f};
            s.right = {58.0f, 70.0f, 20.0f, 0.14f,  0.12f, 0.0f, 0.08f, 0.15f, 0.95f,  2.0f};
            break;

        case EmotionId::StartledScared:
            // Tall, narrow, instant snap + micro-tremor, slight worried outer brow
            s.left  = {50.0f, 94.0f, 16.0f, 0.00f, -0.22f, 0.0f, 0.00f, 0.0f, 1.00f, -4.0f};
            s.right = s.left;
            s.spring_k    = 520.0f;
            s.spring_c    = 28.0f;
            s.allow_blink = false;
            s.tremor      = true;
            break;

        case EmotionId::GrumpyAnnoyed:
            // Sharp inner V-scowl with subtle asymmetry
            s.left  = {70.0f, 68.0f, 14.0f, 0.36f, 0.38f, 0.0f, 0.14f, 0.0f, 0.86f, 2.0f};
            s.right = {70.0f, 66.0f, 14.0f, 0.40f, 0.42f, 0.0f, 0.14f, 0.0f, 0.86f, 2.0f};
            break;

        case EmotionId::SleepyDrowsy:
            // Heavy half-mast eyelids, soft dim cyan
            s.left  = {68.0f, 72.0f, 20.0f, 0.62f, -0.14f, 0.0f, 0.18f, 0.25f, 0.56f, 6.0f};
            s.right = s.left;
            s.spring_k = 46.0f;
            s.spring_c = 14.0f;
            break;

        case EmotionId::SleepingSnoring:
            // Peaceful closed glowing downward crescents (u u) + drifting Zzz overlay
            s.left  = {66.0f, 34.0f, 12.0f, 0.52f, -0.04f, 0.35f, 0.04f, -0.35f, 0.38f, 10.0f};
            s.right = s.left;
            s.spring_k    = 36.0f;
            s.spring_c    = 13.0f;
            s.allow_blink = false;
            s.zzz_fx      = true;
            break;

        case EmotionId::ShyAffectionate:
            // Warm inward soft tilt + sweet smile cheeks
            s.left  = {64.0f, 76.0f, 24.0f, 0.18f, -0.24f, 0.0f, 0.40f, 0.78f, 0.90f, 2.0f};
            s.right = s.left;
            break;

        case EmotionId::DizzyConfused:
            // Mismatched sizes + opposite brow slopes
            s.left  = {58.0f, 58.0f, 26.0f, 0.08f, -0.20f, 0.0f, 0.10f, 0.0f, 0.85f, -5.0f};
            s.right = {70.0f, 70.0f, 30.0f, 0.12f,  0.22f, 0.0f, 0.10f, 0.0f, 0.85f,  5.0f};
            s.spring_k = 140.0f;
            s.spring_c = 15.0f;
            break;

        case EmotionId::AlertListening:
            s.left  = {70.0f, 86.0f, 20.0f, 0.00f, 0.00f, 0.0f, 0.04f, 0.0f, 1.00f, -2.0f};
            s.right = s.left;
            s.spring_k    = 340.0f;
            s.spring_c    = 24.0f;
            s.allow_blink = false;
            break;

        case EmotionId::Exploring:
            s.left  = {68.0f, 78.0f, 22.0f, 0.08f, 0.08f, 0.0f, 0.04f, 0.0f, 0.96f, 0.0f};
            s.right = s.left;
            break;

        default:
            break;
    }
    return s;
}

struct EyeSpringRig {
    Spring w, h, r, top_y, top_slope, top_curve, bot_y, bot_curve, glow, y_off;

    void reset(const EyeTarget& t) {
        w.reset(t.w);
        h.reset(t.h);
        r.reset(t.r);
        top_y.reset(t.top_lid_y);
        top_slope.reset(t.top_lid_slope);
        top_curve.reset(t.top_lid_curve);
        bot_y.reset(t.bot_lid_y);
        bot_curve.reset(t.bot_lid_curve);
        glow.reset(t.glow);
        y_off.reset(t.y_offset);
    }

    void step(const EyeTarget& t, float k, float c, float dt) {
        w.step(t.w, k, c, dt);
        h.step(t.h, k, c, dt);
        r.step(t.r, k, c, dt);
        top_y.step(t.top_lid_y, k, c, dt);
        top_slope.step(t.top_lid_slope, k, c, dt);
        top_curve.step(t.top_lid_curve, k, c, dt);
        bot_y.step(t.bot_lid_y, k, c, dt);
        bot_curve.step(t.bot_lid_curve, k, c, dt);
        glow.step(t.glow, k, c, dt);
        y_off.step(t.y_offset, k, c, dt);
    }
};

struct SolvedEye {
    float cx, cy;       // Relative to eye band (0..240, 0..140)
    float hw, hh, r;
    float top_y, top_slope, top_curve;
    float bot_y, bot_curve;
    float glow;
    bool  is_left;
};

// =============================================================================
// 3. Renderer Runtime State
// =============================================================================
EyeSpringRig g_rig_l, g_rig_r;
Spring       g_gaze_x, g_gaze_y;
uint32_t     g_last_blink_seq   = 0;
uint32_t     g_next_blink_ms    = 3200;
uint32_t     g_blink_start_ms   = 0;
bool         g_blinking         = false;
bool         g_double_blink     = false;
uint32_t     g_next_saccade_ms  = 1500;
float        g_saccade_x        = 0.0f;
float        g_saccade_y        = 0.0f;
uint32_t     g_rng_state        = 0x12345678u;

OverlayMode  g_last_overlay_mode     = OverlayMode::None;
uint8_t      g_last_overlay_progress = 255;
uint8_t      g_last_hud_batt         = 255;
bool         g_last_hud_cam          = false;
bool         g_last_hud_chg          = false;
bool         g_last_hud_wifi         = false;
bool         g_last_hud_ble          = false;
uint32_t     g_last_hud_ms           = 0;

float        g_fps_ema          = 60.0f;
uint32_t     g_last_frame_us    = 0;

inline uint32_t fastRand() {
    uint32_t x = g_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng_state = x;
    return x;
}

inline float randRange(float lo, float hi) {
    return lo + (hi - lo) * (static_cast<float>(fastRand() & 0xFFFFu) / 65535.0f);
}

// Fast rounded-box SDF with curved top/bottom eyelid clipping
inline uint8_t evalEyeIntensity(float px, float py, const SolvedEye& e) {
    const float dx = px - e.cx;
    const float dy = py - e.cy;

    // Quick bounding-box reject (+3px for outer bloom fringe)
    if (fabsf(dx) > e.hw + 3.0f || fabsf(dy) > e.hh + 3.0f) {
        return 0;
    }

    // Signed distance to rounded rectangle (squircle)
    const float qx  = fabsf(dx) - (e.hw - e.r);
    const float qy  = fabsf(dy) - (e.hh - e.r);
    const float ax  = (qx > 0.0f) ? qx : 0.0f;
    const float ay  = (qy > 0.0f) ? qy : 0.0f;
    const float m   = (qx > qy) ? qx : qy;
    const float d0  = sqrtf(ax * ax + ay * ay) + ((m < 0.0f) ? m : 0.0f) - e.r;

    if (d0 > 2.2f) {
        return 0;
    }

    // Normalized horizontal coordinate (-1 inner -> +1 outer, mirrored per eye)
    const float nx = (e.is_left ? -dx : dx) / (e.hw > 1.0f ? e.hw : 1.0f);

    // Upper eyelid line (screen +Y is down; nx=-1 is inner nose -> negate slope so +slope = angry V-scowl)
    const float top_cut_y = -e.hh + (2.0f * e.hh) * e.top_y -
                            e.top_slope * nx * (e.hh * 0.75f) +
                            e.top_curve * (1.0f - nx * nx) * (e.hh * 0.30f);
    const float d_top = top_cut_y - dy;  // > 0 means clipped by upper lid

    // Lower eyelid line (Duchenne convex cheek smile ^ ^)
    const float bot_cut_y = e.hh - (2.0f * e.hh) * e.bot_y -
                            e.bot_curve * (1.0f - nx * nx) * (e.hh * 0.45f);
    const float d_bot = dy - bot_cut_y;  // > 0 means clipped by lower lid

    // Combine SDFs (intersection of eye box with open lid region)
    float d = d0;
    if (d_top > d) d = d_top;
    if (d_bot > d) d = d_bot;

    if (d > 2.0f) {
        return 0;
    }

    // Anti-aliased coverage + subtle outer cyan bloom
    float cov = 0.0f;
    if (d <= -0.75f) {
        cov = 1.0f;
    } else if (d < 0.75f) {
        cov = (0.75f - d) / 1.5f;
    } else {
        // Outer soft glow halo (0.75 .. 2.0 px)
        cov = 0.28f * (2.0f - d) / 1.25f;
    }

    // Subtle top-of-eye optical glass highlight (gives luminous EMO depth!)
    float lvl = cov * 22.0f * e.glow;
    if (d <= -2.0f && dy < -e.hh * 0.15f) {
        const float hi = (-dy - e.hh * 0.15f) / (e.hh * 0.85f);
        lvl += hi * 8.0f * e.glow;
    }

    int idx = static_cast<int>(lvl + 0.5f);
    if (idx < 0) idx = 0;
    if (idx > 31) idx = 31;
    return static_cast<uint8_t>(idx);
}

// =============================================================================
// 4. Rounded-Corner-Safe Top HUD & System Overlays (safe_x: 44..236)
// =============================================================================
void drawTopHud(const OverlayState& ov) {
    auto& tft = Display::gfx();
    tft.startWrite();
    // Clear top HUD band inside rounded-corner safe zone
    tft.fillRect(44, 6, 192, 24, 0x0000);

    // Left side (x=48): Camera LIVE privacy dot + Wi-Fi/BLE micro dots
    if (ov.cam_live) {
        tft.fillCircle(54, 18, 5, tft.color565(255, 45, 55));
        tft.setTextColor(tft.color565(255, 90, 95), 0x0000);
        tft.setTextSize(1);
        tft.setCursor(64, 14);
        tft.print("LIVE");
    } else {
        if (ov.wifi_ok) tft.fillCircle(52, 18, 3, tft.color565(0, 210, 255));
        if (ov.ble_ok)  tft.fillCircle(64, 18, 3, tft.color565(60, 140, 255));
    }

    // Right side (x=186..232): Clean minimal battery icon + %
    const uint16_t batt_col = ov.charging
                                  ? tft.color565(65, 240, 130)
                                  : ((ov.battery_pct <= 10)
                                         ? tft.color565(255, 55, 55)
                                         : ((ov.battery_pct <= 20) ? tft.color565(255, 185, 40)
                                                                   : tft.color565(0, 229, 255)));
    tft.drawRoundRect(204, 11, 24, 13, 2, batt_col);
    tft.fillRect(228, 14, 3, 7, batt_col);
    const uint8_t pct_clamped = (ov.battery_pct > 100) ? 100 : ov.battery_pct;
    const int     fill_w      = (static_cast<int>(pct_clamped) * 20) / 100;
    if (fill_w > 0) {
        tft.fillRect(206, 13, fill_w, 9, batt_col);
    }

    char buf[10];
    snprintf(buf, sizeof(buf), ov.charging ? "+%u%%" : "%u%%", static_cast<unsigned>(pct_clamped));
    tft.setTextColor(tft.color565(170, 195, 205), 0x0000);
    tft.setTextSize(1);
    tft.setCursor(174, 14);
    tft.print(buf);
    tft.endWrite();
}

void drawFullOverlay(const OverlayState& ov, bool full_clear) {
    auto& tft = Display::gfx();
    const uint8_t pct = (ov.progress_pct > 100) ? 100 : ov.progress_pct;
    tft.startWrite();
    if (full_clear) {
        tft.fillScreen(0x0000);
    }
    tft.setTextDatum(lgfx::middle_center);

    switch (ov.mode) {
        case OverlayMode::PairingPin:
            tft.setTextColor(tft.color565(0, 229, 255), 0x0000);
            tft.setTextSize(2);
            tft.drawString("PAIRING MODE", 140, 72);
            tft.setTextColor(0xFFFF, 0x0000);
            tft.setTextSize(4);
            tft.drawString(ov.pin_text, 140, 128);
            tft.setTextColor(tft.color565(140, 155, 165), 0x0000);
            tft.setTextSize(1);
            tft.drawString("BLE / Wi-Fi Setup PIN", 140, 178);
            break;

        case OverlayMode::FactoryResetCountdown:
            if (full_clear) {
                tft.setTextColor(tft.color565(255, 95, 65), 0x0000);
                tft.setTextSize(2);
                tft.drawString("FACTORY RESET", 140, 86);
                tft.drawRoundRect(60, 122, 160, 18, 6, tft.color565(255, 95, 65));
                tft.setTextColor(tft.color565(180, 180, 180), 0x0000);
                tft.setTextSize(1);
                tft.drawString("Keep holding roof to wipe", 140, 164);
            }
            tft.fillRect(63, 125, 154, 12, 0x0000);
            if (pct > 0) {
                tft.fillRoundRect(63, 125, (pct * 154) / 100, 12, 4, tft.color565(255, 95, 65));
            }
            break;

        case OverlayMode::OtaConfirmTap:
            tft.setTextColor(tft.color565(0, 229, 255), 0x0000);
            tft.setTextSize(2);
            tft.drawString("OTA UPDATE", 140, 96);
            tft.setTextColor(0xFFFF, 0x0000);
            tft.setTextSize(2);
            tft.drawString("Tap roof to confirm", 140, 138);
            break;

        case OverlayMode::OtaProgress: {
            char pct_str[24];
            snprintf(pct_str, sizeof(pct_str), "Updating %u%%", static_cast<unsigned>(pct));
            tft.fillRect(54, 78, 172, 28, 0x0000);
            tft.setTextColor(tft.color565(0, 229, 255), 0x0000);
            tft.setTextSize(2);
            tft.drawString(pct_str, 140, 92);
            if (full_clear) {
                tft.drawRoundRect(54, 124, 172, 18, 6, tft.color565(0, 229, 255));
                tft.setTextColor(tft.color565(160, 175, 185), 0x0000);
                tft.setTextSize(1);
                tft.drawString("Do not power off", 140, 164);
            }
            tft.fillRect(57, 127, 166, 12, 0x0000);
            if (pct > 0) {
                tft.fillRoundRect(57, 127, (pct * 166) / 100, 12, 4, tft.color565(0, 229, 255));
            }
            break;
        }

        case OverlayMode::LowBatteryHalt:
            tft.setTextColor(tft.color565(255, 65, 65), 0x0000);
            tft.setTextSize(2);
            tft.drawString("LOW BATTERY", 140, 88);
            tft.setTextColor(0xFFFF, 0x0000);
            tft.drawString("SWITCH OFF", 140, 128);
            tft.setTextColor(tft.color565(180, 190, 200), 0x0000);
            tft.setTextSize(1);
            tft.drawString("Please charge via USB-C", 140, 166);
            break;

        default:
            break;
    }
    tft.endWrite();
}

inline bool isBlockingOverlay(OverlayMode m) {
    return m != OverlayMode::None && m != OverlayMode::BootWake && m != OverlayMode::PowerDipToast;
}

}  // namespace

namespace EyeRenderer {

void init() {
    buildPaletteLut();
    const EmotionSpec spec = getEmotionSpec(EmotionId::SleepingSnoring);
    g_rig_l.reset(spec.left);
    g_rig_r.reset(spec.right);
    g_gaze_x.reset(0.0f);
    g_gaze_y.reset(0.0f);
    g_rng_state = micros() ^ 0xA5A55A5Au;
}

void renderFrame(float dt_sec, uint32_t now_ms, const EyeStateSnapshot& eye, const OverlayState& ov) {
    const uint32_t t0 = micros();
    if (dt_sec < 0.001f) dt_sec = 0.01667f;
    if (dt_sec > 0.050f) dt_sec = 0.050f;

    // 1. Handle Full-Screen Blocking Overlays (OTA / Pairing / Low-Battery Halt) with zero flicker
    if (isBlockingOverlay(ov.mode)) {
        const bool mode_changed = (ov.mode != g_last_overlay_mode);
        const bool pct_changed  = (ov.progress_pct != g_last_overlay_progress) &&
                                  (ov.mode == OverlayMode::OtaProgress ||
                                   ov.mode == OverlayMode::FactoryResetCountdown);
        if (mode_changed || pct_changed) {
            drawFullOverlay(ov, mode_changed);
            g_last_overlay_mode     = ov.mode;
            g_last_overlay_progress = ov.progress_pct;
        }
        g_last_frame_us = micros() - t0;
        return;
    }

    if (isBlockingOverlay(g_last_overlay_mode)) {
        Display::gfx().fillScreen(0x0000);
        g_last_hud_batt         = 255;  // Force HUD redraw
        g_last_overlay_mode     = ov.mode;
        g_last_overlay_progress = 255;
    }

    // 2. Step 2nd-Order Spring Kinematics for Selected Emotion
    const EmotionSpec spec = getEmotionSpec(eye.emotion);
    g_rig_l.step(spec.left, spec.spring_k, spec.spring_c, dt_sec);
    g_rig_r.step(spec.right, spec.spring_k, spec.spring_c, dt_sec);

    // 3. Organic Micro-Saccades (tiny life-like eye darts)
    if (now_ms >= g_next_saccade_ms) {
        if (eye.emotion == EmotionId::SleepingSnoring || eye.emotion == EmotionId::AlertListening) {
            g_saccade_x = 0.0f;
            g_saccade_y = 0.0f;
        } else {
            g_saccade_x = randRange(-4.5f, 4.5f);
            g_saccade_y = randRange(-2.5f, 2.5f);
        }
        g_next_saccade_ms = now_ms + static_cast<uint32_t>(randRange(900.0f, 2400.0f));
    }

    // Gaze spring (snappy 110ms transit, clamped to [-20, +20] so wide eyes never clip band edges)
    const float target_gx = eye.gaze_x * 16.0f + g_saccade_x;
    const float target_gy = eye.gaze_y * 14.0f + g_saccade_y;
    float       gx        = g_gaze_x.step(target_gx, 240.0f, 26.0f, dt_sec);
    float       gy        = g_gaze_y.step(target_gy, 240.0f, 26.0f, dt_sec);
    if (gx < -20.0f) gx = -20.0f;
    if (gx >  20.0f) gx =  20.0f;
    if (gy < -16.0f) gy = -16.0f;
    if (gy >  16.0f) gy =  16.0f;

    // 4. Natural Asymmetric Blinking (wrap-safe signed elapsed time fixes double-blink!)
    if (eye.blink_seq != g_last_blink_seq || eye.force_blink) {
        g_last_blink_seq = eye.blink_seq;
        g_blinking       = true;
        g_blink_start_ms = now_ms;
        g_double_blink   = false;
    } else if (spec.allow_blink && !g_blinking && static_cast<int32_t>(now_ms - g_next_blink_ms) >= 0) {
        g_blinking       = true;
        g_blink_start_ms = now_ms;
        g_double_blink   = (fastRand() % 100u) < 15u;
        const float min_i = (eye.emotion == EmotionId::SleepyDrowsy) ? 1600.0f : 2600.0f;
        const float max_i = (eye.emotion == EmotionId::SleepyDrowsy) ? 3200.0f : 6200.0f;
        g_next_blink_ms   = now_ms + static_cast<uint32_t>(randRange(min_i, max_i));
    }

    float blink_lid    = 0.0f;
    float blink_bounce = 1.0f;
    if (g_blinking) {
        const int32_t signed_el = static_cast<int32_t>(now_ms - g_blink_start_ms);
        if (signed_el < 0) {
            blink_lid = 0.0f;  // Waiting in 60 ms inter-blink pause
        } else {
            const uint32_t el = static_cast<uint32_t>(signed_el);
            if (el < 45u) {
                blink_lid = static_cast<float>(el) / 45.0f;
            } else if (el < 70u) {
                blink_lid = 1.0f;
            } else if (el < 160u) {
                const float u = static_cast<float>(el - 70u) / 90.0f;
                blink_lid     = 1.0f - u;
                blink_bounce  = 1.0f + 0.05f * sinf(u * 3.14159f);
            } else {
                g_blinking = false;
                if (g_double_blink) {
                    g_double_blink   = false;
                    g_blinking       = true;
                    g_blink_start_ms = now_ms + 60u;
                }
            }
        }
    }

    // 5. Breathing bob + Startle tremor + 3D perspective gaze scaling
    const float breath_y = 1.5f * sinf(now_ms * 0.0014f);
    const float tremor_x = spec.tremor ? (2.0f * sinf(now_ms * 0.115f)) : 0.0f;
    const float persp_l  = 1.0f + (-gx / 20.0f) * 0.06f;
    const float persp_r  = 1.0f + ( gx / 20.0f) * 0.06f;

    auto clampMin = [](float v, float lo) { return (v < lo) ? lo : v; };

    SolvedEye el{};
    el.cx        = (Display::kEyeBandW * 0.5f) - 56.0f + gx + tremor_x;
    el.cy        = (Display::kEyeBandH * 0.5f) + g_rig_l.y_off.val + gy + breath_y;
    el.hw        = clampMin(g_rig_l.w.val * 0.5f * persp_l, 1.0f);
    el.hh        = clampMin(g_rig_l.h.val * 0.5f * blink_bounce, 1.0f);
    el.r         = clampMin(g_rig_l.r.val, 0.0f);
    if (el.r > el.hw) el.r = el.hw;
    if (el.r > el.hh) el.r = el.hh;
    el.top_y     = (g_rig_l.top_y.val > blink_lid) ? g_rig_l.top_y.val : blink_lid;
    el.top_slope = g_rig_l.top_slope.val;
    el.top_curve = g_rig_l.top_curve.val;
    el.bot_y     = g_rig_l.bot_y.val;
    el.bot_curve = g_rig_l.bot_curve.val;
    el.glow      = clampMin(g_rig_l.glow.val, 0.0f);
    el.is_left   = true;

    SolvedEye er{};
    er.cx        = (Display::kEyeBandW * 0.5f) + 56.0f + gx + tremor_x;
    er.cy        = (Display::kEyeBandH * 0.5f) + g_rig_r.y_off.val + gy + breath_y;
    er.hw        = clampMin(g_rig_r.w.val * 0.5f * persp_r, 1.0f);
    er.hh        = clampMin(g_rig_r.h.val * 0.5f * blink_bounce, 1.0f);
    er.r         = clampMin(g_rig_r.r.val, 0.0f);
    if (er.r > er.hw) er.r = er.hw;
    if (er.r > er.hh) er.r = er.hh;
    er.top_y     = (g_rig_r.top_y.val > blink_lid) ? g_rig_r.top_y.val : blink_lid;
    er.top_slope = g_rig_r.top_slope.val;
    er.top_curve = g_rig_r.top_curve.val;
    er.bot_y     = g_rig_r.bot_y.val;
    er.bot_curve = g_rig_r.bot_curve.val;
    er.glow      = clampMin(g_rig_r.glow.val, 0.0f);
    er.is_left   = false;

    // 6. Ping-Pong DMA Stripe Rasterization (4 stripes of 240x35 = 13.44 ms @ 40 MHz -> 60 FPS!)
    constexpr int kNumStripes = Display::kEyeBandH / Display::kStripeH;
    Display::beginBatch();
    for (int s = 0; s < kNumStripes; ++s) {
        uint16_t* buf = Display::getStripeBuffer(s & 1);
        if (!buf) {
            Display::endBatch();
            return;
        }
        const int y0 = s * Display::kStripeH;

        for (int row = 0; row < Display::kStripeH; ++row) {
            const float py  = static_cast<float>(y0 + row) + 0.5f;
            uint16_t*   dst = buf + row * Display::kEyeBandW;

            memset(dst, 0, Display::kEyeBandW * sizeof(uint16_t));

            const uint16_t* pal = (eye.emotion == EmotionId::ShyAffectionate)
                                      ? g_pink_lut
                                      : ((eye.emotion == EmotionId::GrumpyAnnoyed) ? g_amber_lut : g_cyan_lut);

            auto evalIconic = [&](float px, float py, const SolvedEye& se) -> uint8_t {
                const float dx = px - se.cx;
                const float dy = py - se.cy;
                if (eye.emotion == EmotionId::ShyAffectionate) {
                    // Iconic pulsing Heart SDF (x^2 + y^2 - 1)^3 - x^2*y^3 <= 0
                    const float sc = 1.0f / (30.0f * (1.0f + 0.08f * sinf(now_ms * 0.010f)));
                    const float nx = dx * sc;
                    const float ny = -dy * sc - 0.12f;
                    const float a  = nx * nx + ny * ny - 1.0f;
                    const float f  = a * a * a - nx * nx * ny * ny * ny;
                    if (f > 0.12f) return 0;
                    const float cov = (f <= 0.0f) ? 1.0f : (1.0f - f / 0.12f);
                    return static_cast<uint8_t>(22.0f * cov + (ny > 0.25f ? 7.0f * cov : 0.0f));
                }
                if (eye.emotion == EmotionId::ExcitedPlayful) {
                    // Iconic 4-Point Starburst SDF |x|^0.62 + |y|^0.62 <= R^0.62
                    const float r  = 38.0f * (1.0f + 0.07f * sinf(now_ms * 0.014f));
                    const float ax = fabsf(dx) / r;
                    const float ay = fabsf(dy) / r;
                    const float d  = powf(ax, 0.62f) + powf(ay, 0.62f);
                    if (d > 1.08f) return 0;
                    const float cov = (d <= 0.94f) ? 1.0f : (1.08f - d) / 0.14f;
                    return static_cast<uint8_t>(22.0f * cov + (d < 0.55f ? 9.0f : 0.0f));
                }
                if (eye.emotion == EmotionId::DizzyConfused) {
                    // Iconic Rotating Hypnotic Spiral SDF (@ @)
                    const float rad = sqrtf(dx * dx + dy * dy);
                    if (rad > 34.0f || rad < 2.0f) return 0;
                    const float ang = atan2f(dy, dx);
                    const float dir = se.is_left ? 1.0f : -1.0f;
                    const float w   = sinf(rad * 0.52f - dir * (ang + now_ms * 0.008f));
                    if (w < 0.15f) return 0;
                    const float cov = (w > 0.55f) ? 1.0f : (w - 0.15f) / 0.40f;
                    return static_cast<uint8_t>(24.0f * cov);
                }
                uint8_t idx = evalEyeIntensity(px, py, se);
                if (idx > 0 && eye.emotion == EmotionId::StartledScared) {
                    // Trembling dark pinpoint pupil inside startled eye!
                    const float pdist2 = dx * dx + (dy - 2.0f) * (dy - 2.0f);
                    if (pdist2 < 49.0f) return 0;
                } else if (idx > 0 && (eye.emotion == EmotionId::Neutral || eye.emotion == EmotionId::CuriousInspecting ||
                                       eye.emotion == EmotionId::AlertListening || eye.emotion == EmotionId::Exploring)) {
                    // Crisp glossy upper-left specular glint
                    const float gx2 = (dx + se.hw * 0.34f) * (dx + se.hw * 0.34f) / 42.0f +
                                      (dy + se.hh * 0.42f) * (dy + se.hh * 0.42f) / 18.0f;
                    if (gx2 < 1.0f && idx < 31) idx = 31;
                }
                return idx;
            };

            const float pad_x = (eye.emotion == EmotionId::ExcitedPlayful || eye.emotion == EmotionId::ShyAffectionate ||
                                 eye.emotion == EmotionId::DizzyConfused)
                                    ? 42.0f
                                    : (el.hw + 4.0f);
            int xl0 = static_cast<int>(el.cx - pad_x);
            int xl1 = static_cast<int>(el.cx + pad_x + 1.0f);
            if (xl0 < 0) xl0 = 0;
            if (xl1 > Display::kEyeBandW) xl1 = Display::kEyeBandW;
            for (int x = xl0; x < xl1; ++x) {
                const uint8_t idx = evalIconic(static_cast<float>(x) + 0.5f, py, el);
                if (idx) dst[x] = pal[idx];
            }

            const float pad_xr = (eye.emotion == EmotionId::ExcitedPlayful || eye.emotion == EmotionId::ShyAffectionate ||
                                  eye.emotion == EmotionId::DizzyConfused)
                                     ? 42.0f
                                     : (er.hw + 4.0f);
            int xr0 = static_cast<int>(er.cx - pad_xr);
            int xr1 = static_cast<int>(er.cx + pad_xr + 1.0f);
            if (xr0 < 0) xr0 = 0;
            if (xr1 > Display::kEyeBandW) xr1 = Display::kEyeBandW;
            for (int x = xr0; x < xr1; ++x) {
                const uint8_t idx = evalIconic(static_cast<float>(x) + 0.5f, py, er);
                if (idx) dst[x] = pal[idx];
            }

            // Twinkling 4-point star sparkles for ExcitedPlayful
            if (spec.sparkle_fx) {
                const float pulse = 0.5f + 0.5f * sinf(now_ms * 0.012f);
                const int   arm   = static_cast<int>(3.0f + 3.0f * pulse);
                const int   s_pts[2][2] = {{26, 28}, {214, 24}};
                for (int k = 0; k < 2; ++k) {
                    const int dy_s = (y0 + row) - s_pts[k][1];
                    if (abs(dy_s) <= arm) {
                        const int sx = s_pts[k][0];
                        if (dy_s == 0) {
                            for (int dx_s = -arm; dx_s <= arm; ++dx_s) {
                                const int px = sx + dx_s;
                                if (px >= 0 && px < Display::kEyeBandW) dst[px] = g_cyan_lut[30];
                            }
                        } else if (sx >= 0 && sx < Display::kEyeBandW) {
                            dst[sx] = g_cyan_lut[28];
                        }
                    }
                }
            }
        }

        if (s > 0) {
            Display::waitDma();
        }
        Display::pushStripeDma(
            Display::kEyeBandX,
            Display::kEyeBandY + y0,
            Display::kEyeBandW,
            Display::kStripeH,
            buf);
    }
    Display::waitDma();
    Display::endBatch();

    // Floating soft 'z' glyph in upper-right safe band during SleepingSnoring (auto-clears on exit!)
    static bool zzz_drawn = false;
    if (spec.zzz_fx) {
        if ((now_ms / 180u) != ((now_ms - 16u) / 180u)) {
            auto&     tft   = Display::gfx();
            const int phase = static_cast<int>((now_ms / 180u) % 12u);
            tft.startWrite();
            tft.fillRect(212, 30, 28, 26, 0x0000);
            tft.setTextColor(tft.color565(0, 150, 180), 0x0000);
            tft.setTextSize((phase > 6) ? 2 : 1);
            tft.setCursor(218, 46 - phase);
            tft.print("z");
            tft.endWrite();
            zzz_drawn = true;
        }
    } else if (zzz_drawn) {
        auto& tft = Display::gfx();
        tft.startWrite();
        tft.fillRect(212, 30, 28, 26, 0x0000);
        tft.endWrite();
        zzz_drawn = false;
    }

    // 7. Low-rate Top HUD update (2 Hz max, checks all HUD fields including wifi_ok & ble_ok)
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

    g_last_frame_us = micros() - t0;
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

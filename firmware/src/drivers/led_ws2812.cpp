#include "drivers/led_ws2812.h"
#include "config/pins.h"
#include "core/seqlock.h"

#include <Arduino.h>
#include <math.h>

namespace {

// Hard 38% brightness cap (96/255) -> <= 45 mA max for 2x WS2812B on 5V rail.
constexpr uint8_t kHardMaxBrightness = 96;
constexpr int     kLedCount          = 2;
constexpr int     kBitsPerLed        = 24;
constexpr int     kTotalSymbols      = kLedCount * kBitsPerLed;

struct LedCmd {
    LedPattern pattern;
    uint8_t    r;
    uint8_t    g;
    uint8_t    b;
    uint8_t    brightness;
};

SeqLock<LedCmd> g_cmd(LedCmd{LedPattern::Off, 0, 229, 255, 80});
bool            g_rmt_ready = false;

void writeLeds(uint8_t r0, uint8_t g0, uint8_t b0, uint8_t r1, uint8_t g1, uint8_t b1) {
    if (!g_rmt_ready) {
        return;
    }
    rmt_data_t symbols[kTotalSymbols];
    const uint8_t bytes[kLedCount * 3] = {g0, r0, b0, g1, r1, b1};  // WS2812B GRB order
    int idx                            = 0;
    for (int i = 0; i < kLedCount * 3; ++i) {
        const uint8_t byte_val = bytes[i];
        for (int bit = 7; bit >= 0; --bit) {
            if (byte_val & (1u << bit)) {
                symbols[idx].level0    = 1;
                symbols[idx].duration0 = 8;
                symbols[idx].level1    = 0;
                symbols[idx].duration1 = 4;
            } else {
                symbols[idx].level0    = 1;
                symbols[idx].duration0 = 4;
                symbols[idx].level1    = 0;
                symbols[idx].duration1 = 8;
            }
            ++idx;
        }
    }
    rmtWrite(Pins::LED_DATA, symbols, kTotalSymbols, 10);  // 10 ms finite timeout (TWDT-safe)
}

uint8_t scaleChan(uint8_t c, float factor) {
    const float v = static_cast<float>(c) * factor;
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return static_cast<uint8_t>(v + 0.5f);
}

}  // namespace

namespace LedBar {

void init() {
    g_rmt_ready = rmtInit(Pins::LED_DATA, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 10000000);
    if (g_rmt_ready) {
        writeLeds(0, 0, 0, 0, 0, 0);
    }
}

void setPattern(LedPattern pattern, uint8_t r, uint8_t g, uint8_t b, uint8_t brightness) {
    LedCmd cmd{};
    cmd.pattern    = pattern;
    cmd.r          = r;
    cmd.g          = g;
    cmd.b          = b;
    cmd.brightness = (brightness > kHardMaxBrightness) ? kHardMaxBrightness : brightness;
    g_cmd.write(cmd);
}

void update(uint32_t now_ms) {
    if (!g_rmt_ready) {
        return;
    }
    const LedCmd cmd  = g_cmd.read();
    const float  base = static_cast<float>(cmd.brightness) / 255.0f;
    float        f0   = 0.0f;
    float        f1   = 0.0f;

    switch (cmd.pattern) {
        case LedPattern::Off:
            f0 = f1 = 0.0f;
            break;
        case LedPattern::Solid:
            f0 = f1 = base;
            break;
        case LedPattern::Breath: {
            const float wave = 0.25f + 0.75f * (0.5f + 0.5f * sinf(now_ms * 0.0022f));
            f0 = f1 = base * wave;
            break;
        }
        case LedPattern::Chase: {
            const float s0 = 0.20f + 0.80f * (0.5f + 0.5f * sinf(now_ms * 0.008f));
            const float s1 = 0.20f + 0.80f * (0.5f + 0.5f * sinf(now_ms * 0.008f + 3.14159f));
            f0 = base * s0;
            f1 = base * s1;
            break;
        }
        case LedPattern::AlertFlash: {
            const bool phase = ((now_ms / 85u) & 1u) != 0;
            f0               = phase ? base : 0.0f;
            f1               = phase ? 0.0f : base;
            break;
        }
        case LedPattern::PairingPulse: {
            const float wave = 0.15f + 0.85f * (0.5f + 0.5f * sinf(now_ms * 0.0055f));
            f0 = f1 = base * wave;
            break;
        }
    }

    writeLeds(
        scaleChan(cmd.r, f0), scaleChan(cmd.g, f0), scaleChan(cmd.b, f0),
        scaleChan(cmd.r, f1), scaleChan(cmd.g, f1), scaleChan(cmd.b, f1));
}

}  // namespace LedBar

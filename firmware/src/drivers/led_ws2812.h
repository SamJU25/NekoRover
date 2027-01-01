#pragma once
#include <stdint.h>

enum class LedPattern : uint8_t {
    Off = 0,
    Solid,
    Breath,
    Chase,
    AlertFlash,
    PairingPulse
};

namespace LedBar {

void init();
void setPattern(LedPattern pattern, uint8_t r, uint8_t g, uint8_t b, uint8_t brightness = 96);
void update(uint32_t now_ms);

}  // namespace LedBar

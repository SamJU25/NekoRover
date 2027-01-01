#pragma once
#include <LovyanGFX.hpp>
#include <stdint.h>

namespace Display {

constexpr int kScreenW     = 280;
constexpr int kScreenH     = 240;
constexpr int kEyeBandX    = 20;
constexpr int kEyeBandY    = 50;
constexpr int kEyeBandW    = 240;
constexpr int kEyeBandH    = 140;
constexpr int kStripeH     = 35;  // 4 stripes of 240x35 = 140px eye band (16.8 KB per ping-pong buffer)

// Must be called FIRST in setup() before Wi-Fi/BLE so DMA stripes sit in contiguous internal SRAM.
bool init(uint8_t rotation = 1);
void setRotation(uint8_t rotation);

// Ping-pong DMA stripe buffers (240 * 35 pixels each, RGB565 big-endian swapped for ST7789).
uint16_t* getStripeBuffer(int index);
void      beginBatch();
void      pushStripeDma(int x, int y, int w, int h, const uint16_t* rgb565_swapped);
void      waitDma();
void      endBatch();

// Direct access for low-rate HUD / Overlay drawing (safe_x: 44..236).
lgfx::LGFX_Device& gfx();

}  // namespace Display

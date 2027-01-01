#pragma once
#include <stdint.h>

// =============================================================================
// NekoRover 4WD — Verified 17/17 Conflict-Free GPIO Pinout (ESP32-S3-CAM N16R8)
// =============================================================================
// FORBIDDEN PINS (compile-time guarded below):
//   - GPIO 4..13, 15..18 : Hardwired OV2640 Camera (CAMERA_MODEL_ESP32S3_EYE)
//   - GPIO 22..25        : Non-existent on ESP32-S3 silicon
//   - GPIO 26..37        : Internal QIO Flash (26-32) & Octal PSRAM (33-37)
//   - GPIO 43..44        : Dedicated UART USB-C (Flashing & Serial Monitor)

namespace Pins {

// --- 1.69" ST7789V2 IPS Display (SPI2_HOST, CS->GND, BLK->3.3V, RES->EN) ---
constexpr int TFT_MOSI = 38;  // Reclaimed SD_CMD (keep SD slot empty)
constexpr int TFT_SCLK = 39;  // Reclaimed SD_CLK (keep SD slot empty)
constexpr int TFT_DC   = 0;   // Boot-safe high-Z CMOS input
constexpr int TFT_CS   = -1;  // Hardwired to GND -> MUST use SPI_MODE3 @ 40 MHz
constexpr int TFT_RST  = -1;  // Tied to ESP32 EN/RST

// --- 2S Battery Voltage Divider (3x 15kOhm -> 3:1 ratio, ADC1_CH0) ---
constexpr int VBAT_ADC = 1;

// --- Dual TCRT5000 Cliff IR Asymmetric Ladder (3x 15kOhm, ADC1_CH1) ---
constexpr int CLIFF_ADC = 2;

// --- Full-Duplex Shared I2S_NUM_0 (MAX98357A TX + INMP441 RX, 16kHz/32-bit) ---
constexpr int I2S_BCLK = 47;  // Shared MAX98357A BCLK + INMP441 SCK
constexpr int I2S_LRC  = 21;  // Shared MAX98357A LRC  + INMP441 WS
constexpr int I2S_DOUT = 40;  // MAX98357A DIN (reclaimed SD_D0)
constexpr int I2S_DIN  = 3;   // INMP441 SD (tie L/R -> GND)

// --- TTP223 Roof Capacitive Touch (Active HIGH) ---
constexpr int TOUCH_IN = 14;

// --- VL53L0X Front Laser ToF (Dedicated Wire1 / I2C_NUM_1) ---
// Reclaimed OTG USB D-/D+: flash ONLY via UART USB-C (43/44), reset USB-JTAG PHY at boot!
constexpr int TOF_SDA = 19;
constexpr int TOF_SCL = 20;

// --- DRV8833 4WD Motor Driver (20 kHz LEDC PWM, EEP->3.3V, VM->2S VBAT) ---
constexpr int MOT_L_IN1 = 45;  // Boot-safe: DRV8833 200k internal pull-down holds LOW
constexpr int MOT_L_IN2 = 46;  // Boot-safe: DRV8833 200k internal pull-down holds LOW
constexpr int MOT_R_IN1 = 41;
constexpr int MOT_R_IN2 = 42;

// --- 2x WS2812B Top Diffuser Bar (RMT_TX via 220 Ohm series resistor) ---
constexpr int LED_DATA = 48;   // Shares signal with onboard WS2812B (LED 0)

// --- Onboard OV2640 Camera (Fixed ESP32-S3-EYE Mapping) ---
constexpr int CAM_PWDN  = -1;
constexpr int CAM_RESET = -1;
constexpr int CAM_XCLK  = 15;
constexpr int CAM_SIOD  = 4;
constexpr int CAM_SIOC  = 5;
constexpr int CAM_Y9    = 16;
constexpr int CAM_Y8    = 17;
constexpr int CAM_Y7    = 18;
constexpr int CAM_Y6    = 12;
constexpr int CAM_Y5    = 10;
constexpr int CAM_Y4    = 8;
constexpr int CAM_Y3    = 9;
constexpr int CAM_Y2    = 11;
constexpr int CAM_VSYNC = 6;
constexpr int CAM_HREF  = 7;
constexpr int CAM_PCLK  = 13;

// --- Compile-Time Safety Guards ---
constexpr bool is_safe_peripheral_gpio(int p) {
    return (p >= 0 && p <= 48) &&
           !(p >= 4 && p <= 13) &&
           !(p >= 15 && p <= 18) &&
           !(p >= 22 && p <= 37) &&
           !(p == 43 || p == 44);
}

static_assert(is_safe_peripheral_gpio(TFT_MOSI),  "TFT_MOSI hits forbidden pin");
static_assert(is_safe_peripheral_gpio(TFT_SCLK),  "TFT_SCLK hits forbidden pin");
static_assert(is_safe_peripheral_gpio(TFT_DC),    "TFT_DC hits forbidden pin");
static_assert(is_safe_peripheral_gpio(VBAT_ADC),  "VBAT_ADC hits forbidden pin");
static_assert(is_safe_peripheral_gpio(CLIFF_ADC), "CLIFF_ADC hits forbidden pin");
static_assert(is_safe_peripheral_gpio(I2S_BCLK),  "I2S_BCLK hits forbidden pin");
static_assert(is_safe_peripheral_gpio(I2S_LRC),   "I2S_LRC hits forbidden pin");
static_assert(is_safe_peripheral_gpio(I2S_DOUT),  "I2S_DOUT hits forbidden pin");
static_assert(is_safe_peripheral_gpio(I2S_DIN),   "I2S_DIN hits forbidden pin");
static_assert(is_safe_peripheral_gpio(TOUCH_IN),  "TOUCH_IN hits forbidden pin");
static_assert(is_safe_peripheral_gpio(TOF_SDA),   "TOF_SDA hits forbidden pin");
static_assert(is_safe_peripheral_gpio(TOF_SCL),   "TOF_SCL hits forbidden pin");
static_assert(is_safe_peripheral_gpio(MOT_L_IN1), "MOT_L_IN1 hits forbidden pin");
static_assert(is_safe_peripheral_gpio(MOT_L_IN2), "MOT_L_IN2 hits forbidden pin");
static_assert(is_safe_peripheral_gpio(MOT_R_IN1), "MOT_R_IN1 hits forbidden pin");
static_assert(is_safe_peripheral_gpio(MOT_R_IN2), "MOT_R_IN2 hits forbidden pin");
static_assert(is_safe_peripheral_gpio(LED_DATA),  "LED_DATA hits forbidden pin");

}  // namespace Pins

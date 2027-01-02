#pragma once
#include "config/neko_config.h"
#include "core/shared_state.h"
#include <stdint.h>

namespace SafetySensors {

// A 2S pack that can power the robot never reads below ~5 V; < 0.30 V means no battery is attached (USB bench).
constexpr float kNoBatteryPresentVolts = 0.30f;

// Initializes ADC1 (GPIO 1 battery + GPIO 2 cliff ladder), 9-clock I2C clear + Wire1 VL53L0X, and TTP223.
bool init(const NekoConfig& cfg);

// Non-blocking 100 Hz poll: updates SensorSnapshot & emits discrete TouchEvents.
// Never blocks on I2C (polls VL53L0X ready register).
void poll(uint32_t now_ms, bool motors_moving, bool ota_confirm_pending, const NekoConfig& cfg, SensorSnapshot& out);

// Returns resting (no-load) idle VBAT voltage for motor-stall voltage-sag detection.
float getIdleVbatV();

// Allows throttling VL53L0X timing budget (20 ms active -> 200 ms sleep) for power savings.
void setTofSleepMode(bool sleep_mode);

}  // namespace SafetySensors

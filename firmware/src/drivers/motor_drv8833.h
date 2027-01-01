#pragma once
#include "config/neko_config.h"
#include <stdint.h>

namespace MotorDrive {

// Initializes 20 kHz 10-bit LEDC PWM on all 4 DRV8833 inputs (ultrasonic = zero mic whine).
bool init();

// Applies normalized differential velocity (-1.0..+1.0) with S-curve ramp, 40 ms reversal
// dead-time, breakaway kick, L/R trim/invert, and dynamic PWM ceiling (<= 70% on 2S VBAT).
void update(float target_linear, float target_angular, float dt_sec, const NekoConfig& cfg, float cap_scale = 1.0f);

// Immediate active electromagnetic short-brake (IN1=HIGH, IN2=HIGH) bypassing S-curve.
void activeBrake();

// Low-power coast (all outputs LOW).
void coast();

// Latches all 4 DRV8833 pins LOW across ESP32 Deep Sleep using gpio_hold_en().
void latchOffForDeepSleep();

// Returns current applied normalized motor magnitude (0.0..1.0) for stall & sag checks.
float getCurrentEffort();
bool  isMoving();

}  // namespace MotorDrive

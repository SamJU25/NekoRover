#include "drivers/motor_drv8833.h"
#include "config/pins.h"

#include <Arduino.h>
#include <atomic>
#include <driver/gpio.h>
#include <math.h>

namespace {

constexpr uint32_t kPwmFreqHz   = 20000;  // 20 kHz ultrasonic (inaudible to INMP441 mic)
constexpr uint8_t  kPwmResBits  = 10;     // 0..1023
constexpr uint16_t kPwmMaxRaw   = 1023;
constexpr uint32_t kRevDeadMs   = 45;     // 45 ms coast dead-time on Forward <-> Reverse flip
constexpr uint32_t kBreakKickMs = 80;     // 80 ms +8% breakaway kick from standstill

struct ChannelState {
    float    cur_vel          = 0.0f;  // -1.0..+1.0 smoothed velocity
    int8_t   last_dir         = 0;     // -1, 0, +1 (current tick)
    int8_t   last_nonzero_dir = 0;     // Persists across zero-crossing for 45 ms reversal dead-time
    uint32_t last_active_ms   = 0;
    uint32_t dead_until_ms    = 0;
    uint32_t kick_until_ms    = 0;
};

ChannelState      g_left;
ChannelState      g_right;
bool              g_ready = false;
std::atomic<bool> g_moving{false};

inline float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

void writeBridge(int pin_a, int pin_b, float vel, bool invert, int8_t trim_pct,
                 uint16_t max_duty, uint16_t min_breakaway, ChannelState& st, uint32_t now_ms) {
    if (invert) {
        vel = -vel;
    }
    // Apply straight-line trim (-20..+20%)
    vel *= (1.0f + static_cast<float>(trim_pct) * 0.01f);
    vel = clampf(vel, -1.0f, 1.0f);

    const int8_t want_dir = (vel > 0.015f) ? 1 : ((vel < -0.015f) ? -1 : 0);

    // Enforce 45 ms coast dead-time ONCE per reversal (never re-arm or pre-wind cur_vel!)
    if (want_dir != 0 && st.last_nonzero_dir != 0 && want_dir != st.last_nonzero_dir &&
        static_cast<int32_t>(now_ms - st.dead_until_ms) >= 0 &&
        (now_ms - st.last_active_ms) < kRevDeadMs) {
        st.dead_until_ms    = now_ms + kRevDeadMs;
        st.last_nonzero_dir = 0;
        st.cur_vel          = 0.0f;
    }
    if (static_cast<int32_t>(now_ms - st.dead_until_ms) < 0) {
        st.cur_vel = 0.0f;  // Prevent stepRamp() from pre-winding velocity during coast dead-time!
        ledcWrite(pin_a, 0);
        ledcWrite(pin_b, 0);
        st.last_dir = 0;
        return;
    }

    // Trigger 80 ms breakaway kick only for meaningful throttle from standstill
    if (want_dir != 0 && st.last_dir == 0 && fabsf(vel) > 0.15f) {
        st.kick_until_ms = now_ms + kBreakKickMs;
    }
    st.last_dir = want_dir;
    if (want_dir != 0) {
        st.last_nonzero_dir = want_dir;
        st.last_active_ms   = now_ms;
    }

    if (want_dir == 0) {
        ledcWrite(pin_a, 0);
        ledcWrite(pin_b, 0);
        return;
    }

    // Smooth low-speed ramp into min_breakaway over |vel| in [0.015, 0.12] + hard 70% ceiling
    const float mag  = fabsf(vel);
    const float kick = (static_cast<int32_t>(now_ms - st.kick_until_ms) < 0) ? 0.08f : 0.0f;
    uint32_t    duty = 0;
    if (mag < 0.12f) {
        const float frac = clampf((mag - 0.015f) / (0.12f - 0.015f), 0.0f, 1.0f);
        duty             = static_cast<uint32_t>(static_cast<float>(min_breakaway) * frac);
    } else {
        const float span = static_cast<float>(max_duty > min_breakaway ? (max_duty - min_breakaway) : 0);
        duty             = static_cast<uint32_t>(min_breakaway + (((mag - 0.12f) / 0.88f) + kick) * span);
    }
    if (duty > max_duty) duty = max_duty;
    if (duty > NEKO_HARD_MAX_PWM) duty = NEKO_HARD_MAX_PWM;

    if (want_dir > 0) {
        ledcWrite(pin_a, duty);
        ledcWrite(pin_b, 0);
    } else {
        ledcWrite(pin_a, 0);
        ledcWrite(pin_b, duty);
    }
}

void stepRamp(ChannelState& st, float target, float dt_sec, uint16_t accel_ms) {
    const float rate = 1000.0f / static_cast<float>(accel_ms < 40 ? 40 : accel_ms);
    const float diff = target - st.cur_vel;
    // Cubic-feel smooth step: faster mid-range, gentle feather near target
    const float step_max = rate * dt_sec * (0.45f + 0.95f * fabsf(diff));
    if (fabsf(diff) <= step_max) {
        st.cur_vel = target;
    } else {
        st.cur_vel += (diff > 0.0f ? step_max : -step_max);
    }
}

}  // namespace

namespace MotorDrive {

bool init() {
    gpio_deep_sleep_hold_dis();
    const int pins[4] = {Pins::MOT_L_IN1, Pins::MOT_L_IN2, Pins::MOT_R_IN1, Pins::MOT_R_IN2};
    for (int p : pins) {
        gpio_hold_dis(static_cast<gpio_num_t>(p));
        if (!ledcAttach(p, kPwmFreqHz, kPwmResBits)) {
            return false;
        }
        ledcWrite(p, 0);
    }
    g_left  = ChannelState{};
    g_right = ChannelState{};
    g_ready = true;
    return true;
}

void update(float target_linear, float target_angular, float dt_sec, const NekoConfig& cfg, float cap_scale) {
    if (!g_ready) {
        return;
    }
    if (dt_sec < 0.001f) dt_sec = 0.01f;
    if (dt_sec > 0.050f) dt_sec = 0.05f;
    cap_scale = clampf(cap_scale, 0.25f, 1.0f);

    // Differential arcade mixing (normalized so turning doesn't saturate straight speed)
    float tgt_l = target_linear + target_angular;
    float tgt_r = target_linear - target_angular;
    const float peak = fmaxf(fabsf(tgt_l), fabsf(tgt_r));
    if (peak > 1.0f) {
        tgt_l /= peak;
        tgt_r /= peak;
    }

    stepRamp(g_left, tgt_l, dt_sec, cfg.accel_ms);
    stepRamp(g_right, tgt_r, dt_sec, cfg.accel_ms);

    uint16_t max_duty = static_cast<uint16_t>(static_cast<float>(cfg.max_pwm_duty) * cap_scale);
    if (max_duty > NEKO_HARD_MAX_PWM) max_duty = NEKO_HARD_MAX_PWM;

    const uint32_t now_ms           = millis();
    const uint16_t min_break_scaled = static_cast<uint16_t>(
        static_cast<float>(cfg.min_breakaway_pwm) * clampf(cap_scale, 0.55f, 1.0f));
    writeBridge(Pins::MOT_L_IN1, Pins::MOT_L_IN2, g_left.cur_vel, cfg.motor_invert_l != 0,
                cfg.motor_trim_l, max_duty, min_break_scaled, g_left, now_ms);
    writeBridge(Pins::MOT_R_IN1, Pins::MOT_R_IN2, g_right.cur_vel, cfg.motor_invert_r != 0,
                cfg.motor_trim_r, max_duty, min_break_scaled, g_right, now_ms);
    g_moving.store(fmaxf(fabsf(g_left.cur_vel), fabsf(g_right.cur_vel)) > 0.02f, std::memory_order_relaxed);
}

void activeBrake() {
    if (!g_ready) return;
    // DRV8833 slow-decay short-brake: IN1=HIGH, IN2=HIGH
    ledcWrite(Pins::MOT_L_IN1, kPwmMaxRaw);
    ledcWrite(Pins::MOT_L_IN2, kPwmMaxRaw);
    ledcWrite(Pins::MOT_R_IN1, kPwmMaxRaw);
    ledcWrite(Pins::MOT_R_IN2, kPwmMaxRaw);
    g_left.cur_vel          = 0.0f;
    g_right.cur_vel         = 0.0f;
    g_left.last_dir         = 0;
    g_right.last_dir        = 0;
    g_left.last_nonzero_dir = 0;
    g_right.last_nonzero_dir = 0;
    g_moving.store(false, std::memory_order_relaxed);
}

void coast() {
    if (!g_ready) return;
    ledcWrite(Pins::MOT_L_IN1, 0);
    ledcWrite(Pins::MOT_L_IN2, 0);
    ledcWrite(Pins::MOT_R_IN1, 0);
    ledcWrite(Pins::MOT_R_IN2, 0);
    g_left.cur_vel          = 0.0f;
    g_right.cur_vel         = 0.0f;
    g_left.last_dir         = 0;
    g_right.last_dir        = 0;
    g_left.last_nonzero_dir = 0;
    g_right.last_nonzero_dir = 0;
    g_moving.store(false, std::memory_order_relaxed);
}

void latchOffForDeepSleep() {
    coast();
    const int pins[4] = {Pins::MOT_L_IN1, Pins::MOT_L_IN2, Pins::MOT_R_IN1, Pins::MOT_R_IN2};
    for (int p : pins) {
        ledcDetach(p);
        pinMode(p, OUTPUT);
        digitalWrite(p, LOW);
        gpio_hold_en(static_cast<gpio_num_t>(p));
    }
    gpio_deep_sleep_hold_en();
}

float getCurrentEffort() {
    return fmaxf(fabsf(g_left.cur_vel), fabsf(g_right.cur_vel));
}

bool isMoving() {
    return g_moving.load(std::memory_order_relaxed);
}

}  // namespace MotorDrive

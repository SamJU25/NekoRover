#pragma once
#include <math.h>
#include <stdint.h>

// Pure, hardware-free MPU6050 reflex detector (free-fall, impact, shake).
// Lives in a header so the exact same logic runs on the ESP32-S3 SafetyMotor task AND in the native HIL suite.
struct ImuReflexEvents {
    bool  freefall = false;
    bool  impact   = false;
    bool  shake    = false;
    float value_g  = 0.0f;
};

class ImuReflex {
public:
    // Thresholds (g). Chip runs at +/-8g with the 44 Hz DLPF, so real desk bumps arrive
    // low-pass filtered (~1.8-3g) -> impact threshold is 2.6g, not a raw-spike 4g+ value.
    static constexpr float    kFreeFallG     = 0.35f;
    static constexpr uint32_t kFreeFallMs    = 120u;   // ~7 cm of real fall
    static constexpr uint32_t kFreeFallCoolMs = 2000u;
    static constexpr float    kImpactG       = 2.6f;
    static constexpr uint32_t kImpactCoolMs  = 1500u;
    static constexpr float    kShakeJerkG    = 0.85f;  // |a| - 1g
    static constexpr uint32_t kShakePeakGapMs = 90u;
    static constexpr uint32_t kShakeWindowMs = 1000u;
    static constexpr uint8_t  kShakePeaks    = 4u;
    static constexpr uint32_t kShakeCoolMs   = 2500u;

    ImuReflexEvents update(uint32_t now_ms, bool imu_ok, float accel_g) {
        ImuReflexEvents ev{};
        if (!imu_ok) {
            ff_active_ = false;
            peaks_     = 0u;
            return ev;
        }
        ev.value_g = accel_g;

        // 1. Free-fall: sustained near-zero g
        if (accel_g < kFreeFallG) {
            if (!ff_active_) {
                ff_active_ = true;
                ff_since_  = now_ms;
            }
            if ((now_ms - ff_since_) >= kFreeFallMs && elapsed(has_fall_, now_ms, last_fall_, kFreeFallCoolMs)) {
                has_fall_   = true;
                last_fall_  = now_ms;
                ff_active_  = false;
                ev.freefall = true;
            }
        } else {
            ff_active_ = false;
        }

        // 2. Shake peaks (exclude free-fall samples so a desk drop never fakes mid-air shaking!)
        const float jerk     = fabsf(accel_g - 1.0f);
        bool        new_peak = false;
        if (!ff_active_ && accel_g >= kFreeFallG && jerk > kShakeJerkG &&
            elapsed(has_peak_, now_ms, last_peak_, kShakePeakGapMs)) {
            has_peak_  = true;
            last_peak_ = now_ms;
            new_peak   = true;
            if (peaks_ == 0u || (now_ms - win_start_) > kShakeWindowMs) {
                win_start_ = now_ms;
                peaks_     = 1u;
            } else {
                ++peaks_;
            }
            if (peaks_ >= kShakePeaks && elapsed(has_shake_, now_ms, last_shake_, kShakeCoolMs)) {
                has_shake_  = true;
                last_shake_ = now_ms;
                peaks_      = 0u;
                ev.shake    = true;
            }
        }

        // 3. Impact: hard bump or landing spike (suppressed only during active shake / shake cooldown)
        const bool in_shake_cool = has_shake_ && ((now_ms - last_shake_) < kShakeCoolMs);
        if (accel_g > kImpactG && new_peak && !ev.shake && !in_shake_cool && peaks_ <= 1u &&
            elapsed(has_impact_, now_ms, last_impact_, kImpactCoolMs)) {
            has_impact_  = true;
            last_impact_ = now_ms;
            ev.impact    = true;
        }
        // Also allow hard landing impact right after a free-fall regardless of prior peak count
        if (accel_g > kImpactG && !ev.shake && !ev.impact && has_fall_ && ((now_ms - last_fall_) < 1500u) &&
            elapsed(has_impact_, now_ms, last_impact_, kImpactCoolMs)) {
            has_impact_  = true;
            last_impact_ = now_ms;
            ev.impact    = true;
        }
        return ev;
    }

private:
    static bool elapsed(bool has, uint32_t now, uint32_t stamp, uint32_t gap) { return !has || (now - stamp) >= gap; }

    bool     ff_active_  = false;
    bool     has_fall_   = false;
    bool     has_impact_ = false;
    bool     has_peak_   = false;
    bool     has_shake_  = false;
    uint32_t ff_since_   = 0u;
    uint32_t last_fall_  = 0u;
    uint32_t last_impact_ = 0u;
    uint32_t last_peak_  = 0u;
    uint32_t last_shake_ = 0u;
    uint32_t win_start_  = 0u;
    uint8_t  peaks_      = 0u;
};

#include "safety/safety_task.h"
#include "config/nvs_store.h"
#include "safety/imu_reflex.h"
#include "config/pins.h"
#include "core/event_queues.h"
#include "core/shared_state.h"
#include "drivers/motor_drv8833.h"
#include "drivers/sensors_safety.h"

#include <Arduino.h>
#include <atomic>
#include <esp_sleep.h>
#include <esp_task_wdt.h>

namespace {

enum class ReflexPhase : uint8_t {
    Idle = 0,
    Brake,
    Reverse,
    TurnAway,
    ClearWait,
    LedgeTrapLockout
};

// Low-battery deep-sleep halt retries on charger plug-in via timer wake (no VBUS sense pin exists)
// and can also be woken immediately by tapping the TTP223 roof sensor (GPIO14, RTC ext1 ANY_HIGH).
constexpr uint64_t kLowBattRetryWakeUs = 15ull * 60ull * 1000000ull;  // 15 minutes

std::atomic<bool> g_ota_confirm_pending{false};
std::atomic<bool> g_ota_active{false};
std::atomic<bool> g_reflex_active{false};
std::atomic<bool> g_low_batt_halt_overlay{false};
bool              g_brownout_cap = false;

void triggerDeepSleepHalt() {
    // Unsubscribe from TWDT before terminal deep-sleep halt & never touch g_state.overlay SeqLock (avoids priority-inversion deadlock!)
    esp_task_wdt_delete(nullptr);
    g_low_batt_halt_overlay.store(true);

    // Give EyeRenderTask + BehaviorBrain + loopTask up to 600 ms to render low-batt overlay & finish NVS flush
    MotorDrive::coast();
    vTaskDelay(pdMS_TO_TICKS(120));
    for (int wait_i = 0; wait_i < 24 && NvsStore::isDirty(); ++wait_i) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    // Latch all 4 motor pins LOW across deep sleep and halt ESP32-S3
    MotorDrive::latchOffForDeepSleep();

    // Arm wake sources BEFORE esp_deep_sleep_start(): roof touch (active HIGH) + periodic retry
    const uint64_t touch_mask = 1ULL << Pins::TOUCH_IN;
    const esp_err_t ext_ok = esp_sleep_enable_ext1_wakeup_io(touch_mask, ESP_EXT1_WAKEUP_ANY_HIGH);
    if (ext_ok != ESP_OK) {
        Serial.printf("[SAFETY] Touch wake arming failed: %d\n", static_cast<int>(ext_ok));
    }
    const esp_err_t timer_ok = esp_sleep_enable_timer_wakeup(kLowBattRetryWakeUs);
    if (timer_ok != ESP_OK) {
        Serial.printf("[SAFETY] Timer wake arming failed: %d\n", static_cast<int>(timer_ok));
    }

    Serial.println("[SAFETY] Low battery halt -> Deep Sleep (wake: roof tap or 15 min timer re-check).");
    Serial.flush();
    esp_deep_sleep_start();
}

void safetyMotorTask(void* /*param*/) {
    esp_task_wdt_add(nullptr);
    TickType_t       last_wake = xTaskGetTickCount();
    const TickType_t period    = pdMS_TO_TICKS(10);  // Strict 100 Hz (10 ms)

    ReflexPhase phase          = ReflexPhase::Idle;
    uint32_t    phase_until_ms = 0;
    int8_t      escape_dir     = 1;     // +1 right, -1 left
    bool        double_cliff        = false;
    bool        backed_up_in_reflex = false;  // Never reverse twice in a corner (no rear cliff sensors)
    uint32_t    clear_since_ms      = 0;

    // Anti-stuck ledge-trap tracker (3rd trigger within 6.0 s -> 5.0 s lockout)
    uint32_t trig_times[2] = {0, 0};
    uint8_t  trig_idx      = 0;
    auto recordTriggerIsTrap = [&](uint32_t ts) -> bool {
        const uint32_t oldest = trig_times[trig_idx];
        trig_times[trig_idx]  = ts;
        trig_idx              = (trig_idx + 1u) & 1u;
        if (oldest != 0u && (ts - oldest) <= 6000u) {
            trig_times[0] = 0u;
            trig_times[1] = 0u;
            return true;
        }
        return false;
    };

    // Motor stall voltage-sag tracker (>0.65V drop for >600ms while PWM > 35%)
    uint32_t stall_since_ms    = 0;
    uint32_t both_air_ms       = 0;
    uint32_t cliff_in_clear_ms = 0;
    bool     picked_up_air     = false;
    bool     picked_up_was_mov = false;

    // Optional MPU6050 IMU safety trackers (free-fall, upside-down flip, impact, shake, gyro yaw)
    ImuReflex imu_reflex;
    bool      was_flipped  = false;
    float     turn_yaw_deg = 0.0f;

    // 3-Tier low-battery sustained 5s timers
    uint32_t low20_since_ms = 0;
    uint32_t low10_since_ms = 0;
    uint32_t low5_since_ms  = 0;
    bool     warn20_sent    = false;
    bool     warn10_sent    = false;

    uint32_t prev_ms = millis();

    auto yieldPeriod = [&]() {
        esp_task_wdt_reset();
        const TickType_t now_tick = xTaskGetTickCount();
        if ((now_tick - last_wake) >= period) {
            // Overrun guard: never spin zero-delay catch-up ticks (keeps Core 1 responsive & 20 ms cliff filter intact)
            vTaskDelay(1);
            last_wake = xTaskGetTickCount();
        } else {
            vTaskDelayUntil(&last_wake, period);
        }
    };

    while (true) {
        const NekoConfig   cfg    = g_state.config.read();
        const MotionIntent intent = g_state.motion.read();
        const uint32_t     now_ms = millis();
        const float        dt_sec = static_cast<float>(now_ms - prev_ms) * 0.001f;
        prev_ms                   = now_ms;

        // 1. Poll all safety sensors non-blocking at 100 Hz
        SensorSnapshot snap{};
        SafetySensors::poll(now_ms, MotorDrive::isMoving(), g_ota_confirm_pending.load(), cfg, snap);
        g_state.sensors.write(snap);

        // 2. OTA / Charging Motor Interlock: keep sensors, IMU/impact/pickup detection, low-battery
        //    tiers and watchdog alive, but force coast and suppress all escape motion (never yank cable).
        const bool drive_inhibited = g_ota_active.load() || snap.charging;
        if (drive_inhibited) {
            phase             = ReflexPhase::Idle;
            cliff_in_clear_ms = 0u;
            g_reflex_active.store(false);
            MotorDrive::coast();
        }

        // 3. 3-Tier Low-Battery Protection (sustained 5s debounce; only a truly absent pack bypasses)
        float batt_cap_scale = g_brownout_cap ? 0.71f : 1.0f;  // 0.71 * 70% = 50% cap after brownout
        if (snap.vbat_v >= SafetySensors::kNoBatteryPresentVolts && !snap.charging) {
            if (snap.battery_pct <= 20) {
                if (low20_since_ms == 0) low20_since_ms = now_ms;
                if (!warn20_sent && (now_ms - low20_since_ms >= 5000u)) {
                    warn20_sent = true;
                    EventQueues::sendSafety({SafetyEventType::LowBattery20, snap.battery_pct});
                }
            } else {
                low20_since_ms = 0;
                warn20_sent    = false;
            }

            if (snap.battery_pct <= 10) {
                if (low10_since_ms == 0) low10_since_ms = now_ms;
                if (now_ms - low10_since_ms >= 5000u) {
                    batt_cap_scale = fminf(batt_cap_scale, 0.57f);  // 40% effective duty cap
                    if (!warn10_sent) {
                        warn10_sent = true;
                        EventQueues::sendSafety({SafetyEventType::LowBattery10, snap.battery_pct});
                    }
                }
            } else {
                low10_since_ms = 0;
                warn10_sent    = false;
            }

            // Never enter deep sleep mid-OTA; allow slightly lower threshold under active motor load sag
            const float halt_v = MotorDrive::isMoving() ? 6.20f : 6.50f;
            if (!g_ota_active.load() && (snap.battery_pct <= 5 || snap.vbat_v < halt_v)) {
                if (low5_since_ms == 0) low5_since_ms = now_ms;
                if (now_ms - low5_since_ms >= 5000u) {
                    EventQueues::sendSafety({SafetyEventType::LowBatteryHalt, snap.battery_pct});
                    triggerDeepSleepHalt();
                }
            } else {
                low5_since_ms = 0;
            }
        } else {
            low20_since_ms = low10_since_ms = low5_since_ms = 0;
            warn20_sent = false;
            warn10_sent = false;
        }

        // 4. Motor Stall Voltage-Sag Protection (protects 6F22 BMS if wheels tangle in a cable!)
        if (!drive_inhibited && MotorDrive::getCurrentEffort() > 0.35f &&
            snap.vbat_v >= SafetySensors::kNoBatteryPresentVolts) {
            const float sag = SafetySensors::getIdleVbatV() - snap.vbat_v;
            if (sag > 0.65f) {
                if (stall_since_ms == 0) stall_since_ms = now_ms;
                if (now_ms - stall_since_ms >= 600u && phase == ReflexPhase::Idle) {
                    stall_since_ms = 0;
                    MotorDrive::coast();
                    phase          = ReflexPhase::LedgeTrapLockout;
                    phase_until_ms = now_ms + 1200u;  // Brief coast recovery instead of blindly reversing
                    double_cliff   = false;
                    escape_dir     = 1;
                    g_reflex_active.store(true);
                    EventQueues::sendSafety({SafetyEventType::MotorStall, static_cast<int16_t>(sag * 1000.0f)});
                }
            } else {
                stall_since_ms = 0;
            }
        } else {
            stall_since_ms = 0;
        }

        // 5b. Optional GY-521 MPU6050 IMU Safety Reflexes (Free-Fall, Upside-Down Flip, Impact & Shake)
        const ImuReflexEvents iev = imu_reflex.update(now_ms, snap.imu_ok, snap.imu_accel_g);
        if (iev.freefall) {
            // Instant motor cut + 2.5 s lockout (wheels must never spin while airborne / after landing)
            if (!drive_inhibited) {
                MotorDrive::activeBrake();
                phase          = ReflexPhase::LedgeTrapLockout;
                phase_until_ms = now_ms + 2500u;
                g_reflex_active.store(true);
            }
            EventQueues::sendSafety({SafetyEventType::FreeFall, static_cast<int16_t>(iev.value_g * 100.0f)});
        }
        if (iev.impact) {
            if (!drive_inhibited && phase == ReflexPhase::Idle && MotorDrive::isMoving()) {
                MotorDrive::activeBrake();
                phase          = ReflexPhase::LedgeTrapLockout;
                phase_until_ms = now_ms + 350u;
                g_reflex_active.store(true);
            }
            EventQueues::sendSafety({SafetyEventType::ImpactBump, static_cast<int16_t>(iev.value_g * 100.0f)});
        }
        if (iev.shake) {
            EventQueues::sendSafety({SafetyEventType::ShakeDetected, static_cast<int16_t>(iev.value_g * 100.0f)});
        }
        if (snap.imu_ok && snap.imu_flipped) {
            // Upside-down / tipped-over: hard motor coast lock until set upright again
            if (!was_flipped) {
                was_flipped = true;
                EventQueues::sendSafety({SafetyEventType::Flipped, static_cast<int16_t>(snap.imu_tilt_deg)});
            }
            phase             = ReflexPhase::Idle;
            cliff_in_clear_ms = 0u;
            g_reflex_active.store(false);
            MotorDrive::coast();
            yieldPeriod();
            continue;
        }
        was_flipped = false;

        // 5. Picked-Up / In-Air Detection (zero reverse-spin in hand + no LedgeTrap pollution!)
        if (snap.cliff_left && snap.cliff_right) {
            if (both_air_ms == 0u) {
                both_air_ms       = now_ms;
                picked_up_was_mov = !g_reflex_active.load() &&
                                    (MotorDrive::isMoving() || (fabsf(intent.linear) >= 0.05f));
            }
            if (!picked_up_air && (now_ms - both_air_ms) >= 350u) {
                picked_up_air = true;
                trig_times[0] = 0u;  // Never poison LedgeTrapLockout from hand pickups
                trig_times[1] = 0u;
                EventQueues::sendSafety({SafetyEventType::PickedUp, 0});
            }
            if (!picked_up_air && !picked_up_was_mov) {
                // Stationary pickup: brake immediately, NEVER spin wheels in reverse in user's hand!
                if (drive_inhibited) MotorDrive::coast();
                else MotorDrive::activeBrake();
                yieldPeriod();
                continue;
            }
        } else {
            both_air_ms   = 0u;
            picked_up_air = false;
        }

        if (picked_up_air) {
            phase             = ReflexPhase::Idle;
            cliff_in_clear_ms = 0u;
            g_reflex_active.store(false);
            MotorDrive::coast();
            yieldPeriod();
            continue;
        }

        // 6. Tier-0 Cliff & Close-Range ToF Trigger Detection (overrides Auto & Manual!)
        const bool cliff_hit = snap.cliff_left || snap.cliff_right;
        const bool tof_hit   = (!snap.tof_fault && snap.tof_mm >= 0 && snap.tof_mm < cfg.tof_stop_mm &&
                                intent.linear > 0.05f);

        if (!drive_inhibited && phase == ReflexPhase::Idle && (cliff_hit || tof_hit)) {
            MotorDrive::activeBrake();
            g_reflex_active.store(true);

            if (recordTriggerIsTrap(now_ms)) {
                phase          = ReflexPhase::LedgeTrapLockout;
                phase_until_ms = now_ms + 5000u;
                EventQueues::sendSafety({SafetyEventType::LedgeTrap, snap.tof_mm});
            } else {
                phase               = ReflexPhase::Brake;
                phase_until_ms      = now_ms + 40u;  // 40 ms active electromagnetic brake
                backed_up_in_reflex = false;
                if (snap.cliff_left && snap.cliff_right) {
                    double_cliff = true;
                    escape_dir   = 1;
                    EventQueues::sendSafety({SafetyEventType::CliffBoth, 0});
                } else if (snap.cliff_left) {
                    double_cliff = false;
                    escape_dir   = 1;  // Left cliff -> pivot right
                    EventQueues::sendSafety({SafetyEventType::CliffLeft, 0});
                } else if (snap.cliff_right) {
                    double_cliff = false;
                    escape_dir   = -1;  // Right cliff -> pivot left
                    EventQueues::sendSafety({SafetyEventType::CliffRight, 0});
                } else {
                    double_cliff = false;
                    escape_dir   = (now_ms & 1u) ? 1 : -1;
                    EventQueues::sendSafety({SafetyEventType::ObstacleEmergency, snap.tof_mm});
                }
            }
        }

        // 6. Execute Tier-0 Reflex State Machine OR Normal MotionIntent (with 300 ms Deadman)
        if (drive_inhibited) {
            // Motors stay coasted while charging / OTA; sensors already polled above.
        } else if (phase != ReflexPhase::Idle) {
            switch (phase) {
                case ReflexPhase::Brake:
                    MotorDrive::activeBrake();
                    if (static_cast<int32_t>(now_ms - phase_until_ms) >= 0) {
                        // Backup distance stays strictly < 54 mm wheelbase (~2.5-3.2 cm) so rear wheels
                        // only retrace ground just proved solid by forward travel.
                        phase               = ReflexPhase::Reverse;
                        backed_up_in_reflex = true;
                        phase_until_ms      = now_ms + (double_cliff ? 170u : 135u);
                    }
                    break;

                case ReflexPhase::Reverse:
                    MotorDrive::update(-0.68f, 0.0f, dt_sec, cfg, batt_cap_scale);
                    if (static_cast<int32_t>(now_ms - phase_until_ms) >= 0) {
                        MotorDrive::coast();  // Symmetric zero-crossing before TurnAway!
                        phase        = ReflexPhase::TurnAway;
                        turn_yaw_deg = 0.0f;
                        const uint32_t base_turn = double_cliff ? (cfg.turn90_ms * 2u) : cfg.turn90_ms;
                        phase_until_ms = now_ms + (snap.imu_ok ? (base_turn + base_turn / 2u + 250u) : base_turn);
                    }
                    break;

                case ReflexPhase::TurnAway:
                    if (cliff_hit) {
                        MotorDrive::activeBrake();
                        // Never reverse a second time in a narrow corner (no rear cliff sensors);
                        // lock out safely instead of backing the rear wheels off the far edge.
                        if (backed_up_in_reflex || recordTriggerIsTrap(now_ms)) {
                            phase          = ReflexPhase::LedgeTrapLockout;
                            phase_until_ms = now_ms + (backed_up_in_reflex ? 3000u : 5000u);
                            EventQueues::sendSafety({SafetyEventType::LedgeTrap, snap.tof_mm});
                        } else {
                            phase          = ReflexPhase::Brake;
                            phase_until_ms = now_ms + 45u;
                            double_cliff   = true;
                        }
                    } else {
                        MotorDrive::update(0.0f, static_cast<float>(escape_dir) * 0.65f, dt_sec, cfg, batt_cap_scale);
                        if (snap.imu_ok) {
                            const float yaw_abs = fabsf(snap.imu_gyro_z_dps);
                            const float dt_c    = (dt_sec > 0.05f) ? 0.05f : ((dt_sec < 0.0f) ? 0.0f : dt_sec);
                            if (yaw_abs >= 2.0f) {
                                turn_yaw_deg += yaw_abs * dt_c;
                            }
                        }
                        const float target_deg = double_cliff ? 175.0f : 88.0f;
                        const bool  yaw_done   = snap.imu_ok && (turn_yaw_deg >= target_deg);
                        if (yaw_done || static_cast<int32_t>(now_ms - phase_until_ms) >= 0) {
                            MotorDrive::coast();
                            phase             = ReflexPhase::ClearWait;
                            clear_since_ms    = now_ms;
                            cliff_in_clear_ms = 0u;
                        }
                    }
                    break;

                case ReflexPhase::ClearWait:
                    if (cliff_hit) {
                        MotorDrive::activeBrake();
                        clear_since_ms = now_ms;  // Reset clear timer so 10 ms glitch never exits prematurely!
                        if (cliff_in_clear_ms == 0u) cliff_in_clear_ms = now_ms;
                        if (now_ms - cliff_in_clear_ms >= 400u) {
                            cliff_in_clear_ms = 0u;
                            phase             = ReflexPhase::LedgeTrapLockout;
                            phase_until_ms    = now_ms + 5000u;
                            EventQueues::sendSafety({SafetyEventType::LedgeTrap, snap.tof_mm});
                        }
                    } else {
                        cliff_in_clear_ms = 0u;
                        MotorDrive::coast();
                        if (now_ms - clear_since_ms >= 150u) {
                            phase               = ReflexPhase::Idle;
                            backed_up_in_reflex = false;
                            g_reflex_active.store(false);
                        }
                    }
                    break;

                case ReflexPhase::LedgeTrapLockout:
                    MotorDrive::coast();
                    if (static_cast<int32_t>(now_ms - phase_until_ms) >= 0 && !cliff_hit) {
                        phase               = ReflexPhase::Idle;
                        backed_up_in_reflex = false;
                        g_reflex_active.store(false);
                    }
                    break;

                default:
                    phase = ReflexPhase::Idle;
                    g_reflex_active.store(false);
                    break;
            }
        } else {
            // Normal operation: enforce 300 ms teleop/intent deadman (signed diff avoids rollover underflow!)
            const bool deadman_expired = (intent.seq_ms == 0u) || (static_cast<int32_t>(now_ms - intent.seq_ms) > 300);
            if (deadman_expired || snap.charging) {
                MotorDrive::update(0.0f, 0.0f, dt_sec, cfg, batt_cap_scale);
            } else if (intent.emergency_brake) {
                MotorDrive::activeBrake();
            } else {
                // Proportional ToF slowdown between tof_slow_mm and tof_stop_mm
                float lin = intent.linear;
                if (lin > 0.0f && !snap.tof_fault && snap.tof_mm >= 0 && snap.tof_mm < cfg.tof_slow_mm) {
                    const float span = static_cast<float>(cfg.tof_slow_mm - cfg.tof_stop_mm);
                    const float frac = (span > 1.0f) ? (static_cast<float>(snap.tof_mm - cfg.tof_stop_mm) / span) : 0.0f;
                    lin *= (frac < 0.0f ? 0.0f : (frac > 1.0f ? 1.0f : frac));
                }
                if (snap.tof_fault && lin > 0.45f) {
                    lin = 0.45f;  // Cap forward speed if ToF sensor faults
                }
                MotorDrive::update(lin, intent.angular, dt_sec, cfg, batt_cap_scale);
            }
        }

        yieldPeriod();
    }
}

}  // namespace

namespace SafetyTask {

bool start(bool brownout_boot) {
    g_brownout_cap = brownout_boot;
    if (!MotorDrive::init()) {
        Serial.println("[FATAL] DRV8833 LEDC init failed!");
        return false;
    }
    const NekoConfig cfg = g_state.config.read();
    SafetySensors::init(cfg);

    const BaseType_t ok = xTaskCreatePinnedToCore(
        safetyMotorTask, "SafetyMotor", 5120, nullptr, 6, nullptr, 1);
    return ok == pdPASS;
}

void setOtaConfirmPending(bool pending) {
    g_ota_confirm_pending.store(pending);
}

void setOtaActive(bool active) {
    g_ota_active.store(active);
}

bool isReflexActive() {
    return g_reflex_active.load();
}

bool isLowBattHaltActive() {
    return g_low_batt_halt_overlay.load();
}

}  // namespace SafetyTask

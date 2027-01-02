#include "drivers/sensors_safety.h"
#include "config/pins.h"
#include "core/event_queues.h"

#include <Arduino.h>
#include <VL53L0X.h>
#include <Wire.h>
#include <algorithm>
#include <atomic>
#include <math.h>

namespace {

// =============================================================================
// 1. 2S Li-ion (6F22) Non-Linear Resting Discharge LUT (8.40V -> 6.40V)
// =============================================================================
struct VbatLutPoint {
    float   volts;
    uint8_t pct;
};

constexpr VbatLutPoint kVbatLut[] = {
    {8.40f, 100}, {8.20f, 90}, {8.00f, 80}, {7.82f, 70},
    {7.66f,  60}, {7.52f, 50}, {7.40f, 40}, {7.28f, 30},
    {7.12f,  20}, {6.86f, 10}, {6.50f,  5}, {6.40f,  0}
};

uint8_t voltsToSocPct(float v) {
    if (v >= kVbatLut[0].volts) return 100;
    constexpr size_t n = sizeof(kVbatLut) / sizeof(kVbatLut[0]);
    if (v <= kVbatLut[n - 1].volts) return 0;
    for (size_t i = 0; i < n - 1; ++i) {
        if (v <= kVbatLut[i].volts && v >= kVbatLut[i + 1].volts) {
            const float frac = (v - kVbatLut[i + 1].volts) / (kVbatLut[i].volts - kVbatLut[i + 1].volts);
            return static_cast<uint8_t>(kVbatLut[i + 1].pct + frac * (kVbatLut[i].pct - kVbatLut[i + 1].pct) + 0.5f);
        }
    }
    return 0;
}

// =============================================================================
// 2. Hardware Drivers & Filter State
// =============================================================================
VL53L0X           g_tof;
bool              g_tof_ok          = false;
bool              g_tof_seen        = false;
uint8_t           g_tof_err_streak  = 0;
uint32_t          g_tof_reprobe_ms  = 0;
int16_t           g_last_tof_mm     = -1;
uint32_t          g_last_tof_ms     = 0;
bool              g_tof_sleep       = false;
std::atomic<bool> g_tof_sleep_req{false};

// Cliff 2-sample (20 ms) glitch filter
uint8_t  g_cliff_l_streak  = 0;
uint8_t  g_cliff_r_streak  = 0;

// Auto-detected GY-521 MPU6050 (RBD-0104) on shared Wire1 (GPIO 19/20, 0x68/0x69)
bool     g_imu_ok              = false;
bool     g_imu_seen            = false;   // Detected at least once -> allow periodic re-probe after bus loss
uint32_t g_imu_reprobe_ms      = 0;
uint8_t  g_imu_reprobe_stage   = 0;       // 0=idle, 1=woken (waiting 20 ms non-blocking before config write)
uint8_t  g_imu_addr            = 0x68;
uint8_t  g_imu_err_streak      = 0;
float    g_imu_gbias[3]        = {0.0f, 0.0f, 0.0f};  // 3-axis gyro bias (deg/s)
// Mounting-agnostic "up" reference (unit gravity vector in sensor frame). Captured ONLY while both
// cliff IR sensors see the desk + stationary ~1 g, so chip-up / chip-down / any yaw mounting works
// and a robot booted upside-down can never learn "upside-down" as upright.
float    g_imu_up[3]           = {0.0f, 0.0f, 1.0f};
bool     g_imu_ref_ok          = false;
uint32_t g_imu_ref_since_ms    = 0;
float    g_imu_ref_acc[3]      = {0.0f, 0.0f, 0.0f};
uint16_t g_imu_ref_n           = 0;
bool     g_imu_flipped         = false;
uint32_t g_imu_flip_since_ms   = 0;
uint32_t g_imu_up_since_ms     = 0;
// Last valid reading held across transient I2C glitches (1..9 NACKs) so flipped state never flickers
float    g_last_imu_amag       = 1.0f;
float    g_last_imu_yaw_dps    = 0.0f;
float    g_last_imu_tilt_deg   = 0.0f;

bool mpuWriteReg(uint8_t addr, uint8_t reg, uint8_t val) {
    Wire1.beginTransmission(addr);
    Wire1.write(reg);
    Wire1.write(val);
    return Wire1.endTransmission(true) == 0;
}

bool mpuReadRegs(uint8_t addr, uint8_t start_reg, uint8_t* buf, size_t len) {
    Wire1.beginTransmission(addr);
    Wire1.write(start_reg);
    if (Wire1.endTransmission(false) != 0) return false;
    const size_t got = Wire1.requestFrom(addr, static_cast<uint8_t>(len), static_cast<uint8_t>(true));
    if (got != len) return false;
    for (size_t i = 0; i < len; ++i) {
        buf[i] = static_cast<uint8_t>(Wire1.read());
    }
    return true;
}

bool initMpu6050(bool calibrate_bias = true) {
    const uint8_t addrs[2] = {0x68, 0x69};
    for (uint8_t a : addrs) {
        uint8_t who = 0;
        if (!mpuReadRegs(a, 0x75, &who, 1)) continue;
        // Genuine MPU6050 (0x68) + common GY-521 compatible clones (0x70/0x72/0x98)
        if (who == 0x68 || who == 0x70 || who == 0x72 || who == 0x98) {
            g_imu_addr = a;
            if (!mpuWriteReg(a, 0x6B, 0x01)) return false;  // Wake up, PLL X-gyro clock
            delay(15);
            // Verify ALL config writes & ACCEL_CONFIG readback so a NACK can never leave +/-2g scale active!
            uint8_t accel_rb = 0;
            if (!mpuWriteReg(a, 0x1A, 0x03) ||              // 44 Hz hardware DLPF (rejects N20 gear vibration)
                !mpuWriteReg(a, 0x1B, 0x08) ||              // Gyro +/-500 deg/s (65.5 LSB/(deg/s))
                !mpuWriteReg(a, 0x1C, 0x10) ||              // Accel +/-8g (4096 LSB/g)
                !mpuReadRegs(a, 0x1C, &accel_rb, 1) ||
                (accel_rb & 0x18u) != 0x10u) {
                Serial.printf("[WARN] MPU6050 config/readback failed at 0x%02X (ACCEL_CONFIG=0x%02X)\n", a, accel_rb);
                return false;
            }

            if (calibrate_bias) {
                // Quick stationary 3-axis gyro bias calibration (~40 ms). Rejected if robot is being moved.
                float   sum[3] = {0.0f, 0.0f, 0.0f};
                float   mn[3]  = {1e6f, 1e6f, 1e6f};
                float   mx[3]  = {-1e6f, -1e6f, -1e6f};
                int     valid  = 0;
                uint8_t raw[14];
                for (int i = 0; i < 32; ++i) {
                    if (mpuReadRegs(a, 0x3B, raw, sizeof(raw))) {
                        for (int k = 0; k < 3; ++k) {
                            const int16_t g_raw = static_cast<int16_t>((static_cast<uint16_t>(raw[8 + 2 * k]) << 8) | raw[9 + 2 * k]);
                            const float   dps   = static_cast<float>(g_raw) / 65.5f;
                            sum[k] += dps;
                            if (dps < mn[k]) mn[k] = dps;
                            if (dps > mx[k]) mx[k] = dps;
                        }
                        ++valid;
                    }
                    delay(1);
                }
                const bool still = (valid >= 20) && (mx[0] - mn[0] < 15.0f) && (mx[1] - mn[1] < 15.0f) && (mx[2] - mn[2] < 15.0f);
                for (int k = 0; k < 3; ++k) {
                    g_imu_gbias[k] = still ? (sum[k] / static_cast<float>(valid)) : 0.0f;
                }
            }
            g_imu_err_streak = 0;
            Serial.printf("[IMU] MPU6050 detected at 0x%02X (WHO=0x%02X, gbias=%.2f/%.2f/%.2f dps)\n",
                          a, who, g_imu_gbias[0], g_imu_gbias[1], g_imu_gbias[2]);
            return true;
        }
    }
    Serial.println("[IMU] MPU6050 not detected on Wire1 (optional — running without IMU).");
    return false;
}

// Battery EMA, sag-immunity & false-positive-proof charging state
float    g_vbat_ema        = 7.80f;
float    g_vbat_idle_ref   = 7.80f;
uint8_t  g_soc_display     = 75;
bool     g_vbat_seeded     = false;
uint32_t g_last_vbat_ms    = 0;
uint32_t g_idle_since_ms   = 0;
float    g_chg_base_v      = 7.80f;
uint32_t g_chg_base_ms     = 0;
bool     g_chg_base_seeded = false;
float    g_chg_peak_v      = 0.0f;
uint32_t g_chg_drop_ms     = 0;
bool     g_charging        = false;

// TTP223 Non-Overlapping Gesture FSM (v2.3 locked: 8.0s factory reset below ~12s auto-recal)
bool     g_touch_prev         = false;
uint32_t g_touch_down_ms      = 0;
uint32_t g_last_tap_up_ms     = 0;
uint8_t  g_tap_count          = 0;
uint32_t g_poke_window_ms     = 0;
uint8_t  g_poke_count         = 0;
bool     g_cuddle_sent        = false;
bool     g_reset_triggered    = false;
uint8_t  g_last_reset_pct     = 255;

// 16x trimmed-mean ADC read (drops 2 lowest + 2 highest to reject SAR kickback & EMI)
uint16_t readAdcTrimmedMv(int pin) {
    uint16_t samples[16];
    for (int i = 0; i < 16; ++i) {
        samples[i] = static_cast<uint16_t>(analogReadMilliVolts(pin));
    }
    std::sort(samples, samples + 16);
    uint32_t sum = 0;
    for (int i = 2; i < 14; ++i) {
        sum += samples[i];
    }
    return static_cast<uint16_t>(sum / 12u);
}

// 8-sample median ADC read for fast 100 Hz cliff ladder (< 0.4 ms)
uint16_t readAdcMedian8Mv(int pin) {
    uint16_t s[8];
    for (int i = 0; i < 8; ++i) {
        s[i] = static_cast<uint16_t>(analogReadMilliVolts(pin));
    }
    std::sort(s, s + 8);
    return static_cast<uint16_t>((static_cast<uint32_t>(s[3]) + s[4]) >> 1);
}

// Bit-bang 9 SCL pulses on GPIO 19/20 in case a mid-read reset left VL53L0X holding SDA LOW
void clearI2cBus(int sda, int scl) {
    pinMode(sda, INPUT_PULLUP);
    pinMode(scl, OUTPUT_OPEN_DRAIN);
    digitalWrite(scl, HIGH);
    delayMicroseconds(10);
    for (int i = 0; i < 9; ++i) {
        digitalWrite(scl, LOW);
        delayMicroseconds(10);
        digitalWrite(scl, HIGH);
        delayMicroseconds(10);
    }
    // Generate STOP condition
    pinMode(sda, OUTPUT_OPEN_DRAIN);
    digitalWrite(sda, LOW);
    delayMicroseconds(10);
    digitalWrite(scl, HIGH);
    delayMicroseconds(10);
    digitalWrite(sda, HIGH);
    delayMicroseconds(10);
}

// Touch FSM state:
// - Plain hold (>= 1.0 s): unlimited Cuddle (never hijacked by Pairing or Factory Reset!)
// - Tap-then-hold (within 600 ms): 2.5..5.0 s -> Pairing PIN, 5.0..8.0 s -> Factory Reset
bool     g_touch_service_hold    = false;  // Armed only on tap-then-hold
uint32_t g_charge_suspect_until  = 0;

void updateTouchFsm(uint32_t now_ms, bool raw_touch, bool ota_confirm_pending) {
    // Rising edge
    if (raw_touch && !g_touch_prev) {
        g_touch_down_ms      = now_ms;
        g_cuddle_sent        = false;
        g_reset_triggered    = false;
        g_last_reset_pct     = 255;
        // Arm service hold (Pairing / Factory Reset) if preceded by ANY tap within 600 ms
        // (decoupled from g_tap_count which flushes at 260 ms so 260..600 ms window always works!)
        g_touch_service_hold = (g_last_tap_up_ms != 0u && (now_ms - g_last_tap_up_ms) <= 600u);
        if (g_touch_service_hold) {
            g_tap_count      = 0;
            g_last_tap_up_ms = 0u;
        }
    }

    // Held state
    if (raw_touch) {
        const uint32_t held_ms = now_ms - g_touch_down_ms;
        if (!ota_confirm_pending) {
            if (!g_touch_service_hold) {
                // Unlimited affectionate cuddle hold (>= 1.0 s until hand lifts)
                if (held_ms >= 1000u && !g_cuddle_sent) {
                    g_cuddle_sent = true;
                    EventQueues::sendTouch({TouchEventType::CuddleStart, 0});
                }
            } else {
                // Tap-then-hold service gesture: 5.0..8.0 s factory reset countdown
                if (held_ms >= 5000u && held_ms < 8000u) {
                    const uint8_t pct = static_cast<uint8_t>(((held_ms - 5000u) * 100u) / 3000u);
                    if (pct / 5u != g_last_reset_pct / 5u) {
                        g_last_reset_pct = pct;
                        EventQueues::sendTouch({TouchEventType::FactoryResetProgress, pct});
                    }
                } else if (held_ms >= 8000u && !g_reset_triggered) {
                    g_reset_triggered = true;
                    EventQueues::sendTouch({TouchEventType::FactoryResetTrigger, 100});
                }
            }
        }
    }

    // Falling edge (strictly non-overlapping release bands)
    if (!raw_touch && g_touch_prev) {
        const uint32_t held_ms = now_ms - g_touch_down_ms;

        if (ota_confirm_pending && held_ms >= 30u && held_ms < 350u) {
            EventQueues::sendTouch({TouchEventType::OtaConfirmTap, 0});
        } else if (!ota_confirm_pending) {
            if (g_cuddle_sent) {
                g_cuddle_sent = false;
                EventQueues::sendTouch({TouchEventType::CuddleEnd, 0});
            }
            if (g_last_reset_pct != 255 && !g_reset_triggered) {
                g_last_reset_pct = 255;
                g_tap_count      = 0;
                EventQueues::sendTouch({TouchEventType::FactoryResetCancel, 0});
            } else if (g_touch_service_hold && held_ms >= 2500u && held_ms < 5000u) {
                // Tap-then-hold released between 2.5s and 4.99s -> Pairing Mode + IPS 6-digit PIN
                g_tap_count = 0;
                EventQueues::sendTouch({TouchEventType::PairingHold, 0});
            } else if (held_ms >= 30u && held_ms < 350u) {
                // Short tap: accumulate multi-tap for Pet (2..5) or GrumpyPoke (6+ in 1.8s)
                if (now_ms - g_poke_window_ms > 1800u) {
                    g_poke_window_ms = now_ms;
                    g_poke_count     = 0;
                }
                ++g_poke_count;
                if (g_poke_count >= 6) {
                    g_poke_count     = 0;
                    g_tap_count      = 0;
                    g_last_tap_up_ms = 0u;
                    EventQueues::sendTouch({TouchEventType::GrumpyPoke, 6});
                } else {
                    ++g_tap_count;
                    g_last_tap_up_ms = now_ms;
                }
            } else if (g_touch_service_hold) {
                g_tap_count = 0;  // Never leak priming tap on aborted service hold
            }
        }
        g_touch_service_hold = false;
    }

    // Flush tap burst after snappier 260 ms inter-tap timeout
    if (!raw_touch && g_tap_count > 0 && (now_ms - g_last_tap_up_ms >= 260u)) {
        if (g_tap_count == 1) {
            EventQueues::sendTouch({TouchEventType::Tap, 1});
        } else {
            EventQueues::sendTouch({TouchEventType::Pet, g_tap_count});
        }
        g_tap_count = 0;
    }

    g_touch_prev = raw_touch;
}

}  // namespace

namespace SafetySensors {

bool init(const NekoConfig& cfg) {
    // 1. Configure ADC1 pins (11 dB attenuation -> ~0..3.1V linear ceiling on ESP32-S3)
    analogReadResolution(12);
    analogSetPinAttenuation(Pins::VBAT_ADC, ADC_11db);
    analogSetPinAttenuation(Pins::CLIFF_ADC, ADC_11db);

    // 2. Configure TTP223 touch input
    pinMode(Pins::TOUCH_IN, INPUT);

    // 3. Dedicated Wire1 I2C for VL53L0X (NEVER call legacy i2c_driver_install on IDF 5.3!)
    clearI2cBus(Pins::TOF_SDA, Pins::TOF_SCL);
    Wire1.begin(Pins::TOF_SDA, Pins::TOF_SCL, 400000);
    Wire1.setTimeOut(25);  // Prevent stuck I2C bus from stalling 100 Hz safety loop (default is 50 ms)
    g_tof.setBus(&Wire1);
    g_tof.setTimeout(25);
    g_tof_ok         = g_tof.init();
    g_tof_seen       = g_tof_ok;
    g_tof_err_streak = 0;
    g_tof_reprobe_ms = millis();
    if (g_tof_ok) {
        g_tof.setMeasurementTimingBudget(20000);  // 20 ms fast continuous ranging (~50 Hz)
        g_tof.startContinuous(20);
        g_last_tof_ms = millis();
    } else {
        Serial.println("[WARN] VL53L0X init failed on Wire1 (GPIO 19/20)!");
    }

    // 3b. Auto-detect optional GY-521 MPU6050 IMU on the same Wire1 bus (0x68/0x69)
    // Reset all runtime IMU state so re-init (or tests) always starts clean
    g_imu_ref_ok        = false;
    g_imu_ref_n         = 0u;
    g_imu_ref_acc[0]    = g_imu_ref_acc[1] = g_imu_ref_acc[2] = 0.0f;
    g_imu_up[0]         = 0.0f;
    g_imu_up[1]         = 0.0f;
    g_imu_up[2]         = 1.0f;
    g_imu_flipped       = false;
    g_imu_flip_since_ms = 0u;
    g_imu_up_since_ms   = 0u;
    g_last_imu_amag     = 1.0f;
    g_last_imu_yaw_dps  = 0.0f;
    g_last_imu_tilt_deg = 0.0f;
    g_imu_reprobe_ms    = millis();
    g_imu_ok            = initMpu6050(true);
    g_imu_seen          = g_imu_ok;

    // 4. Seed initial VBAT reading
    const float v_init = (static_cast<float>(readAdcTrimmedMv(Pins::VBAT_ADC)) * 0.003f) * cfg.vbat_cal_mult;
    g_vbat_ema         = v_init;
    g_vbat_idle_ref    = v_init;
    g_soc_display      = voltsToSocPct(v_init);
    g_vbat_seeded      = true;
    g_idle_since_ms    = millis();
    g_chg_base_v       = v_init;
    g_chg_base_ms      = millis();
    g_chg_base_seeded  = false;
    g_chg_peak_v       = v_init;
    g_chg_drop_ms      = 0;
    g_charging         = false;
    g_imu_reprobe_stage = 0;
    return g_tof_ok;
}

void poll(uint32_t now_ms, bool motors_moving, bool ota_confirm_pending, const NekoConfig& cfg, SensorSnapshot& out) {
    // 1. 4-State Cliff IR Ladder (100 Hz, 8-sample median + 2-sample / 20 ms glitch filter)
    const uint16_t cliff_mv = readAdcMedian8Mv(Pins::CLIFF_ADC);
    bool raw_l = false;
    bool raw_r = false;
    if (cliff_mv < cfg.cliff_band_safe_mv) {
        raw_l = false;
        raw_r = false;
    } else if (cliff_mv < cfg.cliff_band_r_mv) {
        raw_l = false;
        raw_r = true;
    } else if (cliff_mv < cfg.cliff_band_l_mv) {
        raw_l = true;
        raw_r = false;
    } else {
        raw_l = true;
        raw_r = true;
    }

    g_cliff_l_streak = raw_l ? static_cast<uint8_t>(std::min<int>(g_cliff_l_streak + 1, 10)) : 0;
    g_cliff_r_streak = raw_r ? static_cast<uint8_t>(std::min<int>(g_cliff_r_streak + 1, 10)) : 0;

    out.cliff_mv    = cliff_mv;
    out.cliff_left  = (cfg.cliff_enabled != 0) && (g_cliff_l_streak >= 2);
    out.cliff_right = (cfg.cliff_enabled != 0) && (g_cliff_r_streak >= 2);

    // 2. Non-blocking VL53L0X continuous ranging (with 10-error backoff so stuck I2C never starves Core 1!)
    if (!g_tof_ok && g_tof_seen && (now_ms - g_tof_reprobe_ms) >= 5000u) {
        g_tof_reprobe_ms = now_ms;
        if (g_tof.init()) {
            g_tof.setMeasurementTimingBudget(20000);
            g_tof.startContinuous(g_tof_sleep ? 200 : 20);
            g_tof_ok         = true;
            g_tof_err_streak = 0;
            g_last_tof_ms    = now_ms;
        }
    }
    if (g_tof_ok) {
        const bool want_sleep = g_tof_sleep_req.load();
        if (want_sleep != g_tof_sleep) {
            g_tof_sleep = want_sleep;
            g_tof.stopContinuous();
            g_tof.startContinuous(want_sleep ? 200 : 20);
            g_last_tof_ms = now_ms;  // Prevent spurious 1-tick tof_fault when exiting 200 ms sleep!
        }
        const uint8_t irq = g_tof.readReg(0x13);
        if (g_tof.last_status != 0) {
            if (++g_tof_err_streak >= 10u) {
                g_tof_ok         = false;
                g_tof_reprobe_ms = now_ms;
                Serial.println("[WARN] VL53L0X I2C lost (>10 errors) -> pausing ToF, re-probing every 5 s.");
            }
        } else {
            g_tof_err_streak = 0;
            if ((irq & 0x07u) != 0u) {
                const uint16_t raw_mm = g_tof.readRangeContinuousMillimeters();
                if (!g_tof.timeoutOccurred() && g_tof.last_status == 0) {
                    if (raw_mm >= 8190u) {
                        g_last_tof_mm = -1;  // Out of range (clear space)
                    } else {
                        int32_t adj   = static_cast<int32_t>(raw_mm) + cfg.tof_offset_mm;
                        g_last_tof_mm = static_cast<int16_t>(adj < 0 ? 0 : (adj > 2000 ? 2000 : adj));
                    }
                    g_last_tof_ms = now_ms;
                }
            }
        }
        const uint32_t stale_limit = g_tof_sleep ? 800u : 180u;
        out.tof_fault              = !g_tof_ok || ((now_ms - g_last_tof_ms) > stale_limit);
        out.tof_mm                 = out.tof_fault ? -1 : g_last_tof_mm;
    } else {
        out.tof_fault = true;
        out.tof_mm    = -1;
    }

    // 3. 2S Battery ADC (10 Hz, 16x trimmed mean, EMA, sag-compensated SoC, rebound-proof charge detect)
    if (now_ms - g_last_vbat_ms >= 100u) {
        g_last_vbat_ms = now_ms;
        const float v_raw = (static_cast<float>(readAdcTrimmedMv(Pins::VBAT_ADC)) * 0.003f) * cfg.vbat_cal_mult;
        if (!g_vbat_seeded) {
            g_vbat_ema    = v_raw;
            g_vbat_seeded = true;
        } else {
            g_vbat_ema = g_vbat_ema * 0.92f + v_raw * 0.08f;
        }

        if (motors_moving) {
            g_idle_since_ms        = now_ms;
            g_chg_base_seeded      = false;
            g_chg_drop_ms          = 0;
            g_charge_suspect_until = 0u;
        } else {
            // Track resting idle reference once rebound settles (> 3s idle)
            if (now_ms - g_idle_since_ms >= 3000u) {
                // Fast USB-C cable-yank guard: after 8 s post-drive rebound, a +35 mV jump or >= 8.47 V
                // pauses autonomous roaming for 45 s (covering the full CC charge latch window)
                // without false-latching on a freshly charged unplugged 8.40-8.46 V pack!
                if (!g_charging && (now_ms - g_idle_since_ms >= 8000u) &&
                    (((g_vbat_ema - g_vbat_idle_ref) >= 0.035f) || g_vbat_ema >= 8.47f)) {
                    g_charge_suspect_until = now_ms + 45000u;
                }
                g_vbat_idle_ref = g_vbat_idle_ref * 0.95f + g_vbat_ema * 0.05f;
            }

            // Rebound-proof charging detection: seed baseline ONLY AFTER 15 s post-drive rebound!
            if (now_ms - g_idle_since_ms < 15000u) {
                g_chg_base_seeded = false;
                g_chg_drop_ms     = 0;
            } else {
                if (!g_chg_base_seeded) {
                    g_chg_base_v      = g_vbat_ema;
                    g_chg_peak_v      = g_vbat_ema;
                    g_chg_base_ms     = now_ms;
                    g_chg_base_seeded = true;
                }
                if (g_vbat_ema > g_chg_peak_v) g_chg_peak_v = g_vbat_ema;
                // Static CV latch >= 8.48 V (safely above fresh 8.40 V resting pack + divider tolerance)
                if (g_vbat_ema >= 8.48f && (now_ms - g_idle_since_ms >= 25000u)) {
                    g_charging = true;
                }
                // Fast unplug clear: >= 35 mV drop from peak sustained for 1.5 s clears latch immediately
                if (g_charging) {
                    if ((g_chg_peak_v - g_vbat_ema) >= 0.035f && g_vbat_ema < 8.46f) {
                        if (g_chg_drop_ms == 0u) g_chg_drop_ms = now_ms;
                        if (now_ms - g_chg_drop_ms >= 1500u) {
                            g_charging    = false;
                            g_chg_peak_v  = g_vbat_ema;
                            g_chg_base_v  = g_vbat_ema;
                            g_chg_base_ms = now_ms;
                            g_chg_drop_ms = 0u;
                        }
                    } else {
                        g_chg_drop_ms = 0u;
                    }
                }
                // Sustained +60 mV rise over 30 s (from post-rebound baseline) confirms active CC charging
                if (now_ms - g_chg_base_ms >= 30000u) {
                    if ((g_vbat_ema - g_chg_base_v) >= 0.06f) {
                        g_charging = true;
                    }
                    g_chg_base_v  = g_vbat_ema;
                    g_chg_base_ms = now_ms;
                }
            }
        }
        // Always keep SoC fresh (including while driving) so 20%/10%/5% tiers never act on idle-only stale data.
        g_soc_display = voltsToSocPct(g_vbat_ema);
    }

    out.vbat_v         = g_vbat_ema;
    out.battery_pct    = g_soc_display;
    out.charging       = g_charging;
    out.charge_suspect = !g_charging && (g_charge_suspect_until != 0u) &&
                         (static_cast<int32_t>(now_ms - g_charge_suspect_until) < 0);

    // 4. TTP223 Roof Capacitive Touch FSM
    const bool raw_touch = (digitalRead(Pins::TOUCH_IN) == HIGH);
    out.touch_active     = raw_touch;
    updateTouchFsm(now_ms, raw_touch, ota_confirm_pending);

    // 5. Optional GY-521 MPU6050 IMU (100 Hz burst read on shared Wire1, < 0.35 ms)
    out.imu_ok         = false;
    out.imu_accel_g    = 1.0f;
    out.imu_gyro_z_dps = 0.0f;
    out.imu_tilt_deg   = 0.0f;
    out.imu_flipped    = false;

    // Non-blocking 2-stage MPU6050 re-probe (ZERO delay(15) inside 100 Hz SafetyMotor!)
    if (!g_imu_ok && g_imu_seen) {
        if (g_imu_reprobe_stage == 0u && (now_ms - g_imu_reprobe_ms) >= 5000u) {
            g_imu_reprobe_ms = now_ms;
            uint8_t who = 0;
            if (mpuReadRegs(g_imu_addr, 0x75, &who, 1) &&
                (who == 0x68 || who == 0x70 || who == 0x72 || who == 0x98) &&
                mpuWriteReg(g_imu_addr, 0x6B, 0x01)) {
                g_imu_reprobe_stage = 1u;
            }
        } else if (g_imu_reprobe_stage == 1u && (now_ms - g_imu_reprobe_ms) >= 20u) {
            g_imu_reprobe_stage = 0u;
            g_imu_reprobe_ms    = now_ms;
            uint8_t accel_rb = 0;
            if (mpuWriteReg(g_imu_addr, 0x1A, 0x03) &&
                mpuWriteReg(g_imu_addr, 0x1B, 0x08) &&
                mpuWriteReg(g_imu_addr, 0x1C, 0x10) &&
                mpuReadRegs(g_imu_addr, 0x1C, &accel_rb, 1) &&
                (accel_rb & 0x18u) == 0x10u) {
                g_imu_ok         = true;
                g_imu_err_streak = 0;
                Serial.printf("[IMU] MPU6050 recovered at 0x%02X\n", g_imu_addr);
            }
        }
    }

    if (g_imu_ok) {
        uint8_t raw[14];
        bool    valid_pkt = mpuReadRegs(g_imu_addr, 0x3B, raw, sizeof(raw));
        if (valid_pkt) {
            // Reject all-zero corrupt burst packet (e.g. chip brownout/reset) so it never fakes 0g FreeFall!
            uint8_t any_nz = 0;
            for (size_t i = 0; i < sizeof(raw); ++i) any_nz |= raw[i];
            if (any_nz == 0u) valid_pkt = false;
        }
        if (valid_pkt) {
            g_imu_err_streak = 0;
            float a[3];
            float g[3];
            for (int k = 0; k < 3; ++k) {
                const int16_t ar = static_cast<int16_t>((static_cast<uint16_t>(raw[2 * k]) << 8) | raw[2 * k + 1]);
                const int16_t gr = static_cast<int16_t>((static_cast<uint16_t>(raw[8 + 2 * k]) << 8) | raw[9 + 2 * k]);
                a[k] = static_cast<float>(ar) / 4096.0f;   // +/-8g
                g[k] = static_cast<float>(gr) / 65.5f;     // +/-500 dps
            }
            const float amag = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);

            // Ultra-slow 3-axis bias tracking while completely stationary at ~1 g
            const bool rest = !motors_moving && fabsf(amag - 1.0f) < 0.10f &&
                              fabsf(g[0] - g_imu_gbias[0]) < 3.5f && fabsf(g[1] - g_imu_gbias[1]) < 3.5f &&
                              fabsf(g[2] - g_imu_gbias[2]) < 3.5f;
            if (rest) {
                for (int k = 0; k < 3; ++k) g_imu_gbias[k] = g_imu_gbias[k] * 0.998f + g[k] * 0.002f;
            }

            // Capture mounting "up" reference: 500 ms at rest with cliff sensing enabled and BOTH cliffs on desk
            const bool on_desk = (cfg.cliff_enabled != 0) && !out.cliff_left && !out.cliff_right;
            if (!g_imu_ref_ok) {
                if (rest && on_desk) {
                    if (g_imu_ref_n == 0u) g_imu_ref_since_ms = now_ms;
                    for (int k = 0; k < 3; ++k) g_imu_ref_acc[k] += a[k];
                    ++g_imu_ref_n;
                    if (g_imu_ref_n >= 50u && (now_ms - g_imu_ref_since_ms) >= 450u) {
                        const float m = sqrtf(g_imu_ref_acc[0] * g_imu_ref_acc[0] + g_imu_ref_acc[1] * g_imu_ref_acc[1] +
                                              g_imu_ref_acc[2] * g_imu_ref_acc[2]);
                        if (m > 1e-3f) {
                            for (int k = 0; k < 3; ++k) g_imu_up[k] = g_imu_ref_acc[k] / m;
                            g_imu_ref_ok = true;
                            Serial.printf("[IMU] Up-reference locked (%.2f, %.2f, %.2f)\n", g_imu_up[0], g_imu_up[1], g_imu_up[2]);
                        }
                    }
                } else {
                    g_imu_ref_n      = 0u;
                    g_imu_ref_acc[0] = g_imu_ref_acc[1] = g_imu_ref_acc[2] = 0.0f;
                }
            }

            // Yaw rate = bias-corrected gyro projected onto the "up" axis (correct for ANY flat mounting)
            const float yaw_dps = (g[0] - g_imu_gbias[0]) * g_imu_up[0] + (g[1] - g_imu_gbias[1]) * g_imu_up[1] +
                                  (g[2] - g_imu_gbias[2]) * g_imu_up[2];

            // Tilt = angle between measured gravity and the learned "up" reference
            float cos_t = 1.0f;
            if (amag > 0.15f) cos_t = (a[0] * g_imu_up[0] + a[1] * g_imu_up[1] + a[2] * g_imu_up[2]) / amag;
            if (cos_t > 1.0f) cos_t = 1.0f;
            if (cos_t < -1.0f) cos_t = -1.0f;
            const float tilt_deg = acosf(cos_t) * 57.2957795f;

            // Hysteretic upside-down / tipped-over latch (>115 deg for 250 ms; clears <75 deg for 300 ms).
            // Disabled until the up-reference is locked so a chip-down mount can never false-lock the motors.
            if (!g_imu_ref_ok) {
                g_imu_flipped       = false;
                g_imu_flip_since_ms = 0u;
            } else if (!g_imu_flipped) {
                if (tilt_deg > 115.0f && amag > 0.45f) {
                    if (g_imu_flip_since_ms == 0u) g_imu_flip_since_ms = now_ms;
                    if (now_ms - g_imu_flip_since_ms >= 250u) {
                        g_imu_flipped     = true;
                        g_imu_up_since_ms = 0u;
                    }
                } else {
                    g_imu_flip_since_ms = 0u;
                }
            } else {
                if (tilt_deg < 75.0f && amag > 0.45f) {
                    if (g_imu_up_since_ms == 0u) g_imu_up_since_ms = now_ms;
                    if (now_ms - g_imu_up_since_ms >= 300u) {
                        g_imu_flipped       = false;
                        g_imu_flip_since_ms = 0u;
                    }
                } else {
                    g_imu_up_since_ms = 0u;
                }
            }

            g_last_imu_amag     = amag;
            g_last_imu_yaw_dps  = yaw_dps;
            g_last_imu_tilt_deg = tilt_deg;
            out.imu_ok          = true;
            out.imu_accel_g     = amag;
            out.imu_gyro_z_dps  = yaw_dps;
            out.imu_tilt_deg    = tilt_deg;
            out.imu_flipped     = g_imu_flipped;
        } else {
            if (++g_imu_err_streak >= 10u) {
                g_imu_ok            = false;
                g_imu_flipped       = false;
                g_imu_flip_since_ms = 0u;
                g_imu_reprobe_ms    = now_ms;
                Serial.println("[WARN] MPU6050 I2C lost (>10 NACKs/zero packets) -> IMU paused, re-probing every 5 s.");
            } else {
                // Hold last valid reading across brief I2C glitches (prevents flipped->upright->flipped flicker!)
                out.imu_ok         = true;
                out.imu_accel_g    = g_last_imu_amag;
                out.imu_gyro_z_dps = g_last_imu_yaw_dps;
                out.imu_tilt_deg   = g_last_imu_tilt_deg;
                out.imu_flipped    = g_imu_flipped;
            }
        }
    }

    out.timestamp_ms = now_ms;
}

float getIdleVbatV() {
    return g_vbat_idle_ref;
}

void setTofSleepMode(bool sleep_mode) {
    // Thread-safe atomic request applied inside SafetySensors::poll() on Core 1
    g_tof_sleep_req.store(sleep_mode);
}

}  // namespace SafetySensors

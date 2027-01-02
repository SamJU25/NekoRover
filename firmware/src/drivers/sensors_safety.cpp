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
int16_t           g_last_tof_mm     = -1;
uint32_t          g_last_tof_ms     = 0;
bool              g_tof_sleep       = false;
std::atomic<bool> g_tof_sleep_req{false};

// Cliff 2-sample (20 ms) glitch filter
uint8_t  g_cliff_l_streak  = 0;
uint8_t  g_cliff_r_streak  = 0;

// Auto-detected GY-521 MPU6050 (RBD-0104) on shared Wire1 (GPIO 19/20, 0x68/0x69)
bool     g_imu_ok            = false;
uint8_t  g_imu_addr          = 0x68;
uint8_t  g_imu_err_streak    = 0;
float    g_imu_gz_bias_dps   = 0.0f;
bool     g_imu_flipped       = false;
uint32_t g_imu_flip_since_ms = 0;
uint32_t g_imu_up_since_ms   = 0;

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

bool initMpu6050() {
    const uint8_t addrs[2] = {0x68, 0x69};
    for (uint8_t a : addrs) {
        uint8_t who = 0;
        if (!mpuReadRegs(a, 0x75, &who, 1)) continue;
        // Genuine MPU6050 (0x68) + common GY-521 compatible clones (0x70/0x72/0x98)
        if (who == 0x68 || who == 0x70 || who == 0x72 || who == 0x98) {
            g_imu_addr = a;
            if (!mpuWriteReg(a, 0x6B, 0x01)) return false;  // Wake up, PLL X-gyro clock
            delay(15);
            mpuWriteReg(a, 0x1A, 0x03);  // 44 Hz hardware DLPF (rejects N20 gear vibration)
            mpuWriteReg(a, 0x1B, 0x08);  // Gyro +/-500 deg/s (65.5 LSB/(deg/s))
            mpuWriteReg(a, 0x1C, 0x10);  // Accel +/-8g (4096 LSB/g)

            // Quick stationary gyro-Z bias calibration (~32 ms)
            float sum_gz = 0.0f;
            float min_gz = 1e6f;
            float max_gz = -1e6f;
            int   valid  = 0;
            uint8_t raw[14];
            for (int i = 0; i < 32; ++i) {
                if (mpuReadRegs(a, 0x3B, raw, sizeof(raw))) {
                    const int16_t gz_raw = static_cast<int16_t>((static_cast<uint16_t>(raw[12]) << 8) | raw[13]);
                    const float   gz_dps = static_cast<float>(gz_raw) / 65.5f;
                    sum_gz += gz_dps;
                    if (gz_dps < min_gz) min_gz = gz_dps;
                    if (gz_dps > max_gz) max_gz = gz_dps;
                    ++valid;
                }
                delay(1);
            }
            if (valid >= 20 && (max_gz - min_gz) < 15.0f) {
                g_imu_gz_bias_dps = sum_gz / static_cast<float>(valid);
            } else {
                g_imu_gz_bias_dps = 0.0f;
            }
            g_imu_err_streak = 0;
            Serial.printf("[IMU] MPU6050 detected at 0x%02X (WHO=0x%02X, gz_bias=%.2f dps)\n",
                          a, who, g_imu_gz_bias_dps);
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
float    g_chg_peak_v      = 0.0f;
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

void updateTouchFsm(uint32_t now_ms, bool raw_touch, bool ota_confirm_pending) {
    // Rising edge
    if (raw_touch && !g_touch_prev) {
        g_touch_down_ms   = now_ms;
        g_cuddle_sent     = false;
        g_reset_triggered = false;
        g_last_reset_pct  = 255;
    }

    // Held state (Cuddle 1.2..4.9s | Pairing release 3.0..5.0s | Reset countdown 5.5..8.0s)
    if (raw_touch) {
        const uint32_t held_ms = now_ms - g_touch_down_ms;
        if (!ota_confirm_pending) {
            if (held_ms >= 1200u && held_ms < 3000u && !g_cuddle_sent) {
                g_cuddle_sent = true;
                EventQueues::sendTouch({TouchEventType::CuddleStart, 0});
            } else if (held_ms >= 3000u && g_cuddle_sent) {
                g_cuddle_sent = false;
                EventQueues::sendTouch({TouchEventType::CuddleEnd, 0});
            }
            if (held_ms >= 5500u && held_ms < 8000u) {
                const uint8_t pct = static_cast<uint8_t>(((held_ms - 5500u) * 100u) / 2500u);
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
                // User released during 5.5..7.9s reset countdown -> cleanly cancel reset overlay
                g_last_reset_pct = 255;
                EventQueues::sendTouch({TouchEventType::FactoryResetCancel, 0});
            } else if (held_ms >= 3000u && held_ms < 5500u) {
                // Release between 3.0s and 5.49s -> Pairing Mode + IPS 6-digit PIN
                EventQueues::sendTouch({TouchEventType::PairingHold, 0});
            } else if (held_ms >= 30u && held_ms < 350u) {
                // Short tap: accumulate multi-tap for Pet (2..4) or GrumpyPoke (5+ in 2s)
                if (now_ms - g_poke_window_ms > 2000u) {
                    g_poke_window_ms = now_ms;
                    g_poke_count     = 0;
                }
                ++g_poke_count;
                if (g_poke_count >= 5) {
                    g_poke_count = 0;
                    g_tap_count  = 0;
                    EventQueues::sendTouch({TouchEventType::GrumpyPoke, 5});
                } else {
                    ++g_tap_count;
                    g_last_tap_up_ms = now_ms;
                }
            }
        }
    }

    // Flush tap burst after 400 ms inter-tap timeout
    if (!raw_touch && g_tap_count > 0 && (now_ms - g_last_tap_up_ms >= 400u)) {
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
    g_tof.setBus(&Wire1);
    g_tof.setTimeout(25);
    g_tof_ok = g_tof.init();
    if (g_tof_ok) {
        g_tof.setMeasurementTimingBudget(20000);  // 20 ms fast continuous ranging (~50 Hz)
        g_tof.startContinuous(20);
        g_last_tof_ms = millis();
    } else {
        Serial.println("[WARN] VL53L0X init failed on Wire1 (GPIO 19/20)!");
    }

    // 3b. Auto-detect optional GY-521 MPU6050 IMU on the same Wire1 bus (0x68/0x69)
    g_imu_ok = initMpu6050();

    // 4. Seed initial VBAT reading
    const float v_init = (static_cast<float>(readAdcTrimmedMv(Pins::VBAT_ADC)) * 0.003f) * cfg.vbat_cal_mult;
    g_vbat_ema         = v_init;
    g_vbat_idle_ref    = v_init;
    g_soc_display      = voltsToSocPct(v_init);
    g_vbat_seeded      = true;
    g_idle_since_ms    = millis();
    g_chg_base_v       = v_init;
    g_chg_base_ms      = millis();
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

    // 2. Non-blocking VL53L0X continuous ranging (verify I2C last_status == 0 so NACK triggers tof_fault!)
    if (g_tof_ok) {
        const bool want_sleep = g_tof_sleep_req.load();
        if (want_sleep != g_tof_sleep) {
            g_tof_sleep = want_sleep;
            g_tof.stopContinuous();
            g_tof.startContinuous(want_sleep ? 200 : 20);
        }
        const uint8_t irq = g_tof.readReg(0x13);
        if (g_tof.last_status == 0 && (irq & 0x07u) != 0u) {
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
        const uint32_t stale_limit = g_tof_sleep ? 800u : 180u;
        out.tof_fault              = (now_ms - g_last_tof_ms) > stale_limit;
        out.tof_mm                 = out.tof_fault ? -1 : g_last_tof_mm;
    } else {
        out.tof_fault = true;
        out.tof_mm    = -1;
    }

    // 3. 2S Battery ADC (10 Hz, 16x trimmed mean, EMA, sag-compensated SoC, false-positive-proof charge detect)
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
            g_idle_since_ms = now_ms;
            g_chg_base_ms   = now_ms;
            g_chg_base_v    = g_vbat_ema;
        } else {
            // Track resting idle reference once rebound settles (> 3s idle)
            if (now_ms - g_idle_since_ms >= 3000u) {
                g_vbat_idle_ref = g_vbat_idle_ref * 0.95f + g_vbat_ema * 0.05f;
                g_soc_display   = voltsToSocPct(g_vbat_ema);
            }

            // False-positive-proof charging detection (requires >= 15s idle; fresh 8.40V resting pack will NOT false-trigger!)
            if (now_ms - g_idle_since_ms >= 15000u) {
                if (g_vbat_ema > g_chg_peak_v) g_chg_peak_v = g_vbat_ema;
                if (g_vbat_ema >= 8.42f && (now_ms - g_idle_since_ms >= 25000u)) {
                    g_charging = true;
                }
                if (now_ms - g_chg_base_ms >= 30000u) {
                    if ((g_vbat_ema - g_chg_base_v) >= 0.06f) {
                        g_charging = true;
                    } else if ((g_chg_peak_v - g_vbat_ema) >= 0.04f && g_vbat_ema < 8.20f) {
                        g_charging   = false;
                        g_chg_peak_v = g_vbat_ema;
                    }
                    g_chg_base_v  = g_vbat_ema;
                    g_chg_base_ms = now_ms;
                }
            }
        }
    }

    out.vbat_v      = g_vbat_ema;
    out.battery_pct = g_soc_display;
    out.charging    = g_charging;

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

    if (g_imu_ok) {
        uint8_t raw[14];
        if (mpuReadRegs(g_imu_addr, 0x3B, raw, sizeof(raw))) {
            g_imu_err_streak = 0;
            const int16_t ax_r = static_cast<int16_t>((static_cast<uint16_t>(raw[0]) << 8) | raw[1]);
            const int16_t ay_r = static_cast<int16_t>((static_cast<uint16_t>(raw[2]) << 8) | raw[3]);
            const int16_t az_r = static_cast<int16_t>((static_cast<uint16_t>(raw[4]) << 8) | raw[5]);
            const int16_t gz_r = static_cast<int16_t>((static_cast<uint16_t>(raw[12]) << 8) | raw[13]);

            const float ax_g   = static_cast<float>(ax_r) / 4096.0f;
            const float ay_g   = static_cast<float>(ay_r) / 4096.0f;
            const float az_g   = static_cast<float>(az_r) / 4096.0f;
            const float amag   = sqrtf(ax_g * ax_g + ay_g * ay_g + az_g * az_g);
            const float gz_raw = static_cast<float>(gz_r) / 65.5f;

            // Ultra-slow bias tracking while completely stationary
            if (!motors_moving && fabsf(gz_raw - g_imu_gz_bias_dps) < 3.5f && fabsf(amag - 1.0f) < 0.12f) {
                g_imu_gz_bias_dps = g_imu_gz_bias_dps * 0.998f + gz_raw * 0.002f;
            }
            const float gz_dps = gz_raw - g_imu_gz_bias_dps;

            float cos_t = (amag > 0.15f) ? (az_g / amag) : 1.0f;
            if (cos_t > 1.0f) cos_t = 1.0f;
            if (cos_t < -1.0f) cos_t = -1.0f;
            const float tilt_deg = acosf(cos_t) * 57.2957795f;

            // Hysteretic upside-down / tipped-over latch (>115 deg for 250 ms; clears <75 deg for 300 ms)
            if (!g_imu_flipped) {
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

            out.imu_ok         = true;
            out.imu_accel_g    = amag;
            out.imu_gyro_z_dps = gz_dps;
            out.imu_tilt_deg   = tilt_deg;
            out.imu_flipped    = g_imu_flipped;
        } else {
            if (++g_imu_err_streak >= 10u) {
                g_imu_ok = false;
                Serial.println("[WARN] MPU6050 I2C lost (>10 NACKs) -> disabling IMU cleanly.");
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

#pragma once
#include <stdint.h>

struct WifiSlot {
    char ssid[33];
    char pass[65];
};

// Single versioned NVS configuration blob (CRC32-protected, live-reloaded via SeqLock).
struct NekoConfig {
    uint32_t magic;
    uint16_t schema_ver;

    // --- 4WD Drive & Movement Calibration ---
    int8_t   motor_trim_l;        // -20..+20 (%) straight-line trim
    int8_t   motor_trim_r;        // -20..+20 (%)
    uint8_t  motor_invert_l;      // 0 or 1
    uint8_t  motor_invert_r;      // 0 or 1
    uint16_t max_pwm_duty;        // 10-bit LEDC ceiling (default 716 = 70% for 6V N20 on 2S VBAT!)
    uint16_t min_breakaway_pwm;   // Deadband breakaway PWM (default 330 = ~32%)
    uint16_t accel_ms;            // S-curve ramp time (default 180 ms)
    uint16_t turn90_ms;           // Calibrated 90-deg pivot duration (default 340 ms)

    // --- Safety & Sensor Calibration ---
    uint16_t cliff_band_safe_mv;  // < 550 mV = safe
    uint16_t cliff_band_r_mv;     // 550..1450 mV = right cliff
    uint16_t cliff_band_l_mv;     // 1450..2500 mV = left cliff (>2500 = both)
    uint8_t  cliff_enabled;       // 1 = enabled (always default 1)
    uint16_t tof_stop_mm;         // Emergency obstacle stop (default 75 mm)
    uint16_t tof_slow_mm;         // Proportional slowdown start (default 300 mm)
    int16_t  tof_offset_mm;       // Range offset calibration
    float    vbat_cal_mult;       // 1-point multimeter multiplier (default 1.00f)
    uint16_t mic_clap_thresh;     // RMS spike threshold (default 2600)

    // --- Display & Audio ---
    uint8_t  display_rotation;    // 1 = landscape 280x240, 3 = inverted 180 deg
    uint8_t  audio_volume;        // 0..100 (capped internally <= 85% for 5V rail safety)
    uint8_t  audio_mute;          // 0 or 1

    // --- Camera ---
    uint8_t  cam_res;             // 0=QQVGA, 1=QVGA, 2=VGA
    uint8_t  cam_quality;         // 10..63 (default 14)
    uint8_t  cam_vflip;
    uint8_t  cam_hmirror;
    int8_t   cam_brightness;      // -2..+2
    uint8_t  cam_soft_sleep_ok;   // Probed by sys.selftest (0=safe fallback, 1=COM2 verified)

    // --- Security & Provisioning (3 Wi-Fi Slots + TRNG PIN SHA-256) ---
    WifiSlot wifi_slots[3];
    uint8_t  pin_sha256[32];      // SHA-256 of 6-digit pairing/login PIN
    char     setup_pin_plain[7];  // Cached 6-digit PIN shown ONLY on IPS during 5s roof pairing
    uint8_t  pin_initialized;

    // --- Persistent Pet Memory & Long-Term Personality Traits ---
    float    affection;           // 0.0..1.0
    float    trait_playful;       // 0.0..1.0 (grows from claps, dance, spin, play commands)
    float    trait_cuddly;        // 0.0..1.0 (grows from petting, cuddles, "good boy")
    float    trait_bold;          // 0.0..1.0 (grows from exploring/voice, dips from pokes/startles)
    uint32_t pet_count;
    uint32_t voice_cmd_count;
    uint32_t uptime_minutes;

    uint32_t crc32;
};

constexpr uint32_t NEKO_CONFIG_MAGIC      = 0x4E454B4Fu;  // "NEKO"
constexpr uint16_t NEKO_CONFIG_SCHEMA_VER = 2;
constexpr uint16_t NEKO_HARD_MAX_PWM      = 716;          // 70% of 1023 (5.88V RMS on 8.4V 2S)

NekoConfig makeDefaultConfig();
uint32_t   computeConfigCrc32(const NekoConfig& cfg);
void       clampConfig(NekoConfig& cfg);

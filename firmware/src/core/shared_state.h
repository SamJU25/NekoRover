#pragma once
#include "config/neko_config.h"
#include "core/seqlock.h"
#include <stdint.h>

// 16 Unified Core Animated Expressions (rendered in Glowing EMO Cyan-Blue #00E5FF)
enum class EmotionId : uint8_t {
    Neutral = 0,
    Happy = 1,
    Laughing = 2,
    Loving = 3,
    Kissy = 4,
    Cool = 5,
    Winking = 6,
    Relaxed = 7,
    Confused = 8,
    Shocked = 9,
    Angry = 10,
    Embarrassed = 11,
    Sad = 12,
    Crying = 13,
    Sleepy = 14,
    Dizzy = 15,
    Count = 16,

    // Semantic aliases for clean behavior-engine readability
    HappyPurring      = Happy,
    ExcitedPlayful    = Laughing,
    CuriousInspecting = Confused,
    StartledScared    = Shocked,
    GrumpyAnnoyed     = Angry,
    SleepyDrowsy      = Relaxed,
    SleepingSnoring   = Sleepy,
    ShyAffectionate   = Loving,
    DizzyConfused     = Dizzy,
    AlertListening    = Happy,
    Exploring         = Winking
};

enum class OverlayMode : uint8_t {
    None = 0,
    BootWake,
    PairingPin,
    FactoryResetCountdown,
    OtaConfirmTap,
    OtaProgress,
    LowBatteryHalt,
    PowerDipToast
};

struct EyeStateSnapshot {
    EmotionId emotion;
    float     gaze_x;          // -1.0 (left) .. +1.0 (right)
    float     gaze_y;          // -1.0 (up)   .. +1.0 (down)
    float     arousal;         // 0.0..1.0 (modulates micro-saccade & blink energy)
    bool      night_dim;       // True in Sleep / dark room -> soft dimmed night LUT
    bool      force_blink;
    uint32_t  blink_seq;       // Increment to trigger a one-shot blink
};

struct OverlayState {
    OverlayMode mode;
    uint8_t     progress_pct;  // 0..100 (OTA or factory reset ring)
    uint8_t     battery_pct;   // 0..100
    bool        charging;
    bool        cam_live;      // Visible red LIVE privacy indicator
    bool        wifi_ok;
    bool        ble_ok;
    char        pin_text[7];   // Only populated during PairingPin
};

struct SensorSnapshot {
    int16_t  tof_mm;           // -1 = out of range / fault
    bool     tof_fault;
    bool     cliff_left;
    bool     cliff_right;
    uint16_t cliff_mv;
    float    vbat_v;
    uint8_t  battery_pct;
    bool     charging;
    bool     charge_suspect;   // Fast +25 mV jump / >= 8.42 V -> pause auto-roam so USB-C cable isn't yanked
    bool     touch_active;
    bool     imu_ok;           // Auto-detected GY-521 MPU6050 on Wire1 (0x68/0x69)
    float    imu_accel_g;      // Total acceleration magnitude in g (~1.00g at rest)
    float    imu_gyro_z_dps;   // Yaw rate in deg/s (bias-compensated)
    float    imu_tilt_deg;     // Tilt angle from upright (0 deg = flat, 180 deg = upside-down)
    bool     imu_flipped;      // Debounced upside-down / tipped-over (>115 deg for 250 ms)
    uint32_t timestamp_ms;
};

struct MotionIntent {
    float    linear;           // -1.0..+1.0
    float    angular;          // -1.0..+1.0
    bool     emergency_brake;
    uint32_t seq_ms;           // Used for 300 ms teleop deadman
};

enum class PetMode : uint8_t {
    Auto = 0,
    Manual,
    Follow,
    Dance,
    Sleep
};

struct VisionSnapshot {
    bool     cam_active;
    bool     luma_valid;       // True only on real processed frames (false during warmup/neutral!)
    uint8_t  ambient_luma;     // 0..255 (dark room < 25 triggers sleep)
    bool     motion_detected;
    float    motion_x;         // -1.0 (left) .. +1.0 (right)
    float    motion_y;         // -1.0 (up)   .. +1.0 (down)
    bool     human_detected;   // YCbCr skin-tone cluster (face/hand, rejects bottles/mugs!)
    float    human_x;          // -1.0 (left) .. +1.0 (right)
    float    human_y;          // -1.0 (up)   .. +1.0 (down)
    uint32_t timestamp_ms;
};

struct AudioSenseSnapshot {
    uint16_t rms;              // Current mic RMS energy
    bool     vad_active;       // Sustained voice activity (>300ms)
    uint32_t clap_seq;         // Increments on double-clap
    uint32_t startle_seq;      // Increments on loud startle transient
    uint32_t beat_seq;         // Increments on music beat onset (Dance mode)
    uint32_t timestamp_ms;
};

struct PetMoodSnapshot {
    PetMode   mode;
    EmotionId emotion;
    float     energy;          // 0.0..1.0
    float     curiosity;       // 0.0..1.0
    float     affection;       // 0.0..1.0
    float     arousal;         // 0.0..1.0
    float     boredom;         // 0.0..1.0
    float     trait_playful;   // 0.0..1.0 long-term NVS trait
    float     trait_cuddly;    // 0.0..1.0 long-term NVS trait
    float     trait_bold;      // 0.0..1.0 long-term NVS trait
};

struct GlobalSharedState {
    SeqLock<NekoConfig>         config;
    SeqLock<EyeStateSnapshot>   eye;
    SeqLock<OverlayState>       overlay;
    SeqLock<SensorSnapshot>     sensors;
    SeqLock<MotionIntent>       motion;
    SeqLock<VisionSnapshot>     vision;
    SeqLock<AudioSenseSnapshot> audio_sense;
    SeqLock<PetMoodSnapshot>    mood;
};

extern GlobalSharedState g_state;

#include "behavior/behavior_brain.h"
#include "config/nvs_store.h"
#include "core/event_queues.h"
#include "drivers/audio_full_duplex.h"
#include "drivers/camera_ov2640.h"
#include "drivers/led_ws2812.h"
#include "drivers/sensors_safety.h"
#include "drivers/voice_commands.h"
#include "net/ota_manager.h"
#include "net/wifi_ble_manager.h"
#include "safety/safety_task.h"

#include <Arduino.h>
#include <atomic>
#include <esp_task_wdt.h>
#include <math.h>
#include <string.h>

namespace {

// =============================================================================
// 1. Pet-Like Motion Primitive Sequencer (Pixar 90 ms Gaze Anticipation!)
// =============================================================================
enum class PrimitiveType : uint8_t {
    None = 0,
    GazeTurn,
    HappyWiggle,
    StartledRecoil,
    GrumpyShake,
    SleepySettle,
    CuriousRoamArc,
    ScanDesk,
    PlayfulZoomie,
    BegAttention,
    ComeToHuman
};

struct ActivePrimitive {
    PrimitiveType type      = PrimitiveType::None;
    uint32_t      start_ms  = 0;
    uint32_t      dur_ms    = 0;
    int8_t        dir       = 1;
    float         speed     = 0.45f;
};

struct ExternalCmd {
    std::atomic<uint8_t>  mode_req{static_cast<uint8_t>(PetMode::Auto)};
    std::atomic<bool>     mode_dirty{false};
    std::atomic<uint8_t>  emo_req{static_cast<uint8_t>(EmotionId::Neutral)};
    std::atomic<uint32_t> emo_dur_ms{0};
    std::atomic<bool>     emo_dirty{false};
    std::atomic<float>    teleop_lin{0.0f};
    std::atomic<float>    teleop_ang{0.0f};
    std::atomic<uint32_t> teleop_ms{0};
    std::atomic<bool>     mem_reset_dirty{false};
};

ExternalCmd       g_ext;
std::atomic<bool> g_wants_autocv{false};
std::atomic<bool> g_stationary_safe{true};

inline float clamp01(float v) {
    if (!isfinite(v)) return 0.5f;
    return (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v);
}

// Asymptotic diminishing returns so traits evolve genuinely over days/weeks (never peg to 1.0 in 5 min!)
inline void evolveTrait(float& trait, float delta) {
    if (!isfinite(trait)) trait = 0.5f;
    const float room = (delta > 0.0f) ? (1.0f - trait) : trait;
    trait = clamp01(trait + delta * (0.25f + 1.50f * room));
}

inline float randJitter(uint32_t& rng, float trait_playful = 0.5f) {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    const float playful_bias = (trait_playful - 0.5f) * 0.06f;
    return 0.94f + playful_bias + 0.12f * (static_cast<float>(rng & 0xFFu) / 255.0f);
}

void behaviorBrainTask(void* /*param*/) {
    esp_task_wdt_add(nullptr);
    TickType_t       last_wake = xTaskGetTickCount();
    const TickType_t period    = pdMS_TO_TICKS(20);  // 50 Hz (20 ms)

    PetMoodSnapshot mood{};
    mood.mode          = PetMode::Auto;
    mood.emotion       = EmotionId::Neutral;
    mood.energy        = 0.85f;
    mood.curiosity     = 0.55f;
    mood.arousal       = 0.30f;
    mood.boredom       = 0.15f;
    uint32_t total_pets  = 0;
    uint32_t total_voice = 0;
    uint32_t total_up_m  = 0;
    {
        // Scope NekoConfig (~432 B) tightly so it does not sit on the task stack forever!
        const NekoConfig init_cfg = g_state.config.read();
        mood.affection            = init_cfg.affection;
        mood.trait_playful        = init_cfg.trait_playful;
        mood.trait_cuddly         = init_cfg.trait_cuddly;
        mood.trait_bold           = init_cfg.trait_bold;
        total_pets                = init_cfg.pet_count;
        total_voice               = init_cfg.voice_cmd_count;
        total_up_m                = init_cfg.uptime_minutes;
    }

    ActivePrimitive prim{};
    uint32_t        rng                = micros() ^ 0x5EED1234u;
    uint32_t        emo_hold_until_ms  = 0;
    bool            emo_hold_active    = false;
    uint32_t        next_roam_ms       = millis() + 4500u;
    uint32_t        next_cam_peek_ms   = millis() + 20000u;  // 2.5 s low-power Auto-mode OV2640 peek every 30 s
    uint32_t        dark_since_ms      = 0;
    uint32_t        last_nvs_save_ms   = millis();
    uint32_t        pending_pet_count  = 0;
    uint32_t        pending_voice_cmds = 0;
    // 3-Stage Multi-Day Bond Tier from persisted NVS history (0=Cautious, 1=Friendly, 2=Devoted)
    auto computeBondTier = [&]() -> uint8_t {
        const uint32_t score = (total_pets + pending_pet_count) * 3u +
                               (total_voice + pending_voice_cmds) * 2u + (total_up_m / 30u);
        return (score >= 60u) ? 2u : ((score >= 15u) ? 1u : 0u);
    };
    uint32_t        last_clap_seq     = 0;
    uint32_t        last_startle_seq  = 0;
    uint32_t        last_beat_seq     = 0;
    uint32_t        last_vad_ms       = 0;
    uint32_t        pairing_until_ms  = 0;
    uint32_t        last_gasp_ms      = 0;
    uint32_t        last_poke_ms      = 0;
    uint32_t        last_motion_ms    = 0;
    uint32_t        grounded_since_ms     = 0;
    uint32_t        last_cliff_ms         = 0;
    uint32_t        cam_auto_off_ms       = 0;
    uint32_t        come_arrived_until_ms = 0;
    uint32_t        last_follow_ms        = 0;
    float           last_follow_tx        = 0.0f;
    float           last_follow_ty        = 0.0f;
    bool            come_acquired         = false;
    bool            cam_owned_by_brain    = false;
    uint8_t         poke_streak       = 0;
    bool            was_charging       = false;
    bool            was_reflex         = false;
    enum class ReflexCause : uint8_t { None = 0, Cliff, Obstacle, StallOrTrap };
    ReflexCause     last_reflex_cause  = ReflexCause::None;
    bool            in_air_lifted      = false;
    bool            is_flipped         = false;
    bool            cuddling           = false;
    bool            is_sleeping        = false;
    bool            slept_from_dark    = false;
    bool            force_mem_flush    = false;

    auto setEmoHold = [&](EmotionId em, uint32_t dur_ms, uint32_t now) {
        mood.emotion      = em;
        emo_hold_until_ms = now + dur_ms;
        emo_hold_active   = true;
    };
    auto emoHoldExpired = [&](uint32_t now) -> bool {
        if (!emo_hold_active) return true;
        if (static_cast<int32_t>(now - emo_hold_until_ms) >= 0) {
            emo_hold_active = false;
            return true;
        }
        return false;
    };

    bool          voice_listening     = false;
    uint8_t       dark_peek_streak    = 0;
    bool          dark_peek_counted   = false;
    uint8_t       last_habit          = 255u;
    bool          prev_moving         = false;
    uint32_t      last_interaction_ms = millis();
    uint32_t      last_event_peek_ms  = 0;
    int16_t       prev_tof_mm         = -1;

    auto clearDarkSleep = [&](uint32_t now) {
        dark_peek_streak = 0u;
        dark_since_ms    = 0u;
        slept_from_dark  = false;
        next_cam_peek_ms = now + 30000u;
    };
    auto cancelVoiceListening = [&]() {
        if (voice_listening || VoiceCommands::isListening()) {
            voice_listening = false;
            VoiceCommands::cancelListening();
        }
    };

    // Bond-aware wake-up greeting smile + chirp
    const uint8_t boot_bond = computeBondTier();
    setEmoHold(boot_bond >= 2u ? EmotionId::Loving : EmotionId::Happy, 2200u, millis());
    AudioFullDuplex::playCue(boot_bond >= 2u ? AudioCueId::HappyPurr : AudioCueId::WakeChirp, 1.0f);

    while (true) {
        const uint32_t           now_ms = millis();
        const SensorSnapshot     sens   = g_state.sensors.read();
        const VisionSnapshot     vis    = g_state.vision.read();
        const AudioSenseSnapshot aud    = g_state.audio_sense.read();

        // 1. Apply external mode / emotion / personality-reset commands (from Web/BLE)
        if (g_ext.mem_reset_dirty.exchange(false)) {
            mood.affection     = 0.50f;
            mood.trait_playful = 0.50f;
            mood.trait_cuddly  = 0.50f;
            mood.trait_bold    = 0.50f;
            total_pets         = 0u;
            total_voice        = 0u;
            pending_pet_count  = 0u;
            pending_voice_cmds = 0u;
            NvsStore::updateLive([](NekoConfig& cfg, void*) {
                cfg.affection       = 0.50f;
                cfg.trait_playful   = 0.50f;
                cfg.trait_cuddly    = 0.50f;
                cfg.trait_bold      = 0.50f;
                cfg.pet_count       = 0u;
                cfg.voice_cmd_count = 0u;
            });
            force_mem_flush = true;
        }
        if (g_ext.mode_dirty.exchange(false)) {
            last_interaction_ms = now_ms;
            cancelVoiceListening();
            mood.mode           = static_cast<PetMode>(g_ext.mode_req.load());
            prim.type           = PrimitiveType::None;
            if (mood.mode == PetMode::Follow && !sens.charging &&
                CameraOv2640::getRequestedMode() == CameraMode::Off) {
                CameraOv2640::setMode(CameraMode::AutoCv);
                cam_owned_by_brain = true;
                cam_auto_off_ms    = 0;
            }
            if (mood.mode == PetMode::Sleep) {
                is_sleeping     = true;
                slept_from_dark = false;
                emo_hold_active = false;
                force_mem_flush = true;
                SafetySensors::setTofSleepMode(true);
                mood.emotion = EmotionId::Sleepy;
                LedBar::setPattern(LedPattern::Breath, 0, 80, 180, 24);
            } else if (is_sleeping) {
                is_sleeping = false;
                clearDarkSleep(now_ms);
                SafetySensors::setTofSleepMode(false);
                setEmoHold(EmotionId::Happy, 2200u, now_ms);
                AudioFullDuplex::playCue(AudioCueId::WakeChirp, randJitter(rng, mood.trait_playful));
                LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 64);
            }
        }
        if (g_ext.emo_dirty.exchange(false)) {
            last_interaction_ms = now_ms;
            // Never let external pet.emo override active Tier-0 safety distress (flipped, lifted, reflex)
            if (!is_flipped && !in_air_lifted && !SafetyTask::isReflexActive()) {
                setEmoHold(static_cast<EmotionId>(g_ext.emo_req.load()), g_ext.emo_dur_ms.load(), now_ms);
            }
        }

        // 2. Integrate 5 Organic Drives at 50 Hz (dt = 0.02s -> per-min / 3000)
        //    - USB-C charging recharges faster (+0.080/min) than unplugged sleep (+0.055/min)
        //    - Active play (Manual/Follow/Dance) reduces boredom instead of increasing it
        //    - Affection decays gently (-0.0008/min ~ 20 hr) toward a bond floor (0.30 * trait_cuddly)
        //    - Traits gently mean-revert toward 0.50 (-0.0015/hr) so personality reflects recent weeks
        constexpr float kPerMinStep = 0.02f / 60.0f;
        const bool active_play = (mood.mode == PetMode::Manual || mood.mode == PetMode::Follow ||
                                  mood.mode == PetMode::Dance);
        if (is_sleeping || sens.charging) {
            mood.energy  = clamp01(mood.energy + (sens.charging ? 0.080f : 0.055f) * kPerMinStep);
            mood.boredom = clamp01(mood.boredom - 0.050f * kPerMinStep);
            mood.arousal = clamp01(mood.arousal * 0.996f);
        } else {
            const bool driving = (prim.type != PrimitiveType::None) || prev_moving;
            mood.energy    = clamp01(mood.energy - (driving ? 0.028f : 0.014f) * kPerMinStep);
            mood.curiosity = clamp01(mood.curiosity + ((mood.energy > 0.35f) ? 0.020f : -0.008f) * kPerMinStep);
            const float bond_floor = 0.30f * mood.trait_cuddly;
            if (mood.affection > bond_floor) {
                mood.affection = clamp01(mood.affection - 0.0008f * kPerMinStep);
            }
            mood.boredom   = clamp01(mood.boredom + (active_play ? -0.040f : 0.025f) * kPerMinStep);
            mood.arousal   = clamp01(mood.arousal + (0.25f - mood.arousal) * 0.0008f);
            // Gentle homeostatic drift toward 0.50 (~0.0015/hr) prevents lifetime saturation
            const float drift = 0.000025f * kPerMinStep;
            mood.trait_playful += (0.5f - mood.trait_playful) * drift;
            mood.trait_cuddly  += (0.5f - mood.trait_cuddly) * drift;
            mood.trait_bold    += (0.5f - mood.trait_bold) * drift;
        }

        // Rising-edge USB-C Charging plug-in -> joyful Happy greeting, save memory, then cozy Relaxed!
        if (sens.charging && !was_charging) {
            cancelVoiceListening();
            prim.type       = PrimitiveType::None;
            is_sleeping     = false;
            clearDarkSleep(now_ms);
            force_mem_flush = true;
            if (mood.mode == PetMode::Sleep) mood.mode = PetMode::Auto;
            SafetySensors::setTofSleepMode(false);
            setEmoHold(EmotionId::Happy, 3200u, now_ms);
            AudioFullDuplex::playCue(AudioCueId::HappyPurr, randJitter(rng));
            LedBar::setPattern(LedPattern::Breath, 0, 255, 160, 62);
        } else if (!sens.charging && was_charging && !is_flipped && !in_air_lifted) {
            is_sleeping = false;
            clearDarkSleep(now_ms);
            if (mood.mode == PetMode::Sleep) mood.mode = PetMode::Auto;
            SafetySensors::setTofSleepMode(false);
            setEmoHold(EmotionId::Happy, 1800u, now_ms);
            AudioFullDuplex::playCue(AudioCueId::WakeChirp, randJitter(rng, mood.trait_playful));
            LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 64);
        }
        was_charging = sens.charging;

        // Precompute safety/power state ONCE before Tier-0/Tier-1 handlers!
        const bool reflex_now  = SafetyTask::isReflexActive();
        const bool low_batt_10 = (sens.vbat_v >= SafetySensors::kNoBatteryPresentVolts && !sens.charging && sens.battery_pct <= 10);
        const bool low_batt_20 = (sens.vbat_v >= SafetySensors::kNoBatteryPresentVolts && !sens.charging && sens.battery_pct <= 20);

        // Auto audio ducking when battery <= 20% (ignoring absent USB-only bench pack), FPV active, or sleeping
        AudioFullDuplex::setDucking(low_batt_20 || vis.cam_active || is_sleeping);

        // Keep unlimited cuddle emotion alive as long as the user's hand rests on the roof
        if (cuddling) {
            emo_hold_until_ms = now_ms + 500u;
            emo_hold_active   = true;
        }

        // 3. Process Tier-0 Safety Events (highest priority emotion & sound reaction)
        SafetyEvent sev{};
        while (EventQueues::recvSafety(sev)) {
            cancelVoiceListening();
            prim.type         = PrimitiveType::None;
            is_sleeping       = false;
            clearDarkSleep(now_ms);
            if (mood.mode == PetMode::Sleep) mood.mode = PetMode::Auto;
            SafetySensors::setTofSleepMode(false);
            mood.arousal      = clamp01(mood.arousal + 0.50f);
            mood.boredom      = clamp01(mood.boredom - 0.40f);

            switch (sev.type) {
                case SafetyEventType::CliffLeft:
                case SafetyEventType::CliffRight:
                case SafetyEventType::CliffBoth:
                    evolveTrait(mood.trait_bold, -0.003f);
                    setEmoHold(EmotionId::Shocked, 1800u, now_ms);
                    last_gasp_ms      = now_ms;
                    last_reflex_cause = ReflexCause::Cliff;
                    AudioFullDuplex::playCue(AudioCueId::StartledGasp, randJitter(rng));
                    LedBar::setPattern(LedPattern::AlertFlash, 255, 110, 20, 88);
                    break;
                case SafetyEventType::ObstacleEmergency:
                    setEmoHold(EmotionId::Embarrassed, 1600u, now_ms);
                    last_gasp_ms      = now_ms;
                    last_reflex_cause = ReflexCause::Obstacle;
                    AudioFullDuplex::playCue(AudioCueId::StartledGasp, randJitter(rng));
                    LedBar::setPattern(LedPattern::AlertFlash, 255, 160, 30, 80);
                    break;
                case SafetyEventType::PickedUp:
                    in_air_lifted     = true;
                    last_reflex_cause = ReflexCause::None;
                    setEmoHold(EmotionId::Shocked, 1600u, now_ms);
                    if ((now_ms - last_gasp_ms) > 500u) {
                        last_gasp_ms = now_ms;
                        AudioFullDuplex::playCue(AudioCueId::StartledGasp, randJitter(rng));
                    }
                    LedBar::setPattern(LedPattern::AlertFlash, 255, 130, 30, 82);
                    break;
                case SafetyEventType::FreeFall:
                    last_reflex_cause = ReflexCause::None;
                    setEmoHold(EmotionId::Shocked, 2400u, now_ms);
                    if ((now_ms - last_gasp_ms) > 400u) {
                        last_gasp_ms = now_ms;
                        AudioFullDuplex::playCue(AudioCueId::StartledGasp, randJitter(rng));
                    }
                    LedBar::setPattern(LedPattern::AlertFlash, 255, 70, 20, 92);
                    break;
                case SafetyEventType::Flipped:
                    is_flipped        = true;
                    last_reflex_cause = ReflexCause::None;
                    cuddling          = false;
                    evolveTrait(mood.trait_bold, -0.005f);
                    setEmoHold(EmotionId::Crying, 3200u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::DizzyWhimper, randJitter(rng));
                    LedBar::setPattern(LedPattern::AlertFlash, 255, 50, 30, 80);
                    break;
                case SafetyEventType::ImpactBump:
                    last_reflex_cause = ReflexCause::None;
                    setEmoHold(EmotionId::Embarrassed, 1800u, now_ms);
                    if ((now_ms - last_gasp_ms) > 400u) {
                        last_gasp_ms = now_ms;
                        AudioFullDuplex::playCue(AudioCueId::StartledGasp, randJitter(rng));
                    }
                    LedBar::setPattern(LedPattern::AlertFlash, 255, 150, 30, 78);
                    break;
                case SafetyEventType::ShakeDetected:
                    last_reflex_cause = ReflexCause::None;
                    setEmoHold(EmotionId::Dizzy, 3200u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::DizzyWhimper, randJitter(rng));
                    LedBar::setPattern(LedPattern::AlertFlash, 255, 90, 30, 84);
                    break;
                case SafetyEventType::LedgeTrap:
                case SafetyEventType::MotorStall:
                    last_reflex_cause = ReflexCause::StallOrTrap;
                    setEmoHold(EmotionId::Dizzy, 2800u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::DizzyWhimper, randJitter(rng));
                    LedBar::setPattern(LedPattern::AlertFlash, 255, 55, 30, 80);
                    break;
                case SafetyEventType::LowBattery20:
                    setEmoHold(EmotionId::Sad, 2800u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::LowBatteryChime, 1.0f);
                    LedBar::setPattern(LedPattern::Breath, 255, 140, 20, 60);
                    break;
                case SafetyEventType::LowBattery10:
                    force_mem_flush = true;
                    cuddling          = false;
                    setEmoHold(EmotionId::Crying, 3200u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::LowBatteryChime, 0.92f);
                    LedBar::setPattern(LedPattern::AlertFlash, 255, 60, 20, 72);
                    break;
                case SafetyEventType::LowBatteryHalt:
                    force_mem_flush = true;
                    break;
                default:
                    break;
            }
        }

        // 4. Process Tier-1 Touch Events (TTP223 roof gestures)
        TouchEvent tev{};
        while (EventQueues::recvTouch(tev)) {
            cancelVoiceListening();
            // Ignore roof pet-touch gestures while upside-down (roof rests directly on desk!)
            if (is_flipped && (tev.type == TouchEventType::Tap || tev.type == TouchEventType::Pet ||
                               tev.type == TouchEventType::CuddleStart || tev.type == TouchEventType::CuddleEnd ||
                               tev.type == TouchEventType::GrumpyPoke)) {
                continue;
            }
            mood.boredom = clamp01(mood.boredom - 0.45f);
            const bool gentle_touch = (tev.type == TouchEventType::Pet || tev.type == TouchEventType::CuddleStart ||
                                       tev.type == TouchEventType::CuddleEnd);
            if (is_sleeping && !gentle_touch && tev.type != TouchEventType::FactoryResetProgress &&
                tev.type != TouchEventType::FactoryResetTrigger) {
                is_sleeping = false;
                if (mood.mode == PetMode::Sleep) mood.mode = PetMode::Auto;
                SafetySensors::setTofSleepMode(false);
            }

            switch (tev.type) {
                case TouchEventType::Tap:
                    if (OtaManager::getOverlayOverride() == OverlayMode::OtaConfirmTap) {
                        OtaManager::confirmByRoofTap();
                        AudioFullDuplex::playCue(AudioCueId::PairingChime, 1.0f);
                        break;
                    }
                    last_interaction_ms = now_ms;
                    clearDarkSleep(now_ms);
                    if (computeBondTier() >= 2u) {
                        setEmoHold(EmotionId::Loving, 2400u, now_ms);
                        AudioFullDuplex::playCue(AudioCueId::HappyPurr, randJitter(rng, mood.trait_playful));
                        LedBar::setPattern(LedPattern::Breath, 0, 255, 200, 74);
                    } else {
                        setEmoHold(EmotionId::Happy, 2200u, now_ms);
                        AudioFullDuplex::playCue(AudioCueId::CuriousWarble, randJitter(rng));
                        LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 72);
                    }
                    break;
                case TouchEventType::OtaConfirmTap:
                    OtaManager::confirmByRoofTap();
                    AudioFullDuplex::playCue(AudioCueId::PairingChime, 1.0f);
                    break;
                case TouchEventType::Pet:
                    last_interaction_ms = now_ms;
                    ++pending_pet_count;
                    poke_streak        = 0;  // Petting forgives any sulking grudge!
                    mood.affection     = clamp01(mood.affection + 0.14f);
                    evolveTrait(mood.trait_cuddly, +0.005f);
                    evolveTrait(mood.trait_playful, -0.001f);
                    mood.arousal       = clamp01(mood.arousal - 0.10f);
                    if (is_sleeping) {
                        setEmoHold(EmotionId::Relaxed, 2500u, now_ms);
                        AudioFullDuplex::playCue(AudioCueId::HappyPurr, randJitter(rng, mood.trait_playful));
                    } else {
                        const float love_thr = 0.84f - 0.24f * mood.trait_cuddly;
                        setEmoHold((mood.affection > love_thr) ? EmotionId::Laughing : EmotionId::Happy, 3200u, now_ms);
                        AudioFullDuplex::playCue(AudioCueId::HappyPurr, randJitter(rng, mood.trait_playful));
                        LedBar::setPattern(LedPattern::Breath, 0, 255, 200, 76);
                        if (!in_air_lifted && !sens.charging) {
                            prim = {PrimitiveType::HappyWiggle, now_ms, 880u, 1, 0.38f + 0.16f * mood.trait_playful};
                        }
                    }
                    break;
                case TouchEventType::CuddleStart:
                    last_interaction_ms = now_ms;
                    ++pending_pet_count;
                    poke_streak       = 0;
                    cuddling          = true;
                    mood.affection    = clamp01(mood.affection + 0.18f);
                    evolveTrait(mood.trait_cuddly, +0.007f);
                    evolveTrait(mood.trait_playful, -0.002f);
                    setEmoHold(is_sleeping ? EmotionId::Relaxed : EmotionId::Loving, 4000u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::AffectionSigh, randJitter(rng, mood.trait_playful));
                    LedBar::setPattern(LedPattern::Breath, 120, 220, 255, 56);
                    break;
                case TouchEventType::CuddleEnd:
                    cuddling = false;
                    if (!is_sleeping) {
                        setEmoHold(EmotionId::Kissy, 1800u, now_ms);
                        AudioFullDuplex::playCue(AudioCueId::AffectionSigh, randJitter(rng, mood.trait_playful));
                    }
                    break;
                case TouchEventType::GrumpyPoke:
                    last_interaction_ms = now_ms;
                    // Escalating annoyance memory (decays after 25s): 1st=Confused, 2nd=Angry, 3rd+=Sad sulk!
                    if ((now_ms - last_poke_ms) > 25000u) poke_streak = 0;
                    last_poke_ms = now_ms;
                    if (poke_streak < 5u) ++poke_streak;
                    mood.affection    = clamp01(mood.affection - 0.10f);
                    evolveTrait(mood.trait_cuddly, -0.005f);
                    evolveTrait(mood.trait_bold, -0.004f);
                    if (poke_streak == 1u) {
                        setEmoHold(EmotionId::Confused, 2200u, now_ms);
                        AudioFullDuplex::playCue(AudioCueId::CuriousWarble, 0.90f);
                    } else if (poke_streak == 2u) {
                        setEmoHold(EmotionId::Angry, 2800u, now_ms);
                        AudioFullDuplex::playCue(AudioCueId::GrumpyGrumble, randJitter(rng));
                        LedBar::setPattern(LedPattern::AlertFlash, 255, 70, 25, 78);
                        if (!in_air_lifted && !sens.charging) {
                            prim = {PrimitiveType::GrumpyShake, now_ms, 640u, 1, 0.58f};
                        }
                    } else {
                        setEmoHold(EmotionId::Sad, 3600u, now_ms);
                        AudioFullDuplex::playCue(AudioCueId::DizzyWhimper, 0.95f);
                        LedBar::setPattern(LedPattern::Breath, 80, 140, 255, 48);
                        if (!in_air_lifted && !sens.charging) {
                            prim = {PrimitiveType::GazeTurn, now_ms, 520u, 1, 0.55f};
                        }
                    }
                    break;
                case TouchEventType::PairingHold: {
                    WifiBleManager::enterPairingMode(180000u);
                    const NekoConfig pcfg = g_state.config.read();
                    OverlayState ov       = g_state.overlay.read();
                    ov.mode               = OverlayMode::PairingPin;
                    strncpy(ov.pin_text, pcfg.setup_pin_plain, sizeof(ov.pin_text) - 1);
                    ov.pin_text[sizeof(ov.pin_text) - 1] = '\0';
                    g_state.overlay.write(ov);
                    pairing_until_ms = now_ms + 180000u;  // 3-min pairing window
                    AudioFullDuplex::playCue(AudioCueId::PairingChime, 1.0f);
                    LedBar::setPattern(LedPattern::PairingPulse, 0, 140, 255, 80);
                    break;
                }
                case TouchEventType::FactoryResetProgress: {
                    OverlayState ov = g_state.overlay.read();
                    ov.mode         = OverlayMode::FactoryResetCountdown;
                    ov.progress_pct = tev.param;
                    g_state.overlay.write(ov);
                    break;
                }
                case TouchEventType::FactoryResetCancel: {
                    OverlayState ov = g_state.overlay.read();
                    if (ov.mode == OverlayMode::FactoryResetCountdown) {
                        ov.mode = OverlayMode::None;
                        g_state.overlay.write(ov);
                    }
                    break;
                }
                case TouchEventType::FactoryResetTrigger: {
                    // Brake motors immediately & unsubscribe TWDT before terminal flash wipe + reboot!
                    g_state.motion.write({0.0f, 0.0f, true, now_ms ? now_ms : 1u});
                    esp_task_wdt_delete(nullptr);
                    AudioFullDuplex::playCue(AudioCueId::ResetBeep, 1.0f);
                    vTaskDelay(pdMS_TO_TICKS(150));
                    NvsStore::factoryReset();
                    WifiBleManager::clearAllBonds();
                    vTaskDelay(pdMS_TO_TICKS(50));
                    ESP.restart();
                    break;
                }
                default:
                    break;
            }
        }

        // Auto-dismiss Pairing PIN overlay after 3 min
        if (pairing_until_ms != 0 && static_cast<int32_t>(now_ms - pairing_until_ms) >= 0) {
            pairing_until_ms = 0;
            OverlayState ov  = g_state.overlay.read();
            if (ov.mode == OverlayMode::PairingPin) {
                ov.mode = OverlayMode::None;
                g_state.overlay.write(ov);
            }
        }

        // 4b. Process Tier-1 Offline Voice Commands (ESP-SR WakeNet "Hi ESP" + MultiNet)
        VoiceEvent vev{};
        while (EventQueues::recvVoice(vev)) {
            if (reflex_now || is_flipped) {
                continue;  // Tier-0 cliff/obstacle/stall/flip safety has absolute priority!
            }
            if (vev.cmd == VoiceCmdId::WakeWord) {
                last_interaction_ms = now_ms;
                is_sleeping         = false;
                clearDarkSleep(now_ms);
                voice_listening     = true;
                if (mood.mode == PetMode::Sleep) mood.mode = PetMode::Auto;
                SafetySensors::setTofSleepMode(false);
                prim.type    = PrimitiveType::None;
                last_vad_ms  = now_ms;
                mood.boredom = clamp01(mood.boredom - 0.30f);
                setEmoHold(EmotionId::Happy, 5800u, now_ms);
                AudioFullDuplex::playCue(AudioCueId::ListeningHmm, randJitter(rng));
                LedBar::setPattern(LedPattern::Solid, 0, 235, 255, 86);
                continue;
            }
            if (vev.cmd == VoiceCmdId::Timeout) {
                if (voice_listening) {
                    voice_listening = false;
                    setEmoHold(EmotionId::Confused, 1400u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::CuriousWarble, 0.92f);
                    LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 58);
                }
                continue;
            }
            voice_listening = false;

            ++pending_voice_cmds;
            last_vad_ms  = now_ms;
            mood.boredom = clamp01(mood.boredom - 0.55f);
            const bool can_move = !in_air_lifted && !sens.charging && !low_batt_10;

            // Respect active Manual teleop (joystick within last 2 s): allow Stop/GoodBoy/BeCool, ignore mode hijacks!
            const uint32_t t_ms           = g_ext.teleop_ms.load();
            const bool     manual_driving = (mood.mode == PetMode::Manual && t_ms != 0u &&
                                             static_cast<int32_t>(now_ms - t_ms) < 2000);
            if (manual_driving && vev.cmd != VoiceCmdId::Stop &&
                vev.cmd != VoiceCmdId::GoodBoy && vev.cmd != VoiceCmdId::BeCool) {
                continue;
            }

            if (vev.cmd == VoiceCmdId::Sleep) {
                if (in_air_lifted) {
                    setEmoHold(EmotionId::Embarrassed, 1600u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::CuriousWarble, 0.92f);
                } else {
                    mood.mode       = PetMode::Sleep;
                    is_sleeping     = true;
                    slept_from_dark = false;
                    prim.type       = PrimitiveType::None;
                    emo_hold_active = false;
                    mood.emotion    = EmotionId::Sleepy;
                    SafetySensors::setTofSleepMode(true);
                    AudioFullDuplex::playCue(AudioCueId::SleepyYawn, randJitter(rng));
                    LedBar::setPattern(LedPattern::Breath, 0, 75, 175, 22);
                    if (can_move) prim = {PrimitiveType::SleepySettle, now_ms, 850u, 1, 0.25f};
                }
                continue;
            }

            is_sleeping     = false;
            slept_from_dark = false;
            if (mood.mode == PetMode::Sleep) mood.mode = PetMode::Auto;
            SafetySensors::setTofSleepMode(false);

            // Protect critical battery (<10%) from high-drain voice stunts & 200 mA camera Follow
            if (low_batt_10 && (vev.cmd == VoiceCmdId::Dance || vev.cmd == VoiceCmdId::Spin ||
                                vev.cmd == VoiceCmdId::Explore || vev.cmd == VoiceCmdId::ComeHere ||
                                vev.cmd == VoiceCmdId::FollowMe)) {
                setEmoHold(EmotionId::Crying, 2600u, now_ms);
                AudioFullDuplex::playCue(AudioCueId::LowBatteryChime, 0.92f);
                LedBar::setPattern(LedPattern::AlertFlash, 255, 60, 20, 72);
                continue;
            }

            switch (vev.cmd) {
                case VoiceCmdId::ComeHere:
                    mood.mode         = PetMode::Auto;
                    evolveTrait(mood.trait_cuddly, +0.004f);
                    evolveTrait(mood.trait_bold, +0.003f);
                    come_acquired     = false;
                    setEmoHold(EmotionId::Happy, 4200u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::ExcitedChirp, randJitter(rng, mood.trait_playful));
                    LedBar::setPattern(LedPattern::Breath, 0, 255, 210, 80);
                    if (CameraOv2640::getRequestedMode() == CameraMode::Off) {
                        CameraOv2640::setMode(CameraMode::AutoCv);
                        cam_owned_by_brain = true;
                    }
                    if (cam_owned_by_brain) cam_auto_off_ms = now_ms + 8000u;
                    if (can_move) prim = {PrimitiveType::ComeToHuman, now_ms, 4200u, 1, 0.34f};
                    break;
                case VoiceCmdId::Dance:
                    mood.mode          = PetMode::Dance;
                    evolveTrait(mood.trait_playful, +0.006f);
                    setEmoHold(EmotionId::Laughing, 3200u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::ExcitedChirp, randJitter(rng, mood.trait_playful));
                    LedBar::setPattern(LedPattern::Chase, 0, 240, 255, 88);
                    if (can_move) prim = {PrimitiveType::HappyWiggle, now_ms, 880u, 1, 0.44f + 0.16f * mood.trait_playful};
                    break;
                case VoiceCmdId::WakeUp:
                    mood.mode = PetMode::Auto;
                    setEmoHold(EmotionId::Happy, 2800u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::WakeChirp, randJitter(rng, mood.trait_playful));
                    LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 72);
                    if (can_move) prim = {PrimitiveType::HappyWiggle, now_ms, 880u, 1, 0.45f};
                    break;
                case VoiceCmdId::Stop:
                    // Stay in Auto with a calm 25 s pause (like EMO/Vector "stay") instead of locking in Manual!
                    mood.mode    = PetMode::Auto;
                    prim.type    = PrimitiveType::None;
                    next_roam_ms = now_ms + 25000u;
                    setEmoHold(EmotionId::Neutral, 2200u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::ListeningHmm, 0.96f);
                    LedBar::setPattern(LedPattern::Breath, 0, 200, 240, 52);
                    break;
                case VoiceCmdId::Spin:
                    mood.mode          = PetMode::Auto;
                    evolveTrait(mood.trait_playful, +0.006f);
                    evolveTrait(mood.trait_bold, +0.004f);
                    setEmoHold(EmotionId::Cool, 2600u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::ExcitedChirp, randJitter(rng, mood.trait_playful));
                    LedBar::setPattern(LedPattern::Chase, 0, 255, 210, 86);
                    if (can_move) prim = {PrimitiveType::PlayfulZoomie, now_ms, 1500u, 1, 0.56f + 0.24f * mood.trait_playful};
                    break;
                case VoiceCmdId::GoodBoy: {
                    poke_streak    = 0;
                    mood.affection = clamp01(mood.affection + 0.14f);
                    evolveTrait(mood.trait_cuddly, +0.007f);
                    evolveTrait(mood.trait_playful, -0.001f);
                    const float kiss_thr = 0.84f - 0.24f * mood.trait_cuddly;
                    setEmoHold((mood.affection > kiss_thr) ? EmotionId::Kissy : EmotionId::Loving, 3200u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::HappyPurr, randJitter(rng, mood.trait_playful));
                    LedBar::setPattern(LedPattern::Breath, 110, 230, 255, 76);
                    if (can_move && mood.mode != PetMode::Manual) prim = {PrimitiveType::HappyWiggle, now_ms, 880u, 1, 0.45f};
                    break;
                }
                case VoiceCmdId::FollowMe:
                    mood.mode = PetMode::Follow;
                    evolveTrait(mood.trait_cuddly, +0.004f);
                    setEmoHold(EmotionId::Happy, 2200u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::CuriousWarble, randJitter(rng, mood.trait_playful));
                    LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 70);
                    if (!sens.charging && !low_batt_10 &&
                        CameraOv2640::getRequestedMode() == CameraMode::Off) {
                        CameraOv2640::setMode(CameraMode::AutoCv);
                        cam_owned_by_brain = true;
                        cam_auto_off_ms    = 0;
                    }
                    break;
                case VoiceCmdId::BeCool:
                    evolveTrait(mood.trait_playful, +0.004f);
                    evolveTrait(mood.trait_bold, +0.005f);
                    setEmoHold(EmotionId::Cool, 3200u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::ExcitedChirp, randJitter(rng, mood.trait_playful));
                    LedBar::setPattern(LedPattern::Chase, 0, 229, 255, 84);
                    if (can_move && mood.mode != PetMode::Manual) prim = {PrimitiveType::HappyWiggle, now_ms, 880u, -1, 0.48f};
                    break;
                case VoiceCmdId::Explore:
                    mood.mode = PetMode::Auto;
                    evolveTrait(mood.trait_bold, +0.006f);
                    setEmoHold(EmotionId::Winking, 2400u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::ExcitedChirp, randJitter(rng, mood.trait_playful));
                    LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 72);
                    if (can_move) prim = {PrimitiveType::ScanDesk, now_ms, 2200u, 1, 0.45f};
                    break;
                default:
                    break;
            }
        }

        // 5. Process Tier-1 Acoustic Events (Startle / Double-Clap / Voice Activity / Beat)
        const bool audio_can_move = !in_air_lifted && !is_flipped && !sens.charging && !sens.charge_suspect &&
                                    !reflex_now && !low_batt_10 && (mood.mode != PetMode::Manual);
        if (aud.startle_seq != last_startle_seq) {
            last_startle_seq = aud.startle_seq;
            // Real Night Mode: never wake from Sleep on ambient night noises (door slam / cough)!
            if (!is_sleeping) {
                cancelVoiceListening();
                mood.arousal    = clamp01(mood.arousal + 0.65f);
                evolveTrait(mood.trait_bold, -0.004f);
                setEmoHold(EmotionId::Shocked, 2000u, now_ms);
                AudioFullDuplex::playCue(AudioCueId::StartledGasp, randJitter(rng, mood.trait_playful));
                LedBar::setPattern(LedPattern::Solid, 220, 250, 255, 92);
                if (audio_can_move) prim = {PrimitiveType::StartledRecoil, now_ms, 520u, 1, 0.72f - 0.22f * mood.trait_bold};
            }
        } else if (aud.clap_seq != last_clap_seq) {
            last_clap_seq = aud.clap_seq;
            if (!is_flipped && !is_sleeping && mood.mode != PetMode::Dance) {
                last_interaction_ms = now_ms;
                cancelVoiceListening();
                mood.arousal        = clamp01(mood.arousal + 0.35f);
                mood.boredom        = clamp01(mood.boredom - 0.50f);
                evolveTrait(mood.trait_playful, +0.005f);
                setEmoHold(EmotionId::Laughing, 3000u, now_ms);
                AudioFullDuplex::playCue(AudioCueId::ExcitedChirp, randJitter(rng));
                LedBar::setPattern(LedPattern::Chase, 0, 229, 255, 84);
                const int8_t d = (vis.motion_detected && vis.motion_x < -0.15f) ? -1 : 1;
                if (audio_can_move) prim = {PrimitiveType::HappyWiggle, now_ms, 880u, d, 0.48f};
            }
        } else if (!is_flipped && !cuddling && aud.vad_active && !is_sleeping && emoHoldExpired(now_ms)) {
            if (!VoiceCommands::isRunning() && (now_ms - last_vad_ms) > 3500u) {
                // Generic VAD chirp runs ONLY when ESP-SR is disabled so echo-gate never cuts off "Hi ESP"!
                last_vad_ms = now_ms;
                setEmoHold(EmotionId::Confused, 2000u, now_ms);
                AudioFullDuplex::playCue(AudioCueId::ListeningHmm, randJitter(rng));
                LedBar::setPattern(LedPattern::Solid, 0, 210, 255, 64);
                if (audio_can_move && vis.motion_detected && fabsf(vis.motion_x) > 0.25f) {
                    prim = {PrimitiveType::GazeTurn, now_ms, 360u,
                            static_cast<int8_t>(vis.motion_x > 0.0f ? 1 : -1), 0.42f};
                }
            } else if (VoiceCommands::isRunning() && (now_ms - last_vad_ms) > 5000u) {
                // Silent eyes-only attention perk while ESP-SR is active (zero speaker output -> zero echo conflict!)
                last_vad_ms  = now_ms;
                mood.arousal = clamp01(mood.arousal + 0.08f);
            }
        }

        // Dance Mode beat-reactive wiggles (respects safety, cuddling & low-batt overrides!)
        if (mood.mode == PetMode::Dance && !cuddling && aud.beat_seq != last_beat_seq) {
            last_beat_seq = aud.beat_seq;
            if (emoHoldExpired(now_ms) && !low_batt_10 && !low_batt_20) {
                static constexpr EmotionId kDanceEmos[3] = {EmotionId::Laughing, EmotionId::Cool, EmotionId::Winking};
                setEmoHold(kDanceEmos[(aud.beat_seq >> 2) % 3u], 2400u, now_ms);
            }
            LedBar::setPattern(LedPattern::Chase, 0, 240, 255, 88);
            if (prim.type == PrimitiveType::None && !in_air_lifted && !sens.charging) {
                const int8_t d = (aud.beat_seq & 1u) ? 1 : -1;
                prim           = {PrimitiveType::GazeTurn, now_ms, 340u, d, 0.50f};
            }
        }

        // 5b. Unconditional OV2640 Auto-Wake/Auto-Off Lifecycle Reconciliation (ZERO 200 mA power leaks!)
        if (low_batt_10 && mood.mode == PetMode::Follow) {
            mood.mode = PetMode::Auto;
        }
        // Periodic low-power Auto-mode peek (2.5 s every 30 s) PLUS event-driven wake on ToF delta (>45 mm)
        // or speech VAD (12 s cooldown), and allowed while charging so overnight USB-C auto-sleeps in the dark!
        const bool tof_wave = (!sens.tof_fault && sens.tof_mm > 0 && prev_tof_mm > 0 &&
                               abs(static_cast<int>(sens.tof_mm) - static_cast<int>(prev_tof_mm)) > 45);
        if (!sens.tof_fault && sens.tof_mm > 0) prev_tof_mm = sens.tof_mm;
        const bool event_wake_cam = (!is_sleeping && !sens.charging && (tof_wave || aud.vad_active) &&
                                     (now_ms - last_event_peek_ms) >= 12000u);
        const bool can_peek = (mood.mode == PetMode::Auto && !low_batt_10 &&
                               (!is_sleeping || slept_from_dark));
        if (can_peek && (static_cast<int32_t>(now_ms - next_cam_peek_ms) >= 0 || event_wake_cam)) {
            if (event_wake_cam) last_event_peek_ms = now_ms;
            next_cam_peek_ms = now_ms + 30000u;
            if (CameraOv2640::getRequestedMode() == CameraMode::Off) {
                CameraOv2640::setMode(CameraMode::AutoCv);
                cam_owned_by_brain = true;
                cam_auto_off_ms    = now_ms + 2500u;
            }
        }
        const bool keep_follow_cv = (mood.mode == PetMode::Follow && !is_sleeping && !low_batt_10 && !sens.charging);
        const bool keep_come_cv   = (cam_auto_off_ms != 0u &&
                                     static_cast<int32_t>(now_ms - cam_auto_off_ms) < 0 &&
                                     mood.mode == PetMode::Auto && !low_batt_10 &&
                                     (!is_sleeping || slept_from_dark));
        g_wants_autocv.store(keep_follow_cv || keep_come_cv);
        if (cam_owned_by_brain && !keep_follow_cv && !keep_come_cv) {
            if (CameraOv2640::getRequestedMode() == CameraMode::AutoCv) {
                CameraOv2640::setMode(CameraMode::Off);
            }
            cam_owned_by_brain = false;
            cam_auto_off_ms    = 0u;
        }

        // Track ambient darkness ONLY on real processed frames (require 2 consecutive dark peeks to kill shadow false-sleeps!)
        if (vis.cam_active && vis.luma_valid) {
            if (vis.ambient_luma < 25) {
                if (dark_since_ms == 0u) dark_since_ms = now_ms;
                if (!dark_peek_counted && (now_ms - dark_since_ms) >= 900u) {
                    dark_peek_counted = true;
                    if (dark_peek_streak < 10u) ++dark_peek_streak;
                }
            } else if (vis.ambient_luma >= 40) {
                dark_since_ms     = 0u;
                dark_peek_streak  = 0u;
                dark_peek_counted = false;
            }
        } else {
            dark_peek_counted = false;
        }

        // 6. Compute MotionIntent & Synchronized Eye Gaze (Pixar 90 ms Anticipation + Picked-Up Look-Down!)
        float out_lin  = 0.0f;
        float out_ang  = 0.0f;
        float gaze_x   = 0.0f;
        float gaze_y   = 0.0f;

        // Post-reflex emotional comedown (Shocked -> Embarrassed/Angry relief; never overwrite Stall/Trap Dizzy!)
        if (was_reflex && !reflex_now && !in_air_lifted) {
            if (last_reflex_cause == ReflexCause::Obstacle) {
                setEmoHold(EmotionId::Embarrassed, 1600u, now_ms);
                LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 60);
            } else if (last_reflex_cause == ReflexCause::Cliff) {
                const bool repeat_cliff = (last_cliff_ms != 0u && (now_ms - last_cliff_ms) < 15000u);
                last_cliff_ms           = now_ms;
                setEmoHold(repeat_cliff ? EmotionId::Angry : EmotionId::Embarrassed, 1700u, now_ms);
                LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 60);
            }
            last_reflex_cause = ReflexCause::None;
        }
        was_reflex = reflex_now;

        // Track upright recovery after upside-down flip (MPU6050)
        if (is_flipped && !sens.imu_flipped) {
            is_flipped = false;
            setEmoHold(EmotionId::Happy, 2200u, now_ms);
            AudioFullDuplex::playCue(AudioCueId::HappyPurr, randJitter(rng));
            LedBar::setPattern(LedPattern::Breath, 0, 255, 190, 72);
        }

        // Debounced put-down detection (200 ms continuous desk contact)
        if (in_air_lifted) {
            if (!sens.cliff_left && !sens.cliff_right) {
                if (grounded_since_ms == 0u) grounded_since_ms = now_ms;
                if ((now_ms - grounded_since_ms) >= 200u) {
                    in_air_lifted     = false;
                    grounded_since_ms = 0u;
                    setEmoHold(EmotionId::Happy, 2200u, now_ms);
                    AudioFullDuplex::playCue(AudioCueId::HappyPurr, randJitter(rng));
                    LedBar::setPattern(LedPattern::Breath, 0, 255, 190, 72);
                }
            } else {
                grounded_since_ms = 0u;
            }
        }

        if (is_flipped) {
            out_lin = 0.0f;
            out_ang = 0.0f;
            gaze_y  = 0.0f;
            if (emoHoldExpired(now_ms)) {
                mood.emotion = EmotionId::Crying;
            }
        } else if (in_air_lifted) {
            gaze_y = cuddling ? 0.0f : 1.0f;
            if (emoHoldExpired(now_ms)) {
                mood.emotion = cuddling ? EmotionId::Relaxed : EmotionId::Embarrassed;
            }
        } else if (reflex_now) {
            gaze_y = 0.75f;
        } else if (sens.charging) {
            // Allow dark-room auto-sleep while plugged in overnight so bright cyan eyes don't glow all night!
            if (!is_sleeping && !cuddling && dark_peek_streak >= 2u) {
                is_sleeping     = true;
                slept_from_dark = true;
                emo_hold_active = false;
                SafetySensors::setTofSleepMode(true);
                mood.emotion    = EmotionId::Sleepy;
                LedBar::setPattern(LedPattern::Breath, 0, 50, 120, 16);
            } else if (is_sleeping && slept_from_dark && vis.cam_active && vis.luma_valid && vis.ambient_luma > 45u) {
                is_sleeping = false;
                clearDarkSleep(now_ms);
                SafetySensors::setTofSleepMode(false);
                setEmoHold(EmotionId::Happy, 1800u, now_ms);
                LedBar::setPattern(LedPattern::Breath, 0, 255, 160, 62);
            }
            if (emoHoldExpired(now_ms) && !cuddling) {
                mood.emotion = is_sleeping ? EmotionId::Sleepy : EmotionId::Relaxed;
            }
        } else if (mood.mode == PetMode::Manual) {
            prim.type           = PrimitiveType::None;  // Never leak stale primitives (keeps NVS saves working!)
            const uint32_t t_ms = g_ext.teleop_ms.load();
            if (t_ms != 0u && static_cast<int32_t>(now_ms - t_ms) <= 300) {
                out_lin = g_ext.teleop_lin.load();
                out_ang = g_ext.teleop_ang.load();
                gaze_x  = out_ang;
                if (emoHoldExpired(now_ms) && !cuddling && (fabsf(out_lin) > 0.05f || fabsf(out_ang) > 0.05f)) {
                    mood.emotion = (fabsf(out_lin) > 0.70f) ? EmotionId::Cool : EmotionId::Neutral;
                }
            } else if (emoHoldExpired(now_ms) && !cuddling) {
                mood.emotion = low_batt_10 ? EmotionId::Crying : (low_batt_20 ? EmotionId::Sad : EmotionId::Neutral);
            }
        } else if (prim.type != PrimitiveType::None) {
            const uint32_t el = now_ms - prim.start_ms;
            if (el >= prim.dur_ms) {
                prim.type = PrimitiveType::None;
            } else {
                switch (prim.type) {
                    case PrimitiveType::GazeTurn:
                        // First 90 ms = pure eye anticipation BEFORE body turns!
                        gaze_x = static_cast<float>(prim.dir) * 0.85f;
                        if (el >= 90u) {
                            out_ang = static_cast<float>(prim.dir) * prim.speed;
                        }
                        break;
                    case PrimitiveType::HappyWiggle: {
                        // 220 ms half-periods so 4WD N20 wheels clear S-curve + 45 ms dead-time cleanly!
                        const uint32_t step = el / 220u;
                        const int8_t   sgn  = (step & 1u) ? -1 : 1;
                        gaze_x              = static_cast<float>(sgn) * 0.55f;
                        out_ang             = (step < 3u) ? (static_cast<float>(sgn) * prim.speed) : 0.0f;
                        out_lin             = (step == 3u) ? 0.38f : 0.0f;
                        break;
                    }
                    case PrimitiveType::StartledRecoil:
                        // In-place flinch (zero blind reverse so rear-blind rover never backs off a desk)
                        gaze_y  = -0.25f;
                        out_lin = 0.0f;
                        out_ang = (el < 380u) ? (static_cast<float>(prim.dir) * (((el / 120u) & 1u) ? -0.45f : 0.45f)) : 0.0f;
                        break;
                    case PrimitiveType::GrumpyShake: {
                        const int8_t sgn = ((el / 210u) & 1u) ? -1 : 1;
                        gaze_x           = static_cast<float>(sgn) * 0.65f;
                        out_ang          = (el < 480u) ? (static_cast<float>(sgn) * prim.speed) : 0.0f;
                        out_lin          = 0.0f;
                        break;
                    }
                    case PrimitiveType::SleepySettle:
                        gaze_y  = 0.45f;
                        out_ang = (el < 400u) ? 0.25f : ((el < 700u) ? -0.20f : 0.0f);
                        break;
                    case PrimitiveType::CuriousRoamArc:
                        gaze_x = static_cast<float>(prim.dir) * 0.55f;
                        if (el >= 90u) {
                            out_lin = prim.speed;
                            out_ang = static_cast<float>(prim.dir) * 0.22f;
                        }
                        break;
                    case PrimitiveType::ScanDesk:
                        // Look left -> turn left -> pause -> look right -> turn right!
                        if (el < 650u) {
                            gaze_x = -0.85f;
                            if (el >= 100u && el < 500u) out_ang = -0.45f;
                        } else if (el < 1150u) {
                            gaze_x = -0.35f;
                        } else if (el < 2000u) {
                            gaze_x = 0.85f;
                            if (el >= 1250u && el < 1850u) out_ang = 0.48f;
                        }
                        break;
                    case PrimitiveType::PlayfulZoomie:
                        gaze_x = static_cast<float>(prim.dir) * 0.80f;
                        if (el < 1050u) out_ang = static_cast<float>(prim.dir) * 0.78f;
                        else if (el < 1450u) out_lin = 0.42f;
                        break;
                    case PrimitiveType::BegAttention:
                        gaze_y = -0.25f;
                        if (el < 440u || (el >= 900u && el < 1340u)) {
                            out_ang = (((el / 220u) & 1u) ? 0.45f : -0.45f);
                        }
                        break;
                    case PrimitiveType::ComeToHuman:
                        // 2-Phase Safe Approach:
                        // Phase 1 (Acquire): wait for OV2640 warmup & pivot slowly to find human (never drive blindly!)
                        // Phase 2 (Approach): steer ONLY on vis.human_detected (no ego-motion poison!),
                        //   stop gently at <= 125 mm ONLY when human is confirmed -> Loving + HappyPurr!
                        if (vis.cam_active && vis.human_detected) {
                            come_acquired = true;
                        }
                        if (!come_acquired) {
                            if (el >= 2800u) {
                                // Human never acquired -> abort cleanly & turn off camera immediately!
                                prim.type = PrimitiveType::None;
                                if (cam_owned_by_brain) cam_auto_off_ms = now_ms;
                                setEmoHold(EmotionId::Confused, 1800u, now_ms);
                                AudioFullDuplex::playCue(AudioCueId::CuriousWarble, 0.92f);
                            } else if (el >= 900u) {
                                // Step-and-pause scan (280 ms pivot -> 360 ms stationary hold) so CV gets 2 clean
                                // zero-ego-motion frames per look without falsely locking onto static objects!
                                const uint32_t scan_phase = (el - 900u) % 640u;
                                gaze_x = static_cast<float>(prim.dir) * 0.70f;
                                if (scan_phase < 280u) {
                                    out_ang = static_cast<float>(prim.dir) * 0.38f;
                                }
                            }
                        } else if (!sens.tof_fault && sens.tof_mm > 0 && sens.tof_mm <= 125) {
                            prim.type = PrimitiveType::None;
                            if (vis.cam_active && vis.human_detected) {
                                come_arrived_until_ms = now_ms + 3000u;
                                setEmoHold(EmotionId::Loving, 2800u, now_ms);
                                AudioFullDuplex::playCue(AudioCueId::HappyPurr, randJitter(rng));
                                LedBar::setPattern(LedPattern::Breath, 100, 235, 255, 76);
                            } else {
                                setEmoHold(EmotionId::Confused, 1400u, now_ms);
                                AudioFullDuplex::playCue(AudioCueId::CuriousWarble, 0.92f);
                            }
                        } else if (vis.cam_active && vis.human_detected) {
                            const float sx = vis.human_x;
                            gaze_x         = sx;
                            gaze_y         = vis.human_y * 0.35f;
                            out_ang        = sx * 0.55f;
                            out_lin        = (fabsf(sx) < 0.45f) ? (prim.speed * (1.0f - 0.5f * fabsf(sx))) : 0.0f;
                        }
                        break;
                    default:
                        break;
                }
            }
        } else if (is_sleeping || mood.mode == PetMode::Sleep) {
            // Explicit Sleep handler: restores Sleepy after sleeping pet/cuddle & auto-wakes on light return or full rest!
            const bool light_returned = slept_from_dark && (dark_since_ms == 0u);
            if (mood.mode == PetMode::Sleep && !is_sleeping) {
                mood.mode = PetMode::Auto;
            } else if (mood.mode == PetMode::Auto && (light_returned || (mood.energy >= 0.85f && dark_since_ms == 0u))) {
                is_sleeping     = false;
                slept_from_dark = false;
                SafetySensors::setTofSleepMode(false);
                setEmoHold(EmotionId::Happy, 2200u, now_ms);
                AudioFullDuplex::playCue(AudioCueId::WakeChirp, randJitter(rng));
                LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 64);
            } else if (emoHoldExpired(now_ms)) {
                mood.emotion = EmotionId::Sleepy;
            }
        } else if (mood.mode == PetMode::Dance) {
            if (emoHoldExpired(now_ms) && !cuddling) {
                if (low_batt_10) mood.emotion = EmotionId::Crying;
                else if (low_batt_20) mood.emotion = EmotionId::Sad;
                else if (mood.emotion != EmotionId::Laughing && mood.emotion != EmotionId::Cool &&
                         mood.emotion != EmotionId::Winking) {
                    mood.emotion = EmotionId::Happy;
                }
            }
        } else if (mood.mode == PetMode::Follow) {
            // Smooth Human Follow: 400 ms target-loss hold, pivot-first heading alignment,
            // tof_mm < 0 (open space >1.2m) = clear to advance, tof_fault = safe stop, <100mm = gentle backup!
            if (vis.cam_active && vis.human_detected) {
                last_follow_tx = vis.human_x;
                last_follow_ty = vis.human_y;
                last_follow_ms = now_ms;
            }
            const bool has_target = (last_follow_ms != 0u && (now_ms - last_follow_ms) <= 400u);
            if (vis.cam_active && has_target) {
                const float decay = (now_ms - last_follow_ms > 150u) ? 0.65f : 1.0f;
                const float tx    = last_follow_tx * decay;
                const float ty    = last_follow_ty * decay;
                gaze_x  = tx;
                gaze_y  = ty;
                out_ang = tx * 0.55f;
                const bool clear_ahead = !sens.tof_fault && (sens.tof_mm < 0 || sens.tof_mm > 135);
                if (clear_ahead && fabsf(tx) < 0.45f) {
                    out_lin = 0.28f * (1.0f - fabsf(tx));
                }
                // Never blindly reverse when a person approaches closer than 100 mm (no rear cliff sensors);
                // hold position and keep facing the person instead.
                if (emoHoldExpired(now_ms) && !cuddling) {
                    mood.emotion = EmotionId::Happy;
                }
            } else if (emoHoldExpired(now_ms) && !cuddling) {
                mood.emotion = low_batt_10 ? EmotionId::Crying : (low_batt_20 ? EmotionId::Sad : EmotionId::Neutral);
            }
        } else if (mood.mode == PetMode::Auto) {
            // Only approach an object at 95..340 mm when OV2640 actually sees a human face/hand
            // (with 3 s post-ComeToHuman cooldown & wide 95..160 mm deadband to prevent oscillation!)
            const bool past_come_cd = (come_arrived_until_ms == 0u ||
                                       static_cast<int32_t>(now_ms - come_arrived_until_ms) >= 0);
            if (!is_sleeping && !cuddling && past_come_cd && vis.cam_active && vis.human_detected &&
                !sens.tof_fault && sens.tof_mm >= 95 && sens.tof_mm <= 340) {
                if (emoHoldExpired(now_ms)) {
                    mood.emotion = EmotionId::Happy;
                }
                gaze_x = vis.human_x;
                gaze_y = (sens.tof_mm < 160) ? 0.25f : 0.0f;
                if (sens.tof_mm > 160) {
                    out_lin = 0.26f;
                }
            } else if (!is_sleeping && !cuddling && vis.cam_active && vis.motion_detected &&
                       (now_ms - last_motion_ms) > 4000u && emoHoldExpired(now_ms)) {
                // User waved or walked past -> cheeky wink greeting + turn toward them!
                last_motion_ms = now_ms;
                gaze_x         = vis.motion_x;
                gaze_y         = vis.motion_y;
                setEmoHold(EmotionId::Winking, 1600u, now_ms);
                AudioFullDuplex::playCue(AudioCueId::CuriousWarble, randJitter(rng));
                if (fabsf(vis.motion_x) > 0.22f && !low_batt_10) {
                    prim = {PrimitiveType::GazeTurn, now_ms, 380u,
                            static_cast<int8_t>(vis.motion_x > 0.0f ? 1 : -1), 0.42f};
                }
            } else {
                // Tier-2 Autonomous Pet Life (Auto-Sleep + Low-Batt Sad/Crying + 16-Expression Natural Habits)
                const bool dark_sleep   = (dark_peek_streak >= 2u && mood.arousal < 0.35f);
                const bool should_sleep = (mood.energy < 0.16f) || dark_sleep;
                if (!is_sleeping && should_sleep) {
                    is_sleeping     = true;
                    slept_from_dark = dark_sleep;
                    emo_hold_active = false;
                    force_mem_flush = true;
                    mood.emotion    = EmotionId::Sleepy;
                    SafetySensors::setTofSleepMode(true);
                    AudioFullDuplex::playCue(AudioCueId::SleepyYawn, randJitter(rng, mood.trait_playful));
                    LedBar::setPattern(LedPattern::Breath, 0, 70, 170, 22);
                    prim = {PrimitiveType::SleepySettle, now_ms, 850u, 1, 0.25f};
                } else if (!is_sleeping && !cuddling && emoHoldExpired(now_ms)) {
                    if (low_batt_10) {
                        mood.emotion = EmotionId::Crying;
                    } else if (low_batt_20) {
                        mood.emotion = EmotionId::Sad;
                    } else if (mood.energy < 0.28f) {
                        mood.emotion = EmotionId::Relaxed;
                    } else if (static_cast<int32_t>(now_ms - next_roam_ms) >= 0) {
                        // Fast USB-C cable-yank guard: if voltage just jumped, stay quiet & stationary!
                        const bool focus_quiet = ((now_ms - last_interaction_ms) > 300000u);
                        if (sens.charge_suspect) {
                            setEmoHold(EmotionId::Relaxed, 2000u, now_ms);
                            next_roam_ms = now_ms + 4000u;
                        } else {
                        rng ^= rng << 13;
                        rng ^= rng >> 17;
                        rng ^= rng << 5;
                        const int8_t d = ((rng & 1u) ? 1 : -1);
                        uint32_t hab_dur_ms = 0u;
                        if (mood.boredom > 0.65f) {
                            // In Focus/Quiet desk posture (>5 min unattended), beg gently with eyes only (no motor buzz!)
                            mood.boredom = clamp01(mood.boredom - 0.35f);
                            setEmoHold((mood.trait_cuddly > 0.65f) ? EmotionId::Loving : EmotionId::Sad, 2400u, now_ms);
                            LedBar::setPattern(LedPattern::Breath, 0, 160, 255, focus_quiet ? 36 : 56);
                            if (!focus_quiet) {
                                AudioFullDuplex::playCue(AudioCueId::AffectionSigh, randJitter(rng, mood.trait_playful));
                                prim       = {PrimitiveType::BegAttention, now_ms, 1800u, d, 0.35f};
                                hab_dur_ms = 1800u;
                            } else {
                                hab_dur_ms = 2400u;
                            }
                        } else if (mood.curiosity > 0.30f) {
                            // Trait-Weighted Autonomous Personality Selection (calm focus bias when unattended >5 min)
                            const float w_scan   = (last_habit == 0u) ? 0.0f : ((focus_quiet ? 0.3f : 0.8f) + 1.4f * mood.trait_bold);
                            const float w_zoomie = (last_habit == 1u || mood.energy <= 0.45f || focus_quiet) ? 0.0f : (0.6f + 1.6f * mood.trait_playful);
                            const float w_wink   = (last_habit == 2u) ? 0.0f : (0.7f + 1.5f * mood.trait_cuddly);
                            const float w_roam   = (last_habit == 3u) ? 0.0f : ((focus_quiet ? 0.3f : 0.7f) + 1.3f * mood.trait_bold);
                            const float w_relax  = (last_habit == 4u || mood.energy >= 0.55f) ? 0.0f : (0.6f + 1.4f * (1.0f - mood.energy));
                            const float w_quiet  = (last_habit == 5u) ? 0.0f : (focus_quiet ? 2.8f : 0.9f);
                            const float ws[6]    = {w_scan, w_zoomie, w_wink, w_roam, w_relax, w_quiet};
                            const float w_total  = w_scan + w_zoomie + w_wink + w_roam + w_relax + w_quiet;
                            float       pick     = (static_cast<float>((rng >> 4) & 0x3FFu) / 1024.0f) * w_total;
                            uint8_t     habit    = 5u;
                            for (uint8_t hi = 0; hi < 6u; ++hi) {
                                if (pick < ws[hi]) { habit = hi; break; }
                                pick -= ws[hi];
                            }
                            last_habit = habit;
                            if (habit == 0u) {
                                mood.curiosity = clamp01(mood.curiosity - 0.12f);
                                evolveTrait(mood.trait_bold, +0.0005f);
                                setEmoHold(EmotionId::Neutral, 2400u, now_ms);
                                AudioFullDuplex::playCue(AudioCueId::CuriousWarble, randJitter(rng, mood.trait_playful));
                                LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 68);
                                prim       = {PrimitiveType::ScanDesk, now_ms, 2200u, d, 0.45f};
                                hab_dur_ms = 2200u;
                            } else if (habit == 1u) {
                                setEmoHold(EmotionId::Cool, 2200u, now_ms);
                                AudioFullDuplex::playCue(AudioCueId::ExcitedChirp, randJitter(rng, mood.trait_playful));
                                LedBar::setPattern(LedPattern::Chase, 0, 255, 200, 82);
                                prim       = {PrimitiveType::PlayfulZoomie, now_ms, 1600u, d, 0.56f + 0.24f * mood.trait_playful};
                                hab_dur_ms = 1600u;
                            } else if (habit == 2u) {
                                setEmoHold(EmotionId::Winking, 2000u, now_ms);
                                AudioFullDuplex::playCue(AudioCueId::HappyPurr, randJitter(rng, mood.trait_playful));
                                LedBar::setPattern(LedPattern::Breath, 0, 255, 190, 70);
                                prim       = {PrimitiveType::HappyWiggle, now_ms, 880u, d, 0.38f + 0.16f * mood.trait_playful};
                                hab_dur_ms = 880u;
                            } else if (habit == 3u) {
                                mood.curiosity = clamp01(mood.curiosity - 0.10f);
                                evolveTrait(mood.trait_bold, +0.0005f);
                                setEmoHold(EmotionId::Happy, 2000u, now_ms);
                                AudioFullDuplex::playCue(AudioCueId::ExcitedChirp, randJitter(rng, mood.trait_playful));
                                LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 62);
                                prim       = {PrimitiveType::CuriousRoamArc, now_ms, 1100u, d, 0.30f + 0.18f * mood.trait_bold};
                                hab_dur_ms = 1100u;
                            } else if (habit == 4u) {
                                setEmoHold(EmotionId::Relaxed, 2200u, now_ms);
                                AudioFullDuplex::playCue(AudioCueId::SleepyYawn, randJitter(rng, mood.trait_playful));
                                LedBar::setPattern(LedPattern::Breath, 0, 150, 210, 48);
                                prim       = {PrimitiveType::SleepySettle, now_ms, 850u, d, 0.25f};
                                hab_dur_ms = 850u;
                            } else {
                                // Quiet stationary pet moment (eyes + gentle breath LED, zero wheel noise!)
                                setEmoHold(EmotionId::Relaxed, 2200u, now_ms);
                                LedBar::setPattern(LedPattern::Breath, 0, 190, 235, 44);
                                hab_dur_ms = 2200u;
                            }
                        }
                        // Natural pet cadence: 14-28 s when active, stretches to 120-240 s in Focus/Quiet work posture!
                        const float    pace_scale = 1.30f - 0.50f * mood.trait_playful;
                        const uint32_t base_gap   = focus_quiet ? (120000u + (rng % 120000u)) : (14000u + (rng % 14000u));
                        const uint32_t gap_ms     = static_cast<uint32_t>(base_gap * pace_scale);
                        next_roam_ms              = now_ms + hab_dur_ms + gap_ms;
                        }
                    } else {
                        // Keep Neutral as lively idle baseline (enables natural glances, blinks & turn-gaze!)
                        mood.emotion = EmotionId::Neutral;
                    }
                }
            }
        }

        // Pause wheels during ESP-SR MultiNet listening window so N20 gear noise never drowns out commands!
        if (VoiceCommands::isListening() && mood.mode != PetMode::Manual) {
            out_lin = 0.0f;
            out_ang = 0.0f;
        }

        // 7. Publish synchronized MotionIntent, EyeStateSnapshot, and PetMoodSnapshot
        MotionIntent mi{};
        mi.linear          = out_lin;
        mi.angular         = out_ang;
        mi.emergency_brake = false;
        mi.seq_ms          = (now_ms == 0u) ? 1u : now_ms;
        g_state.motion.write(mi);

        EyeStateSnapshot es = g_state.eye.read();
        es.emotion          = mood.emotion;
        es.gaze_x           = gaze_x;
        es.gaze_y           = gaze_y;
        es.arousal          = mood.arousal;
        es.night_dim        = is_sleeping;
        g_state.eye.write(es);

        g_state.mood.write(mood);

        // Sync live battery/charging into HUD
        OverlayState ov = g_state.overlay.read();
        if (ov.battery_pct != sens.battery_pct || ov.charging != sens.charging) {
            ov.battery_pct = sens.battery_pct;
            ov.charging    = sens.charging;
            g_state.overlay.write(ov);
        }

        // Rate-limited persistent pet memory save (staged in RAM via updateLive; flushed to flash by 8 KB loopTask!)
        // Flush every 3 min if interactions occurred, or every 15 min for uptime, or immediately on Sleep/Charge/LowBatt!
        prev_moving = (fabsf(out_lin) > 0.05f || fabsf(out_ang) > 0.05f);
        const bool stationary_safe = (prim.type == PrimitiveType::None) &&
                                     (out_lin == 0.0f) && (out_ang == 0.0f) &&
                                     !SafetyTask::isReflexActive();
        g_stationary_safe.store(stationary_safe, std::memory_order_relaxed);
        const bool interaction_due = stationary_safe && ((pending_pet_count + pending_voice_cmds) > 0u) &&
                                     ((now_ms - last_nvs_save_ms) >= 180000u);
        const bool periodic_due    = stationary_safe && ((now_ms - last_nvs_save_ms) >= 900000u);
        if (force_mem_flush || interaction_due || periodic_due) {
            const uint32_t elapsed_min = (now_ms - last_nvs_save_ms) / 60000u;
            struct MemSaveCtx {
                float    affection;
                float    trait_playful;
                float    trait_cuddly;
                float    trait_bold;
                uint32_t pets;
                uint32_t voice_cmds;
                uint32_t add_min;
            } save_ctx{mood.affection, mood.trait_playful, mood.trait_cuddly, mood.trait_bold,
                       pending_pet_count, pending_voice_cmds, elapsed_min};
            auto mut = [](NekoConfig& c, void* p) {
                const auto* m     = static_cast<const MemSaveCtx*>(p);
                c.affection       = m->affection;
                c.trait_playful   = m->trait_playful;
                c.trait_cuddly    = m->trait_cuddly;
                c.trait_bold      = m->trait_bold;
                c.pet_count      += m->pets;
                c.voice_cmd_count += m->voice_cmds;
                c.uptime_minutes += m->add_min;
            };
            if (NvsStore::updateLive(mut, &save_ctx)) {
                if (force_mem_flush) NvsStore::requestImmediateFlush();
                total_pets        += pending_pet_count;
                total_voice       += pending_voice_cmds;
                total_up_m        += elapsed_min;
                last_nvs_save_ms  += elapsed_min * 60000u;
                pending_pet_count  = 0;
                pending_voice_cmds = 0;
                force_mem_flush    = false;
            }
        }

        esp_task_wdt_reset();
        vTaskDelayUntil(&last_wake, period);
    }
}

}  // namespace

namespace BehaviorBrain {

bool start() {
    const BaseType_t ok = xTaskCreatePinnedToCore(
        behaviorBrainTask, "BehaviorBrain", 6144, nullptr, 5, nullptr, 1);
    return ok == pdPASS;
}

void setMode(PetMode mode) {
    g_ext.mode_req.store(static_cast<uint8_t>(mode));
    g_ext.mode_dirty.store(true);
}

void triggerEmotion(EmotionId emo, uint32_t duration_ms) {
    g_ext.emo_req.store(static_cast<uint8_t>(emo));
    g_ext.emo_dur_ms.store(duration_ms);
    g_ext.emo_dirty.store(true);
}

void setTeleopVelocity(float linear, float angular, uint32_t now_ms) {
    g_ext.teleop_lin.store(linear);
    g_ext.teleop_ang.store(angular);
    g_ext.teleop_ms.store(now_ms == 0u ? 1u : now_ms);
}

void resetPersonality() {
    g_ext.mem_reset_dirty.store(true);
}

bool wantsAutoCv() {
    return g_wants_autocv.load();
}

bool isStationarySafe() {
    return g_stationary_safe.load(std::memory_order_relaxed);
}

}  // namespace BehaviorBrain

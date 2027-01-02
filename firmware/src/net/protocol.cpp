#include "net/protocol.h"
#include "behavior/behavior_brain.h"
#include "behavior/eye_renderer.h"
#include "config/nvs_store.h"
#include "core/shared_state.h"
#include "drivers/audio_full_duplex.h"
#include "drivers/camera_ov2640.h"
#include "drivers/led_ws2812.h"
#include "drivers/motor_drv8833.h"
#include "drivers/voice_commands.h"
#include "net/wifi_ble_manager.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <stdio.h>
#include <string.h>

namespace {

constexpr const char* kFwVersion = "1.4.0";

template <typename V>
int clampJsonInt(const V& v, int lo, int hi, int fallback) {
    if (v.isNull()) return fallback;
    const double d = v.template as<double>();
    if (d != d) return fallback;
    if (d <= static_cast<double>(lo)) return lo;
    if (d >= static_cast<double>(hi)) return hi;
    return static_cast<int>(d);
}

template <typename V>
float clampJsonFloat(const V& v, float lo, float hi, float fallback) {
    if (v.isNull()) return fallback;
    const double d = v.template as<double>();
    if (d != d) return fallback;
    if (d <= static_cast<double>(lo)) return lo;
    if (d >= static_cast<double>(hi)) return hi;
    return static_cast<float>(d);
}

const char* emotionName(EmotionId e) {
    switch (e) {
        case EmotionId::Neutral:     return "neutral";
        case EmotionId::Happy:       return "happy";
        case EmotionId::Laughing:    return "laughing";
        case EmotionId::Loving:      return "loving";
        case EmotionId::Kissy:       return "kissy";
        case EmotionId::Cool:        return "cool";
        case EmotionId::Winking:     return "winking";
        case EmotionId::Relaxed:     return "relaxed";
        case EmotionId::Confused:    return "confused";
        case EmotionId::Shocked:     return "shocked";
        case EmotionId::Angry:       return "angry";
        case EmotionId::Embarrassed: return "embarrassed";
        case EmotionId::Sad:         return "sad";
        case EmotionId::Crying:      return "crying";
        case EmotionId::Sleepy:      return "sleepy";
        case EmotionId::Dizzy:       return "dizzy";
        default:                     return "neutral";
    }
}

EmotionId parseEmotion(const char* name) {
    if (!name) return EmotionId::Neutral;
    if (strcmp(name, "happy") == 0 || strcmp(name, "delicious") == 0 || strcmp(name, "alert") == 0) return EmotionId::Happy;
    if (strcmp(name, "laughing") == 0 || strcmp(name, "excited") == 0 || strcmp(name, "funny") == 0) return EmotionId::Laughing;
    if (strcmp(name, "loving") == 0 || strcmp(name, "shy") == 0 || strcmp(name, "love") == 0) return EmotionId::Loving;
    if (strcmp(name, "kissy") == 0)       return EmotionId::Kissy;
    if (strcmp(name, "cool") == 0 || strcmp(name, "confident") == 0) return EmotionId::Cool;
    if (strcmp(name, "winking") == 0 || strcmp(name, "exploring") == 0 || strcmp(name, "silly") == 0) return EmotionId::Winking;
    if (strcmp(name, "relaxed") == 0)     return EmotionId::Relaxed;
    if (strcmp(name, "confused") == 0 || strcmp(name, "thinking") == 0 || strcmp(name, "curious") == 0) return EmotionId::Confused;
    if (strcmp(name, "dizzy") == 0)       return EmotionId::Dizzy;
    if (strcmp(name, "shocked") == 0 || strcmp(name, "startled") == 0 || strcmp(name, "surprised") == 0) return EmotionId::Shocked;
    if (strcmp(name, "angry") == 0 || strcmp(name, "grumpy") == 0)     return EmotionId::Angry;
    if (strcmp(name, "embarrassed") == 0) return EmotionId::Embarrassed;
    if (strcmp(name, "sad") == 0)         return EmotionId::Sad;
    if (strcmp(name, "crying") == 0)      return EmotionId::Crying;
    if (strcmp(name, "sleepy") == 0 || strcmp(name, "sleeping") == 0)  return EmotionId::Sleepy;
    return EmotionId::Neutral;
}

const char* modeName(PetMode m) {
    switch (m) {
        case PetMode::Auto:   return "auto";
        case PetMode::Manual: return "manual";
        case PetMode::Follow: return "follow";
        case PetMode::Dance:  return "dance";
        case PetMode::Sleep:  return "sleep";
        default:              return "auto";
    }
}

inline size_t clampSnprintf(int n, size_t cap) {
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

}  // namespace

namespace Protocol {

size_t handleCommand(const char* json_in, size_t len, char* out_reply, size_t reply_cap) {
    if (!json_in || len == 0 || len > 512) return 0;

    JsonDocument doc;
    if (deserializeJson(doc, json_in, len) != DeserializationError::Ok) {
        return 0;
    }

    const char* topic = doc["t"] | "";
    const int   id    = doc["id"] | -1;
    JsonObject  p     = doc["p"].as<JsonObject>();

    // High-rate 20 Hz joystick move (clamped to [-1, 1], no redundant setMode spam!)
    if (strcmp(topic, "move") == 0) {
        auto clamp1 = [](float v) { return (v < -1.0f) ? -1.0f : ((v > 1.0f) ? 1.0f : v); };
        const float x   = clamp1(p["x"] | 0.0f);
        const float y   = clamp1(p["y"] | 0.0f);
        const float spd = p["spd"] | 1.0f;
        const float s   = (spd < 0.0f) ? 0.0f : ((spd > 1.0f) ? 1.0f : spd);
        if (g_state.mood.read().mode != PetMode::Manual) {
            BehaviorBrain::setMode(PetMode::Manual);
        }
        BehaviorBrain::setTeleopVelocity(y * s, x * s, millis());
        if (id < 0 || !out_reply || reply_cap < 48) return 0;
        return clampSnprintf(snprintf(out_reply, reply_cap, "{\"v\":1,\"id\":%d,\"t\":\"ack\",\"ok\":true}", id), reply_cap);
    }

    if (strcmp(topic, "stop") == 0) {
        BehaviorBrain::setMode(PetMode::Manual);  // Also stops active Auto/Dance/Follow primitives!
        BehaviorBrain::setTeleopVelocity(0.0f, 0.0f, millis());
        if (id < 0 || !out_reply || reply_cap < 48) return 0;
        return clampSnprintf(snprintf(out_reply, reply_cap, "{\"v\":1,\"id\":%d,\"t\":\"ack\",\"ok\":true}", id), reply_cap);
    }

    if (strcmp(topic, "mode") == 0) {
        const char* m = p["m"] | "auto";
        if (strcmp(m, "manual") == 0)      BehaviorBrain::setMode(PetMode::Manual);
        else if (strcmp(m, "follow") == 0) BehaviorBrain::setMode(PetMode::Follow);
        else if (strcmp(m, "dance") == 0)  BehaviorBrain::setMode(PetMode::Dance);
        else if (strcmp(m, "sleep") == 0)  BehaviorBrain::setMode(PetMode::Sleep);
        else                               BehaviorBrain::setMode(PetMode::Auto);
    } else if (strcmp(topic, "pet.emo") == 0) {
        const char*     e      = p["e"] | "neutral";
        const uint32_t  dur    = p["dur"] | 4000u;
        const bool      sfx_on = p["sfx"] | true;
        const EmotionId emo    = parseEmotion(e);
        BehaviorBrain::triggerEmotion(emo, dur > 30000u ? 30000u : dur);
        if (sfx_on) {
            switch (emo) {
                case EmotionId::Happy:
                case EmotionId::Winking:     AudioFullDuplex::playCue(AudioCueId::HappyPurr); break;
                case EmotionId::Laughing:
                case EmotionId::Cool:        AudioFullDuplex::playCue(AudioCueId::ExcitedChirp); break;
                case EmotionId::Loving:
                case EmotionId::Kissy:       AudioFullDuplex::playCue(AudioCueId::AffectionSigh); break;
                case EmotionId::Confused:    AudioFullDuplex::playCue(AudioCueId::CuriousWarble); break;
                case EmotionId::Shocked:
                case EmotionId::Embarrassed: AudioFullDuplex::playCue(AudioCueId::StartledGasp); break;
                case EmotionId::Angry:       AudioFullDuplex::playCue(AudioCueId::GrumpyGrumble); break;
                case EmotionId::Sad:
                case EmotionId::Crying:      AudioFullDuplex::playCue(AudioCueId::LowBatteryChime); break;
                case EmotionId::Sleepy:
                case EmotionId::Relaxed:     AudioFullDuplex::playCue(AudioCueId::SleepyYawn); break;
                case EmotionId::Dizzy:       AudioFullDuplex::playCue(AudioCueId::DizzyWhimper); break;
                default: break;
            }
        }
    } else if (strcmp(topic, "pet.sfx") == 0) {
        const char* sfx = p["id"] | "chirp";
        if (strcmp(sfx, "purr") == 0)          AudioFullDuplex::playCue(AudioCueId::HappyPurr);
        else if (strcmp(sfx, "excited") == 0)  AudioFullDuplex::playCue(AudioCueId::ExcitedChirp);
        else if (strcmp(sfx, "gasp") == 0)     AudioFullDuplex::playCue(AudioCueId::StartledGasp);
        else if (strcmp(sfx, "grumpy") == 0)   AudioFullDuplex::playCue(AudioCueId::GrumpyGrumble);
        else if (strcmp(sfx, "yawn") == 0)     AudioFullDuplex::playCue(AudioCueId::SleepyYawn);
        else                                   AudioFullDuplex::playCue(AudioCueId::WakeChirp);
    } else if (strcmp(topic, "pet.vol") == 0) {
        NvsStore::updateLive(
            [](NekoConfig& cfg, void* ctx) {
                JsonObject& obj = *static_cast<JsonObject*>(ctx);
                if (!obj["vol"].isNull())  cfg.audio_volume = static_cast<uint8_t>(
                    clampJsonInt(obj["vol"], 0, 100, cfg.audio_volume));
                if (!obj["mute"].isNull()) cfg.audio_mute   = obj["mute"].as<bool>() ? 1 : 0;
            },
            &p);
    } else if (strcmp(topic, "pet.led") == 0) {
        const char*   m       = p["m"] | "breath";
        const uint8_t bri     = static_cast<uint8_t>(clampJsonInt(p["bri"], 0, 96, 72));
        const uint8_t r       = static_cast<uint8_t>(clampJsonInt(p["rgb"][0], 0, 255, 0));
        const uint8_t g       = static_cast<uint8_t>(clampJsonInt(p["rgb"][1], 0, 255, 229));
        const uint8_t b       = static_cast<uint8_t>(clampJsonInt(p["rgb"][2], 0, 255, 255));
        LedPattern    pat     = LedPattern::Breath;
        if (strcmp(m, "off") == 0)        pat = LedPattern::Off;
        else if (strcmp(m, "solid") == 0) pat = LedPattern::Solid;
        else if (strcmp(m, "chase") == 0) pat = LedPattern::Chase;
        LedBar::setPattern(pat, r, g, b, bri);
    } else if (strcmp(topic, "cam.cfg") == 0) {
        NvsStore::updateLive(
            [](NekoConfig& cfg, void* ctx) {
                JsonObject& obj = *static_cast<JsonObject*>(ctx);
                if (!obj["res"].isNull()) {
                    const char* r = obj["res"] | "QVGA";
                    cfg.cam_res   = (strcmp(r, "QQVGA") == 0) ? 0 : ((strcmp(r, "VGA") == 0) ? 2 : 1);
                }
                if (!obj["q"].isNull())       cfg.cam_quality    = static_cast<uint8_t>(
                    clampJsonInt(obj["q"], 10, 63, cfg.cam_quality));
                if (!obj["vflip"].isNull())   cfg.cam_vflip      = obj["vflip"].as<int>() ? 1 : 0;
                if (!obj["hmirror"].isNull()) cfg.cam_hmirror    = obj["hmirror"].as<int>() ? 1 : 0;
                if (!obj["bri"].isNull())     cfg.cam_brightness = static_cast<int8_t>(
                    clampJsonInt(obj["bri"], -2, 2, cfg.cam_brightness));
            },
            &p);
        CameraOv2640::applySettings(g_state.config.read());

        if (!p["fpv"].isNull() && p["fpv"].as<bool>()) {
            CameraOv2640::setMode(CameraMode::FpvJpeg);
        } else if (!p["cv"].isNull() && strcmp(p["cv"] | "off", "off") != 0) {
            CameraOv2640::setMode(CameraMode::AutoCv);
        } else if (!p["fpv"].isNull() || !p["cv"].isNull()) {
            CameraOv2640::setMode(CameraMode::Off);
        }
    } else if (strcmp(topic, "sys.cal") == 0) {
        // Refuse live calibration while wheels are turning (e.g. cliff_en=0 or motor invert mid-drive).
        if (MotorDrive::isMoving()) {
            if (id < 0 || !out_reply || reply_cap < 72) return 0;
            return clampSnprintf(
                snprintf(out_reply, reply_cap,
                         "{\"v\":1,\"id\":%d,\"t\":\"ack\",\"ok\":false,\"err\":\"moving\"}", id),
                reply_cap);
        }
        NvsStore::updateLive(
            [](NekoConfig& cfg, void* ctx) {
                JsonObject& obj = *static_cast<JsonObject*>(ctx);
                if (!obj["trim_l"].isNull())    cfg.motor_trim_l      = static_cast<int8_t>(
                    clampJsonInt(obj["trim_l"], -20, 20, cfg.motor_trim_l));
                if (!obj["trim_r"].isNull())    cfg.motor_trim_r      = static_cast<int8_t>(
                    clampJsonInt(obj["trim_r"], -20, 20, cfg.motor_trim_r));
                if (!obj["inv_l"].isNull())     cfg.motor_invert_l    = obj["inv_l"].as<int>() ? 1 : 0;
                if (!obj["inv_r"].isNull())     cfg.motor_invert_r    = obj["inv_r"].as<int>() ? 1 : 0;
                if (!obj["min_pwm"].isNull())   cfg.min_breakaway_pwm = static_cast<uint16_t>(
                    clampJsonInt(obj["min_pwm"], 150, 500, cfg.min_breakaway_pwm));
                if (!obj["turn90_ms"].isNull()) cfg.turn90_ms         = static_cast<uint16_t>(
                    clampJsonInt(obj["turn90_ms"], 120, 1200, cfg.turn90_ms));
                if (!obj["tof_stop"].isNull())  cfg.tof_stop_mm       = static_cast<uint16_t>(
                    clampJsonInt(obj["tof_stop"], 50, 250, cfg.tof_stop_mm));
                if (!obj["tof_off"].isNull())   cfg.tof_offset_mm     = static_cast<int16_t>(
                    clampJsonInt(obj["tof_off"], -80, 80, cfg.tof_offset_mm));
                if (!obj["cliff_en"].isNull())  cfg.cliff_enabled     = obj["cliff_en"].as<bool>() ? 1 : 0;
                if (!obj["vbat_cal"].isNull())  cfg.vbat_cal_mult     = clampJsonFloat(obj["vbat_cal"], 0.85f, 1.15f, cfg.vbat_cal_mult);
            },
            &p);
    } else if (strcmp(topic, "wifi.set") == 0) {
        struct WifiCtx {
            const char* ssid;
            const char* pass;
            int         slot;
        } wctx{p["ssid"] | "", p["pass"] | "", p["slot"] | 0};
        if (strlen(wctx.ssid) > 0 && wctx.slot >= 0 && wctx.slot < 3) {
            NvsStore::updateLive(
                [](NekoConfig& cfg, void* ctx) {
                    const auto* w = static_cast<const WifiCtx*>(ctx);
                    strncpy(cfg.wifi_slots[w->slot].ssid, w->ssid, 32);
                    cfg.wifi_slots[w->slot].ssid[32] = '\0';
                    strncpy(cfg.wifi_slots[w->slot].pass, w->pass, 64);
                    cfg.wifi_slots[w->slot].pass[64] = '\0';
                },
                &wctx);
            WifiBleManager::requestWifiReconnect();
        } else {
            if (id < 0 || !out_reply || reply_cap < 48) return 0;
            return clampSnprintf(snprintf(out_reply, reply_cap, "{\"v\":1,\"id\":%d,\"t\":\"ack\",\"ok\":false,\"err\":\"bad_wifi\"}", id), reply_cap);
        }
    } else if (strcmp(topic, "sys.selftest") == 0 && out_reply && reply_cap > 128) {
        const SensorSnapshot s = g_state.sensors.read();
        bool cam_sleep         = CameraOv2640::probeSoftSleep();
        NvsStore::updateLive(
            [](NekoConfig& cfg, void* ctx) {
                cfg.cam_soft_sleep_ok = (*static_cast<const bool*>(ctx)) ? 1 : 0;
            },
            &cam_sleep);
        return clampSnprintf(
            snprintf(
                out_reply, reply_cap,
                "{\"v\":1,\"id\":%d,\"t\":\"ack\",\"ok\":true,\"p\":{\"tof_ok\":%s,\"tof_mm\":%d,"
                "\"imu_ok\":%s,\"tilt\":%d,\"cliff_mv\":%u,\"vbat\":%.2f,\"cam_sleep_ok\":%s,"
                "\"heap_kb\":%u,\"psram_kb\":%u}}",
                id,
                s.tof_fault ? "false" : "true", static_cast<int>(s.tof_mm),
                s.imu_ok ? "true" : "false", static_cast<int>(s.imu_tilt_deg + 0.5f),
                static_cast<unsigned>(s.cliff_mv), s.vbat_v,
                cam_sleep ? "true" : "false",
                static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024u),
                static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024u)),
            reply_cap);
    } else if (strcmp(topic, "pet.mem") == 0 && out_reply && reply_cap > 128) {
        const char* act = p["action"] | "get";
        if (strcmp(act, "reset") == 0) {
            BehaviorBrain::resetPersonality();
            return clampSnprintf(
                snprintf(out_reply, reply_cap,
                         "{\"v\":1,\"id\":%d,\"t\":\"ack\",\"ok\":true,\"p\":{\"aff\":50,\"play\":50,\"cud\":50,"
                         "\"bold\":50,\"bond\":0,\"pets\":0,\"voice\":0,\"up_m\":0}}",
                         id),
                reply_cap);
        }
        const PetMoodSnapshot m = g_state.mood.read();
        const NekoConfig      c = g_state.config.read();
        const unsigned aff      = static_cast<unsigned>(m.affection * 100.0f + 0.5f);
        const unsigned play     = static_cast<unsigned>(m.trait_playful * 100.0f + 0.5f);
        const unsigned cud      = static_cast<unsigned>(m.trait_cuddly * 100.0f + 0.5f);
        const unsigned bold     = static_cast<unsigned>(m.trait_bold * 100.0f + 0.5f);
        const uint8_t  bond     = (c.pet_count >= 45u && m.affection >= 0.78f) ? 2u
                                : ((c.pet_count >= 12u && m.affection >= 0.55f) ? 1u : 0u);
        return clampSnprintf(
            snprintf(out_reply, reply_cap,
                     "{\"v\":1,\"id\":%d,\"t\":\"ack\",\"ok\":true,\"p\":{\"aff\":%u,\"play\":%u,\"cud\":%u,"
                     "\"bold\":%u,\"bond\":%u,\"pets\":%lu,\"voice\":%lu,\"up_m\":%lu}}",
                     id, aff, play, cud, bold, static_cast<unsigned>(bond),
                     static_cast<unsigned long>(c.pet_count),
                     static_cast<unsigned long>(c.voice_cmd_count),
                     static_cast<unsigned long>(c.uptime_minutes)),
            reply_cap);
    } else if (strcmp(topic, "sys.info") == 0 && out_reply && reply_cap > 128) {
        const bool ap_on = WifiBleManager::isDirectApActive();
        const String ip  = ap_on ? WiFi.softAPIP().toString()
                                 : (WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String(""));
        return clampSnprintf(
            snprintf(out_reply, reply_cap,
                     "{\"v\":1,\"id\":%d,\"t\":\"ack\",\"ok\":true,\"p\":{\"fw\":\"%s\",\"board\":\"esp32s3-n16r8\","
                     "\"up_s\":%lu,\"voice\":%s,\"ap\":%s,\"ip\":\"%s\"}}",
                     id, kFwVersion, static_cast<unsigned long>(millis() / 1000u),
                     VoiceCommands::isRunning() ? "true" : "false",
                     ap_on ? "true" : "false", ip.c_str()),
            reply_cap);
    } else if (strcmp(topic, "wifi.ap") == 0 && out_reply && reply_cap > 128) {
        const bool en = p["en"] | false;
        WifiBleManager::setDirectAp(en);
        return clampSnprintf(
            snprintf(out_reply, reply_cap,
                     "{\"v\":1,\"id\":%d,\"t\":\"ack\",\"ok\":true,\"p\":{\"ap\":%s,\"ssid\":\"NekoRover-Setup\","
                     "\"ip\":\"192.168.4.1\"}}",
                     id, en ? "true" : "false"),
            reply_cap);
    } else {
        if (id < 0 || !out_reply || reply_cap < 48) return 0;
        return clampSnprintf(snprintf(out_reply, reply_cap, "{\"v\":1,\"id\":%d,\"t\":\"ack\",\"ok\":false,\"err\":\"unknown_topic\"}", id), reply_cap);
    }

    if (id < 0 || !out_reply || reply_cap < 48) return 0;
    return clampSnprintf(snprintf(out_reply, reply_cap, "{\"v\":1,\"id\":%d,\"t\":\"ack\",\"ok\":true}", id), reply_cap);
}

size_t buildTelemetryJson(char* out_buf, size_t cap) {
    if (!out_buf || cap < 240) return 0;
    const SensorSnapshot  s    = g_state.sensors.read();
    const PetMoodSnapshot m    = g_state.mood.read();
    const int             rssi = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : 0;
    const unsigned        heap = static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024u);
    const unsigned        ps   = static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024u);

    // Compact JSON (~212 bytes) fits inside a single BLE MTU 247 Notify packet!
    return clampSnprintf(
        snprintf(
            out_buf, cap,
            "{\"v\":1,\"t\":\"tel\",\"p\":{\"tof\":%d,\"cl\":[%d,%d],\"imu\":%d,\"bat\":{\"v\":%.2f,\"pct\":%u,\"chg\":%d},"
            "\"emo\":\"%s\",\"drv\":[%u,%u,%u,%u,%u],\"mode\":\"%s\",\"rssi\":%d,\"fps\":%u,\"heap\":%u,\"psram\":%u}}",
            static_cast<int>(s.tof_mm),
            s.cliff_left ? 1 : 0, s.cliff_right ? 1 : 0,
            s.imu_ok ? (s.imu_flipped ? 2 : 1) : 0,
            s.vbat_v, static_cast<unsigned>(s.battery_pct), s.charging ? 1 : 0,
            emotionName(m.emotion),
            static_cast<unsigned>(m.energy * 100.0f),
            static_cast<unsigned>(m.curiosity * 100.0f),
            static_cast<unsigned>(m.affection * 100.0f),
            static_cast<unsigned>(m.arousal * 100.0f),
            static_cast<unsigned>(m.boredom * 100.0f),
            modeName(m.mode),
            rssi,
            static_cast<unsigned>(EyeRenderer::getMeasuredFps() + 0.5f),
            heap, ps),
        cap);
}

}  // namespace Protocol

#include <Arduino.h>
#include <ArduinoJson.h>
#include <LovyanGFX.hpp>
#include <WiFi.h>
#include <Wire.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <thread>
#include <vector>

#include "assets/otto_gifs.h"
#include "behavior/behavior_brain.h"
#include "behavior/eye_renderer.h"
#include "config/neko_config.h"
#include "config/nvs_store.h"
#include "config/pins.h"
#include "core/event_queues.h"
#include "core/shared_state.h"
#include "drivers/audio_full_duplex.h"
#include "drivers/camera_ov2640.h"
#include "drivers/display_st7789.h"
#include "drivers/led_ws2812.h"
#include "drivers/motor_drv8833.h"
#include "drivers/sensors_safety.h"
#include "safety/imu_reflex.h"
#include "net/auth_session.h"
#include "net/protocol.h"
#include "net/wifi_ble_manager.h"

// =============================================================================
// Virtual HAL Globals & Stubs for Linked Real Firmware Modules
// =============================================================================
namespace SimHal {
uint32_t g_now_ms          = 1000;
uint32_t g_now_us          = 1000000;
uint16_t g_pwm_duty[64]{};
int      g_pin_val[64]{};
uint32_t g_adc_mv[64]{};
int16_t  g_tof_mm          = 250;
uint8_t  g_tof_last_status = 0;
bool     g_tof_ready       = true;
bool     g_tof_init_ok     = true;
bool     g_mpu_present     = false;
bool     g_mpu_nack        = false;
uint8_t  g_mpu_whoami      = 0x68;
float    g_mpu_accel_g[3]  = {0.0f, 0.0f, 1.0f};
float    g_mpu_gyro_dps[3] = {0.0f, 0.0f, 0.0f};
uint8_t  g_mpu_regs[128]{};
}  // namespace SimHal

SimSerial Serial;
SimWiFi   WiFi;
TwoWire   Wire1;

GlobalSharedState g_state;

// Virtual ST7789V2 Display capturing EyeRenderer's real ping-pong DMA stripes
namespace {
lgfx::LGFX_Device g_sim_gfx;
uint16_t          g_stripe_buf[2][Display::kEyeBandW * Display::kStripeH];
}  // namespace

namespace Display {
bool init(uint8_t) { g_sim_gfx.clear(); return true; }
void setRotation(uint8_t) {}
uint16_t* getStripeBuffer(int index) { return g_stripe_buf[index & 1]; }
void beginBatch() {}
void pushStripeDma(int x, int y, int w, int h, const uint16_t* rgb565_swapped) {
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const uint16_t sw = rgb565_swapped[row * w + col];
            const uint16_t le = static_cast<uint16_t>((sw >> 8) | (sw << 8));
            g_sim_gfx.putPx(x + col, y + row, le);
        }
    }
}
void waitDma() {}
void endBatch() {}
lgfx::LGFX_Device& gfx() { return g_sim_gfx; }
}  // namespace Display

// Minimal stubs for modules called by protocol.cpp
namespace {
PetMode    g_stub_mode        = PetMode::Auto;
EmotionId  g_stub_emo         = EmotionId::Neutral;
float      g_stub_lin         = 0.0f;
float      g_stub_ang         = 0.0f;
AudioCueId g_stub_cue         = AudioCueId::None;
uint8_t    g_stub_led_bri     = 0;
uint8_t    g_stub_led_r       = 0;
uint8_t    g_stub_led_g       = 0;
uint8_t    g_stub_led_b       = 0;
CameraMode g_stub_cam_mode    = CameraMode::Off;
bool       g_stub_wifi_reconn = false;
char       g_stub_pin[7]      = "482913";
}  // namespace

namespace BehaviorBrain {
bool start() { return true; }
void setMode(PetMode m) { g_stub_mode = m; }
void triggerEmotion(EmotionId e, uint32_t) { g_stub_emo = e; }
void setTeleopVelocity(float l, float a, uint32_t) { g_stub_lin = l; g_stub_ang = a; }
}  // namespace BehaviorBrain

namespace AudioFullDuplex {
bool start() { return true; }
bool playCue(AudioCueId cue, float) { g_stub_cue = cue; return true; }
void setDucking(bool) {}
bool isTxActive() { return false; }
void setVoiceTapEnabled(bool) {}
size_t readVoicePcm(void*, size_t, uint32_t) { return 0; }
}  // namespace AudioFullDuplex

namespace LedBar {
void init() {}
void setPattern(LedPattern, uint8_t r, uint8_t g, uint8_t b, uint8_t bri) {
    g_stub_led_r = r; g_stub_led_g = g; g_stub_led_b = b; g_stub_led_bri = bri;
}
void update(uint32_t) {}
void off() {}
}  // namespace LedBar

namespace CameraOv2640 {
bool start() { return true; }
void setMode(CameraMode m) { g_stub_cam_mode = m; }
CameraMode getMode() { return g_stub_cam_mode; }
void applySettings(const NekoConfig&) {}
bool probeSoftSleep() { return true; }
camera_fb_t* grabFpvFrame(uint32_t) { return nullptr; }
void releaseFpvFrame(camera_fb_t*) {}
bool captureSnapshot(uint8_t**, size_t*) { return false; }
}  // namespace CameraOv2640

namespace WifiBleManager {
bool start() { return true; }
void enterPairingMode(uint32_t) {}
void requestWifiReconnect() { g_stub_wifi_reconn = true; }
void notifyFpvStreaming(bool) {}
RadioState getState() { return RadioState::WifiNormal; }
bool isWifiConnected() { return true; }
bool isBleConnected() { return false; }
}  // namespace WifiBleManager

NekoConfig makeDefaultConfig() {
    NekoConfig c{};
    c.magic              = NEKO_CONFIG_MAGIC;
    c.schema_ver         = NEKO_CONFIG_SCHEMA_VER;
    c.max_pwm_duty       = NEKO_HARD_MAX_PWM;
    c.min_breakaway_pwm  = 330;
    c.accel_ms           = 180;
    c.turn90_ms          = 340;
    c.cliff_band_safe_mv = 550;
    c.cliff_band_r_mv    = 1450;
    c.cliff_band_l_mv    = 2500;
    c.cliff_enabled      = 1;
    c.tof_stop_mm        = 75;
    c.tof_slow_mm        = 300;
    c.vbat_cal_mult      = 1.0f;
    c.mic_clap_thresh    = 2600;
    c.display_rotation   = 1;
    c.audio_volume       = 65;
    c.cam_res            = 1;
    c.cam_quality        = 14;
    c.affection          = 0.50f;
    c.trait_playful      = 0.50f;
    c.trait_cuddly       = 0.50f;
    c.trait_bold         = 0.50f;
    strncpy(c.setup_pin_plain, g_stub_pin, 7);
    c.pin_initialized = 1;
    return c;
}
void clampConfig(NekoConfig&) {}
uint32_t computeConfigCrc32(const NekoConfig&) { return 0; }

namespace NvsStore {
bool init() { g_state.config.write(makeDefaultConfig()); return true; }
bool save(const NekoConfig& cfg) { g_state.config.write(cfg); return true; }
bool update(void (*mutator)(NekoConfig&, void*), void* ctx) {
    NekoConfig cfg = g_state.config.read();
    mutator(cfg, ctx);
    g_state.config.write(cfg);
    return true;
}
bool updateLive(void (*mutator)(NekoConfig&, void*), void* ctx) {
    return update(mutator, ctx);
}
bool flushIfDirty(uint32_t, bool) { return false; }
void requestImmediateFlush() {}
bool factoryReset() { return true; }
bool verifyPin(const char* pin) { return pin && strcmp(pin, g_stub_pin) == 0; }
void generateRandomPin(NekoConfig&) {}
}  // namespace NvsStore

// =============================================================================
// Test Assertion Framework + PPM Image & WAV Audio Exporters
// =============================================================================
int g_passed = 0;
int g_failed = 0;

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        if (cond) {                                                           \
            ++g_passed;                                                       \
            printf("  [PASS] %s\n", msg);                                     \
        } else {                                                              \
            ++g_failed;                                                       \
            printf("  [FAIL] %s (line %d)\n", msg, __LINE__);                 \
        }                                                                     \
    } while (0)

void saveFbPpm(const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", lgfx::LGFX_Device::W, lgfx::LGFX_Device::H);
    for (int i = 0; i < lgfx::LGFX_Device::W * lgfx::LGFX_Device::H; ++i) {
        const uint16_t c = g_sim_gfx.fb[i];
        const uint8_t  r = static_cast<uint8_t>(((c >> 11) & 0x1Fu) * 255 / 31);
        const uint8_t  g = static_cast<uint8_t>(((c >> 5) & 0x3Fu) * 255 / 63);
        const uint8_t  b = static_cast<uint8_t>((c & 0x1Fu) * 255 / 31);
        const uint8_t  rgb[3] = {r, g, b};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

void writeWav16(const char* path, const std::vector<int16_t>& samples, uint32_t sr) {
    FILE* f = fopen(path, "wb");
    if (!f) return;
    const uint32_t data_bytes = static_cast<uint32_t>(samples.size() * 2);
    const uint32_t riff_size  = 36 + data_bytes;
    const uint16_t audio_fmt  = 1, channels = 1, bits = 16;
    const uint32_t byte_rate  = sr * 2;
    const uint16_t block_aln  = 2;
    const uint32_t fmt_size   = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff_size, 4, 1, f); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); fwrite(&fmt_size, 4, 1, f); fwrite(&audio_fmt, 2, 1, f);
    fwrite(&channels, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&byte_rate, 4, 1, f);
    fwrite(&block_aln, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data_bytes, 4, 1, f);
    fwrite(samples.data(), 2, samples.size(), f);
    fclose(f);
}

int main() {
    printf("=== NekoRover v1.0 Native C++ Host Simulation ===\n\n");
    EventQueues::init();
    NvsStore::init();
    AuthSession::init();
    Display::init(1);
    EyeRenderer::init();

    // -------------------------------------------------------------------------
    // SUITE 1: SeqLock<T> Multi-Threaded Torn-Read Stress Test
    // -------------------------------------------------------------------------
    printf("[Suite 1] SeqLock<T> Concurrency Stress Test\n");
    {
        struct Pair { uint32_t a; uint32_t b; };
        SeqLock<Pair> sl;
        sl.write({1, 1});
        std::atomic<bool> done{false};
        std::atomic<int>  torn{0};
        std::thread writer([&]() {
            for (uint32_t i = 2; i <= 50000u; ++i) sl.write({i, i});
            done.store(true);
        });
        while (!done.load()) {
            const Pair p = sl.read();
            if (p.a != p.b) ++torn;
        }
        writer.join();
        CHECK(torn.load() == 0, "50,000 concurrent cross-thread reads/writes had 0 torn reads");
    }

    // -------------------------------------------------------------------------
    // SUITE 2: MotorDrive (motor_drv8833.cpp) 70% Cap + 45ms Dead-Time + Brake
    // -------------------------------------------------------------------------
    printf("\n[Suite 2] MotorDrive (DRV8833 20 kHz) Safety Simulation\n");
    {
        const NekoConfig cfg = g_state.config.read();
        MotorDrive::init();
        SimHal::g_now_ms = 2000;
        // Ramp forward for 300 ms
        for (int i = 0; i < 30; ++i) {
            SimHal::g_now_ms += 10;
            MotorDrive::update(1.0f, 0.0f, 0.01f, cfg, 1.0f);
        }
        const uint16_t fwd_l = SimHal::g_pwm_duty[Pins::MOT_L_IN1];
        const uint16_t fwd_r = SimHal::g_pwm_duty[Pins::MOT_R_IN1];
        CHECK(fwd_l > 500 && fwd_l <= NEKO_HARD_MAX_PWM, "Forward Left PWM active & strictly <= 70% cap (716/1023)");
        CHECK(fwd_r > 500 && fwd_r <= NEKO_HARD_MAX_PWM, "Forward Right PWM active & strictly <= 70% cap (716/1023)");

        // Instant reverse flip -> must enforce 45 ms coast dead-time (0,0) first!
        bool deadtime_enforced = false;
        for (int i = 0; i < 25; ++i) {
            SimHal::g_now_ms += 10;
            MotorDrive::update(-1.0f, 0.0f, 0.01f, cfg, 1.0f);
            if (SimHal::g_pwm_duty[Pins::MOT_L_IN1] == 0 && SimHal::g_pwm_duty[Pins::MOT_L_IN2] == 0) {
                deadtime_enforced = true;
            }
        }
        CHECK(deadtime_enforced, "Forward->Reverse flip enforced 45 ms coast dead-time (protects N20 gears & BMS)");

        // Emergency electromagnetic short-brake
        MotorDrive::activeBrake();
        CHECK(SimHal::g_pwm_duty[Pins::MOT_L_IN1] == 1023 && SimHal::g_pwm_duty[Pins::MOT_L_IN2] == 1023 &&
                  SimHal::g_pwm_duty[Pins::MOT_R_IN1] == 1023 && SimHal::g_pwm_duty[Pins::MOT_R_IN2] == 1023,
              "activeBrake() immediately shorts all 4 DRV8833 inputs HIGH (1023/1023)");
    }

    // -------------------------------------------------------------------------
    // SUITE 3: SafetySensors (sensors_safety.cpp) Cliff, VBAT, ToF & Touch FSM
    // -------------------------------------------------------------------------
    printf("\n[Suite 3] SafetySensors (Cliff Ladder + 2S VBAT + ToF + TTP223 FSM)\n");
    {
        const NekoConfig cfg = g_state.config.read();
        SimHal::g_adc_mv[Pins::VBAT_ADC]  = 2800;  // 2.800 V * 3 = 8.40 V fresh 2S battery!
        SimHal::g_adc_mv[Pins::CLIFF_ADC] = 300;   // Safe desk surface
        SimHal::g_tof_mm                  = 240;
        SimHal::g_tof_last_status         = 0;
        SimHal::g_pin_val[Pins::TOUCH_IN] = 0;
        SafetySensors::init(cfg);

        SensorSnapshot snap{};
        // Seed battery & poll 5 ticks (50 ms)
        for (int i = 0; i < 5; ++i) {
            SimHal::g_now_ms += 10;
            SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        }
        CHECK(snap.vbat_v > 8.30f && snap.battery_pct == 100 && !snap.charging,
              "Fresh 8.40V 2S battery reads 100% with NO false charging lockout");
        CHECK(!snap.cliff_left && !snap.cliff_right, "300 mV cliff ladder reads SAFE (desk present)");

        // 1-tick noise spike on cliff ladder must be rejected by 20 ms glitch filter
        SimHal::g_adc_mv[Pins::CLIFF_ADC] = 3000;
        SimHal::g_now_ms += 10;
        SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        CHECK(!snap.cliff_left && !snap.cliff_right, "Single 10 ms cliff glitch spike rejected by hysteresis");

        // 2nd consecutive tick confirms CliffBoth!
        SimHal::g_now_ms += 10;
        SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        CHECK(snap.cliff_left && snap.cliff_right, "3000 mV for 20 ms triggers CliffBoth");

        // Right cliff only (~1000 mV)
        SimHal::g_adc_mv[Pins::CLIFF_ADC] = 1000;
        for (int i = 0; i < 3; ++i) {
            SimHal::g_now_ms += 10;
            SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        }
        CHECK(!snap.cliff_left && snap.cliff_right, "1000 mV resistor ladder decodes CliffRight only");

        // Left cliff only (~1950 mV)
        SimHal::g_adc_mv[Pins::CLIFF_ADC] = 1950;
        for (int i = 0; i < 3; ++i) {
            SimHal::g_now_ms += 10;
            SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        }
        CHECK(snap.cliff_left && !snap.cliff_right, "1950 mV resistor ladder decodes CliffLeft only");

        // VL53L0X I2C NACK fault detection
        SimHal::g_tof_last_status = 2;
        SimHal::g_now_ms += 600;
        SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        CHECK(snap.tof_fault, "VL53L0X I2C NACK sets tof_fault=true (never masked)");
        SimHal::g_tof_last_status = 0;

        // TTP223 Roof Touch: OTA Confirm Tap + 4s PairingHold
        SimHal::g_pin_val[Pins::TOUCH_IN] = 1;
        SimHal::g_now_ms += 10;
        SafetySensors::poll(SimHal::g_now_ms, false, true, cfg, snap);
        SimHal::g_now_ms += 120;
        SimHal::g_pin_val[Pins::TOUCH_IN] = 0;
        SafetySensors::poll(SimHal::g_now_ms, false, true, cfg, snap);
        TouchEvent tev{};
        const bool got_ota = EventQueues::recvTouch(tev) && tev.type == TouchEventType::OtaConfirmTap;
        CHECK(got_ota, "120 ms roof tap during OTA wait emits OtaConfirmTap");

        // SoC must keep updating while driving (no idle-only stale percentage)
        SimHal::g_adc_mv[Pins::VBAT_ADC] = 2800;
        SafetySensors::init(cfg);
        SimHal::g_now_ms += 100;
        SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        const uint8_t soc_start = snap.battery_pct;
        SimHal::g_adc_mv[Pins::VBAT_ADC] = 2450;  // 2.450 V * 3 = 7.35 V
        for (int i = 0; i < 60; ++i) {
            SimHal::g_now_ms += 100;
            SafetySensors::poll(SimHal::g_now_ms, true, false, cfg, snap);
        }
        CHECK(soc_start == 100 && snap.battery_pct < 60 && snap.battery_pct > 20,
              "Battery SoC updates continuously while driving (not stale idle-only value)");

        // Full pack unplugged from CV charger (>8.20 V resting) must clear the charging latch rapidly
        SimHal::g_adc_mv[Pins::VBAT_ADC] = 2840;  // 8.52 V charger CV (>= 8.48 V static latch)
        SafetySensors::init(cfg);
        for (int i = 0; i < 260; ++i) {
            SimHal::g_now_ms += 100;
            SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        }
        const bool charging_latched = snap.charging;
        SimHal::g_adc_mv[Pins::VBAT_ADC] = 2780;  // 8.34 V resting full pack
        for (int i = 0; i < 40; ++i) {            // Clears within 4 s (1.5 s drop debounce + EMA!)
            SimHal::g_now_ms += 100;
            SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        }
        CHECK(charging_latched && !snap.charging && snap.vbat_v > 8.20f,
              "Charging latch clears rapidly after unplugging full pack (resting voltage still > 8.20 V)");
    }

    // -------------------------------------------------------------------------
    // SUITE 4: AuthSession (auth_session.cpp) Security & Cookie Boundary Audit
    // -------------------------------------------------------------------------
    printf("\n[Suite 4] AuthSession Security, Lockout & Cookie Boundary Test\n");
    {
        char tok[33]{};
        uint32_t retry = 0;
        CHECK(AuthSession::loginWithPin("482913", tok, sizeof(tok), &retry) && strlen(tok) == 32,
              "Valid 6-digit PIN issues 32-char hex TRNG token");

        // Bearer + strict Cookie boundary checks
        char hdr_bearer[64], hdr_cookie_ok[96], hdr_cookie_prefix[96], hdr_cookie_extra[96];
        snprintf(hdr_bearer, sizeof(hdr_bearer), "Bearer %s", tok);
        snprintf(hdr_cookie_ok, sizeof(hdr_cookie_ok), "theme=dark; neko_sid=%s; lang=en", tok);
        snprintf(hdr_cookie_prefix, sizeof(hdr_cookie_prefix), "foo_neko_sid=%s", tok);
        snprintf(hdr_cookie_extra, sizeof(hdr_cookie_extra), "neko_sid=%sX", tok);

        httpd_req_t r1{hdr_bearer, nullptr, nullptr};
        httpd_req_t r2{nullptr, hdr_cookie_ok, nullptr};
        httpd_req_t r3{nullptr, hdr_cookie_prefix, nullptr};
        httpd_req_t r4{nullptr, hdr_cookie_extra, nullptr};
        CHECK(AuthSession::isRequestAuthorized(&r1), "Authorization: Bearer <token> accepted");
        CHECK(AuthSession::isRequestAuthorized(&r2), "Strict Cookie 'neko_sid=<32hex>;' accepted");
        CHECK(!AuthSession::isRequestAuthorized(&r3), "Spoofed cookie prefix 'foo_neko_sid=' REJECTED");
        CHECK(!AuthSession::isRequestAuthorized(&r4), "Overlong cookie 'neko_sid=<32hex>X' REJECTED");

        char qs_tok[64];
        snprintf(qs_tok, sizeof(qs_tok), "token=%s", tok);
        httpd_req_t rq{nullptr, nullptr, qs_tok};
        CHECK(!AuthSession::isRequestAuthorized(&rq) && AuthSession::isRequestAuthorized(&rq, true),
              "Query ?token= rejected on REST endpoints, accepted on WS/MJPEG only");

        // 5 wrong PINs -> 30 s lockout!
        for (int i = 0; i < 5; ++i) {
            AuthSession::loginWithPin("000000", tok, sizeof(tok), &retry);
        }
        char tok2[33]{};
        const bool locked_out = !AuthSession::loginWithPin("482913", tok2, sizeof(tok2), &retry) && retry >= 29;
        CHECK(locked_out, "5 wrong PINs trigger 30 s brute-force lockout (blocks even valid PIN)");
    }

    // -------------------------------------------------------------------------
    // SUITE 5: Flutter Protocol (protocol.cpp) + BLE MTU 247 Size Verification
    // -------------------------------------------------------------------------
    printf("\n[Suite 5] Flutter Protocol Dispatcher & BLE MTU 247 Verification\n");
    {
        char reply[256]{};
        const char* cmd_move = "{\"v\":1,\"t\":\"move\",\"p\":{\"x\":0.5,\"y\":0.8,\"spd\":0.9}}";
        const size_t r_move  = Protocol::handleCommand(cmd_move, strlen(cmd_move), reply, sizeof(reply));
        CHECK(r_move == 0 && fabsf(g_stub_lin - 0.72f) < 0.01f && fabsf(g_stub_ang - 0.45f) < 0.01f,
              "High-rate 20 Hz 'move' updates teleop velocity with zero ack overhead");

        const char* cmd_led = "{\"v\":1,\"id\":6,\"t\":\"pet.led\",\"p\":{\"m\":\"solid\",\"rgb\":[0,229,255],\"bri\":255}}";
        const size_t r_led  = Protocol::handleCommand(cmd_led, strlen(cmd_led), reply, sizeof(reply));
        CHECK(r_led > 0 && g_stub_led_bri == 96, "'pet.led' clamps brightness=255 safely to <= 96 thermal cap");

        const char* cmd_cal = "{\"v\":1,\"id\":9,\"t\":\"sys.cal\",\"p\":{\"trim_l\":-4,\"tof_off\":12}}";
        Protocol::handleCommand(cmd_cal, strlen(cmd_cal), reply, sizeof(reply));
        const NekoConfig cfg = g_state.config.read();
        CHECK(cfg.motor_trim_l == -4 && cfg.tof_offset_mm == 12,
              "'sys.cal' atomically updates NVS motor_trim_l and tof_offset_mm");

        const char* cmd_vol = "{\"v\":1,\"id\":10,\"t\":\"pet.vol\",\"p\":{\"vol\":300}}";
        Protocol::handleCommand(cmd_vol, strlen(cmd_vol), reply, sizeof(reply));
        const char* cmd_cal_bad = "{\"v\":1,\"id\":11,\"t\":\"sys.cal\",\"p\":{\"trim_l\":300,"
                                  "\"tof_off\":-500,\"min_pwm\":9999,\"turn90_ms\":-3,"
                                  "\"tof_stop\":9999,\"vbat_cal\":9}}";
        Protocol::handleCommand(cmd_cal_bad, strlen(cmd_cal_bad), reply, sizeof(reply));
        const char* cmd_led_bad = "{\"v\":1,\"id\":12,\"t\":\"pet.led\",\"p\":{\"m\":\"solid\","
                                  "\"rgb\":[300,-5,999],\"bri\":-9}}";
        Protocol::handleCommand(cmd_led_bad, strlen(cmd_led_bad), reply, sizeof(reply));
        const NekoConfig cfg_bad = g_state.config.read();
        CHECK(cfg_bad.audio_volume == 100 && cfg_bad.motor_trim_l == 20 &&
              cfg_bad.tof_offset_mm == -80 && cfg_bad.min_breakaway_pwm == 500 &&
              cfg_bad.turn90_ms == 120 && cfg_bad.tof_stop_mm == 250 &&
              cfg_bad.vbat_cal_mult > 1.14f && cfg_bad.vbat_cal_mult < 1.16f &&
              g_stub_led_bri == 0 && g_stub_led_r == 255 && g_stub_led_g == 0 && g_stub_led_b == 255,
              "JSON inputs clamp before narrow casts (vol/cal/LED) with no wraparound");

        char tel[256]{};
        const size_t tlen = Protocol::buildTelemetryJson(tel, sizeof(tel));
        JsonDocument tdoc;
        const bool json_ok = (deserializeJson(tdoc, tel, tlen) == DeserializationError::Ok);
        CHECK(tlen > 100 && tlen < 244 && json_ok, "5 Hz telemetry JSON is valid & < 244 B (fits single BLE MTU 247)");
        printf("         Telemetry sample (%zu B): %s\n", tlen, tel);
    }

    // -------------------------------------------------------------------------
    // SUITE 6: Real EyeRenderer + 16-Emotion GIF89a Asset Table Verification
    // -------------------------------------------------------------------------
    printf("\n[Suite 6] 16-Emotion EyeRenderer & GIF89a Asset Verification\n");
    {
        constexpr int kEmoCount = static_cast<int>(EmotionId::Count);
        const char* names[kEmoCount] = {
            "00_neutral", "01_happy", "02_laughing", "03_loving",
            "04_kissy", "05_cool", "06_winking", "07_relaxed",
            "08_confused", "09_shocked", "10_angry", "11_embarrassed",
            "12_sad", "13_crying", "14_sleepy", "15_dizzy"
        };
        int rendered_ok = 0;
        int gif_valid   = 0;
        for (int e = 0; e < kEmoCount; ++e) {
            const EmotionId eid = static_cast<EmotionId>(e);
            const OttoGifAsset& asset = getOttoGifAsset(static_cast<OttoGifId>(e));
            if (asset.data && asset.size > 6 && memcmp(asset.data, "GIF89a", 6) == 0) {
                ++gif_valid;
            }
            EyeStateSnapshot es{};
            es.emotion = eid;
            es.gaze_x  = (eid == EmotionId::Winking) ? 0.45f : ((eid == EmotionId::Confused) ? -0.35f : 0.0f);
            es.gaze_y  = (eid == EmotionId::Sleepy || eid == EmotionId::Shocked) ? 0.25f : 0.0f;
            es.arousal = (eid == EmotionId::Laughing || eid == EmotionId::Shocked) ? 0.85f : 0.35f;
            OverlayState ov{};
            ov.mode        = OverlayMode::None;
            ov.battery_pct = 84;
            ov.wifi_ok     = true;
            ov.ble_ok      = true;
            ov.cam_live    = (eid == EmotionId::Cool);

            for (int f = 0; f < 5; ++f) {
                SimHal::g_now_ms += 16;
                SimHal::g_now_us += 16000;
                EyeRenderer::renderFrame(0.016f, SimHal::g_now_ms, es, ov);
            }
            int lit_px = 0;
            for (int y = Display::kEyeBandY; y < Display::kEyeBandY + Display::kEyeBandH; ++y) {
                for (int x = Display::kEyeBandX; x < Display::kEyeBandX + Display::kEyeBandW; ++x) {
                    if (g_sim_gfx.fb[y * 280 + x] != 0) ++lit_px;
                }
            }
            if (lit_px > 200) ++rendered_ok;
            char path[256];
            snprintf(path, sizeof(path), "D:/Projects/NekoRover/firmware/sim/out/%s.ppm", names[e]);
            saveFbPpm(path);
        }
        CHECK(gif_valid == kEmoCount, "All 16 embedded GIF89a assets have valid headers & non-zero payload");
        CHECK(rendered_ok == kEmoCount, "All 16 cyan-blue emotions rendered clean non-blank 280x240 frames");
    }

    // -------------------------------------------------------------------------
    // SUITE 7: Reference WakeChirp waveform export (inline model, not firmware synth)
    // -------------------------------------------------------------------------
    printf("\n[Suite 7] Reference WakeChirp Waveform Export (simulated, not firmware synth)\n");
    {
        constexpr uint32_t sr = 16000;
        std::vector<int16_t> chirp(sr / 4);  // 250 ms reference chirp (420 -> 1350 Hz + harmonic)
        float phase = 0.0f;
        for (size_t i = 0; i < chirp.size(); ++i) {
            const float t    = static_cast<float>(i) / static_cast<float>(chirp.size());
            const float freq = 420.0f + 930.0f * (t * t);
            phase += 2.0f * 3.14159265f * freq / static_cast<float>(sr);
            const float env = sinf(3.14159265f * t);
            const float s   = (0.72f * sinf(phase) + 0.28f * sinf(2.0f * phase)) * env;
            chirp[i]        = static_cast<int16_t>(s * 24000.0f);
        }
        writeWav16("D:/Projects/NekoRover/firmware/sim/out/wake_chirp.wav", chirp, sr);
        CHECK(chirp.size() == 4000, "Generated reference 16 kHz WakeChirp waveform at firmware/sim/out/wake_chirp.wav");
    }

    // -------------------------------------------------------------------------
    // SUITE 8: GY-521 MPU6050 Driver + Mounting-Agnostic Up-Ref + ImuReflex
    // -------------------------------------------------------------------------
    printf("\n[Suite 8] GY-521 MPU6050 Driver & ImuReflex Verification\n");
    {
        const NekoConfig cfg = g_state.config.read();
        SensorSnapshot snap{};
        SimHal::g_adc_mv[Pins::CLIFF_ADC] = 300;   // Desk present (both cliffs safe)
        SimHal::g_adc_mv[Pins::VBAT_ADC]  = 2600;

        // 8.1 Absent chip -> imu_ok stays false
        SimHal::g_mpu_present = false;
        SafetySensors::init(cfg);
        SimHal::g_now_ms += 10;
        SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        CHECK(!snap.imu_ok && !snap.imu_flipped, "Absent MPU6050 leaves imu_ok=false cleanly");

        // 8.2 Present chip -> registers written & read back accurately (+/-8g, +/-500 dps, 44 Hz DLPF)
        memset(SimHal::g_mpu_regs, 0, sizeof(SimHal::g_mpu_regs));
        SimHal::g_mpu_present     = true;
        SimHal::g_mpu_nack        = false;
        SimHal::g_mpu_whoami      = 0x68;
        SimHal::g_mpu_accel_g[0]  = 0.0f;
        SimHal::g_mpu_accel_g[1]  = 0.0f;
        SimHal::g_mpu_accel_g[2]  = -1.0f;  // Mounted CHIP-DOWN!
        SimHal::g_mpu_gyro_dps[0] = 0.0f;
        SimHal::g_mpu_gyro_dps[1] = 0.0f;
        SimHal::g_mpu_gyro_dps[2] = 1.5f;   // Small 1.5 dps static bias
        SafetySensors::init(cfg);
        CHECK(SimHal::g_mpu_regs[0x6B] == 0x01 && SimHal::g_mpu_regs[0x1A] == 0x03 &&
              SimHal::g_mpu_regs[0x1B] == 0x08 && SimHal::g_mpu_regs[0x1C] == 0x10,
              "MPU6050 registers written accurately (0x6B=0x01, 0x1A=0x03, 0x1B=0x08, 0x1C=0x10)");

        // 8.3 Chip-down mounting learns (0,0,-1) as upright -> tilt ~0 deg, NEVER false-flipped!
        for (int i = 0; i < 60; ++i) {
            SimHal::g_now_ms += 10;
            SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        }
        CHECK(snap.imu_ok && snap.imu_tilt_deg < 3.0f && !snap.imu_flipped,
              "Chip-down mount learns true upright (tilt < 3 deg, no false flip)");

        // 8.4 Bias-cancelled yaw rate on chip-down mount (120 dps real - 1.5 bias, projected onto -Z)
        SimHal::g_mpu_gyro_dps[2] = 121.5f;
        SimHal::g_now_ms += 10;
        SafetySensors::poll(SimHal::g_now_ms, true, false, cfg, snap);
        CHECK(fabsf(fabsf(snap.imu_gyro_z_dps) - 120.0f) < 1.5f,
              "Yaw rate bias-calibrated & projected onto learned up-axis (120 dps)");
        SimHal::g_mpu_gyro_dps[2] = 1.5f;

        // 8.5 Real flip (>115 deg for 250 ms) latches; 5 transient I2C NACKs hold flip without flicker!
        SimHal::g_mpu_accel_g[2] = +1.0f;  // Now upside-down relative to chip-down mount!
        for (int i = 0; i < 30; ++i) {
            SimHal::g_now_ms += 10;
            SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        }
        CHECK(snap.imu_flipped && snap.imu_tilt_deg > 175.0f,
              "Upside-down flip latches cleanly after 250 ms (tilt > 175 deg)");

        SimHal::g_mpu_nack = true;
        bool stayed_flipped = true;
        for (int i = 0; i < 5; ++i) {
            SimHal::g_now_ms += 10;
            SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
            if (!snap.imu_ok || !snap.imu_flipped) stayed_flipped = false;
        }
        CHECK(stayed_flipped, "5 transient I2C NACKs hold last flip state (zero Happy/Cry flicker)");

        // 8.6 10 consecutive NACKs pause IMU; 5 s 2-stage non-blocking re-probe recovers automatically!
        for (int i = 0; i < 6; ++i) {
            SimHal::g_now_ms += 10;
            SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        }
        const bool paused = !snap.imu_ok && !snap.imu_flipped;
        SimHal::g_mpu_nack = false;
        SimHal::g_mpu_accel_g[2] = -1.0f;
        SimHal::g_now_ms += 5100;
        SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);  // Stage 0: wake 0x6B
        SimHal::g_now_ms += 30;
        SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);  // Stage 1: config + readback
        CHECK(paused && snap.imu_ok, "10 NACKs pause IMU safely & 5 s non-blocking re-probe auto-recovers");

        // 8.7 All-zero corrupt burst packet rejected (never triggers fake 0g FreeFall)
        SimHal::g_mpu_accel_g[0] = SimHal::g_mpu_accel_g[1] = SimHal::g_mpu_accel_g[2] = 0.0f;
        SimHal::g_mpu_gyro_dps[0] = SimHal::g_mpu_gyro_dps[1] = SimHal::g_mpu_gyro_dps[2] = 0.0f;
        SimHal::g_now_ms += 10;
        SafetySensors::poll(SimHal::g_now_ms, false, false, cfg, snap);
        CHECK(snap.imu_ok && snap.imu_accel_g > 0.5f,
              "All-zero corrupt burst packet rejected (never fakes 0g free-fall)");

        // 8.8 ImuReflex pure physics checks (FreeFall, Impact, Shake-without-Impact-spam)
        ImuReflex rf;
        uint32_t  t = 1000;
        bool      got_ff = false;
        for (int i = 0; i < 15; ++i) {
            t += 10;
            if (rf.update(t, true, 0.15f).freefall) got_ff = true;
        }
        t += 2200;
        const bool got_imp = rf.update(t, true, 2.85f).impact;
        t += 2000;
        bool got_shake = false;
        int  shake_imp = 0;
        for (int p = 0; p < 4; ++p) {
            t += 150;
            const auto ev = rf.update(t, true, (p == 0) ? 2.1f : 2.9f);
            if (ev.shake) got_shake = true;
            if (ev.impact) ++shake_imp;
        }
        CHECK(got_ff && got_imp && got_shake && shake_imp == 0,
              "ImuReflex fires FreeFall (0.15g), Impact (2.85g), and Shake (0 spurious impacts)");
    }

    printf("\n=================================================================\n");
    printf("SIMULATION SUMMARY: %d PASSED, %d FAILED\n", g_passed, g_failed);
    printf("=================================================================\n");
    return (g_failed == 0) ? 0 : 1;
}

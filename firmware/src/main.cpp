#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_event.h>
#include <esp_heap_caps.h>
#include <esp_netif.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <soc/soc.h>
#include <soc/usb_serial_jtag_reg.h>
#include <string.h>

#include "behavior/behavior_brain.h"
#include "behavior/eye_renderer.h"
#include "config/nvs_store.h"
#include "config/pins.h"
#include "core/event_queues.h"
#include "core/shared_state.h"
#include "drivers/audio_full_duplex.h"
#include "drivers/camera_ov2640.h"
#include "drivers/display_st7789.h"
#include "drivers/led_ws2812.h"
#include "drivers/voice_commands.h"
#include "net/auth_session.h"
#include "net/ota_manager.h"
#include "net/protocol.h"
#include "net/web_server.h"
#include "net/wifi_ble_manager.h"
#include "safety/safety_task.h"

// Keep 8 KB loopTask stack for safe NVS/OTA/USB Serial JSON console (sys.selftest + probeSoftSleep)
SET_LOOP_TASK_STACK_SIZE(8192);

GlobalSharedState g_state;

namespace {

bool g_display_ready = false;

void eyeRenderTask(void* /*param*/) {
    esp_task_wdt_add(nullptr);
    TickType_t       last_wake = xTaskGetTickCount();
    const TickType_t period    = pdMS_TO_TICKS(33);  // ~30 Hz (280x214 SPI DMA takes ~24-28 ms -> never starves loopTask!)
    uint32_t         prev_ms   = millis();

    while (true) {
        const uint32_t now_ms = millis();
        const float    dt_sec = static_cast<float>(now_ms - prev_ms) * 0.001f;
        prev_ms               = now_ms;

        const EyeStateSnapshot eye    = g_state.eye.read();
        OverlayState           ov     = g_state.overlay.read();
        const OverlayMode      ota_ov = OtaManager::getOverlayOverride();
        ov.cam_live                   = WebServer::isFpvStreaming();
        ov.wifi_ok                    = WifiBleManager::isWifiConnected();
        ov.ble_ok                     = WifiBleManager::isBleConnected();
        if (SafetyTask::isLowBattHaltActive()) {
            ov.mode        = OverlayMode::LowBatteryHalt;
            ov.battery_pct = 0;
        } else if (ota_ov != OverlayMode::None) {
            ov.mode         = ota_ov;
            ov.progress_pct = OtaManager::getProgressPct();
        }
        EyeRenderer::renderFrame(dt_sec, now_ms, eye, ov);
        LedBar::update(now_ms);

        esp_task_wdt_reset();
        const TickType_t now_tick = xTaskGetTickCount();
        if ((now_tick - last_wake) >= period) {
            // Guarantee Core 1 Prio-1 loopTask (OTA markBootHealthy, NVS flush, Serial) always gets CPU time!
            vTaskDelay(pdMS_TO_TICKS(2));
            last_wake = xTaskGetTickCount();
        } else {
            vTaskDelayUntil(&last_wake, period);
        }
    }
}

void releaseUsbJtagPinsForI2c() {
    CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_USB_PAD_ENABLE);
    gpio_reset_pin(static_cast<gpio_num_t>(Pins::TOF_SDA));
    gpio_reset_pin(static_cast<gpio_num_t>(Pins::TOF_SCL));
}

}  // namespace

void setup() {
    // 1. Pop-free boot guard: drive I2S clock/data & motor pins LOW on line 1!
    const int safe_low_pins[] = {
        Pins::I2S_BCLK, Pins::I2S_LRC, Pins::I2S_DOUT,
        Pins::MOT_L_IN1, Pins::MOT_L_IN2, Pins::MOT_R_IN1, Pins::MOT_R_IN2
    };
    for (int p : safe_low_pins) {
        pinMode(p, OUTPUT);
        digitalWrite(p, LOW);
    }

    // 2. Release GPIO 19/20 from ROM USB-JTAG PHY for dedicated Wire1 VL53L0X bus
    releaseUsbJtagPinsForI2c();

    Serial.begin(115200);
    delay(80);
    const esp_reset_reason_t rst_reason = esp_reset_reason();
    const bool               brownout   = (rst_reason == ESP_RST_BROWNOUT);
    Serial.printf("\n[NekoRover] Booting firmware %s (Production) | Reset: %d%s\n",
                  NEKO_FW_VERSION, static_cast<int>(rst_reason), brownout ? " [BROWNOUT]" : "");

    // 3. Allocate ST7789V2 DMA stripes & Full-Duplex I2S0 FIRST (strict boot order before Wi-Fi/BLE!)
    if (!EventQueues::init()) {
        Serial.println("[FATAL] FreeRTOS event queue creation failed!");
    }
    NvsStore::init();
    const NekoConfig cfg = g_state.config.read();

    const bool display_ok = Display::init(cfg.display_rotation);
    g_display_ready       = display_ok;
    if (!display_ok) {
        Serial.println("[FATAL] Display DMA buffer allocation failed!");
    }
    LedBar::init();
    EyeRenderer::init();

    if (!AudioFullDuplex::start()) {
        Serial.println("[WARN] Full-duplex I2S0 audio startup failed!");
    }
    if (!CameraOv2640::start()) {
        Serial.println("[WARN] OV2640 camera task startup failed!");
    }

    // 4. Configure 3-second hardware Task Watchdog for deterministic Core 1 tasks
    esp_task_wdt_config_t wdt_cfg = {
        .timeout_ms     = 3000,
        .idle_core_mask = 0,
        .trigger_panic  = true,
    };
    if (esp_task_wdt_reconfigure(&wdt_cfg) == ESP_ERR_INVALID_STATE) {
        esp_task_wdt_init(&wdt_cfg);
    }

    // 5. Initial eye & HUD state
    EyeStateSnapshot init_eye{};
    init_eye.emotion = EmotionId::Neutral;
    init_eye.arousal = 0.30f;
    g_state.eye.write(init_eye);

    OverlayState init_ov{};
    init_ov.mode        = OverlayMode::None;
    init_ov.battery_pct = 100;
    g_state.overlay.write(init_ov);

    LedBar::setPattern(LedPattern::Breath, 0, 229, 255, 64);

    // 6. Start Core 1 Real-Time Tasks: Safety (Prio 6) + BehaviorBrain (Prio 5) + EyeRender (Prio 4)
    if (!SafetyTask::start(brownout)) {
        Serial.println("[FATAL] SafetyTask startup failed!");
    }
    if (!BehaviorBrain::start()) {
        Serial.println("[FATAL] BehaviorBrain startup failed!");
    }
    if (display_ok) {
        if (xTaskCreatePinnedToCore(eyeRenderTask, "EyeRender", 8192, nullptr, 4, nullptr, 1) != pdPASS) {
            Serial.println("[FATAL] EyeRender task creation failed!");
            g_display_ready = false;
        }
    }

    // 7. Initialize LwIP/netif synchronously BEFORE starting HTTP servers (eliminates boot-order socket race!)
    esp_netif_init();
    esp_event_loop_create_default();

    AuthSession::init();
    if (!WifiBleManager::start()) {
        Serial.println("[WARN] WifiBleManager startup failed!");
    }
    if (!WebServer::start()) {
        Serial.println("[WARN] WebServer startup failed!");
    }

    // 8. Start Offline ESP-SR Voice Commands LAST (after all critical stacks & Wi-Fi/BLE are allocated!)
    VoiceCommands::start();

    Serial.printf("[MEM] Free Internal DMA: %u B | Largest Block: %u B | Free PSRAM: %u B\n",
                  static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
                  static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
                  static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

void loop() {
    static uint32_t last_log_ms = 0;
    static bool     boot_marked = false;
    static char     ser_buf[244]{};
    static size_t   ser_len     = 0;
    static bool     ser_ovf     = false;
    const uint32_t  now_ms      = millis();

    // USB Serial JSON Bench Console (bounded 256 B/tick + overflow guard so loop() never starves!)
    int ser_budget = 256;
    while (Serial.available() > 0 && --ser_budget >= 0) {
        const char ch = static_cast<char>(Serial.read());
        if (ch == '\r') continue;
        if (ch == '\n') {
            if (!ser_ovf && ser_len > 0 && ser_buf[0] == '{') {
                ser_buf[ser_len] = '\0';
                char         reply[256]{};
                const size_t rlen = Protocol::handleCommand(ser_buf, ser_len, reply, sizeof(reply));
                if (rlen > 0) {
                    Serial.println(reply);
                }
            }
            ser_len = 0;
            ser_ovf = false;
        } else if (ser_len < sizeof(ser_buf) - 1u) {
            ser_buf[ser_len++] = ch;
        } else {
            ser_ovf = true;
        }
    }

    if (!g_display_ready) {
        LedBar::update(now_ms);
    }

    // Flush deferred NVS writes safely from 8 KB loopTask (never stalls Core 1 TWDT tasks!)
    NvsStore::flushIfDirty(now_ms, BehaviorBrain::isStationarySafe());

    if (!boot_marked && now_ms >= 10000u) {
        OtaManager::markBootHealthy();
        boot_marked = true;
    }

    if (now_ms - last_log_ms >= 3000u) {
        last_log_ms = now_ms;
        const SensorSnapshot     s = g_state.sensors.read();
        const PetMoodSnapshot    m = g_state.mood.read();
        const AudioSenseSnapshot a = g_state.audio_sense.read();
        Serial.printf("[NEKO] FPS:%.1f | Emo:%u | Cam:%u | ToF:%dmm | MicRMS:%u | VBAT:%.2fV(%u%%) | WiFi:%d BLE:%d | FreeDMA:%uB\n",
                      EyeRenderer::getMeasuredFps(),
                      static_cast<unsigned>(m.emotion),
                      static_cast<unsigned>(CameraOv2640::getMode()),
                      static_cast<int>(s.tof_mm),
                      static_cast<unsigned>(a.rms),
                      s.vbat_v, static_cast<unsigned>(s.battery_pct),
                      WifiBleManager::isWifiConnected() ? 1 : 0,
                      WifiBleManager::isBleConnected() ? 1 : 0,
                      static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)));
    }
    vTaskDelay(pdMS_TO_TICKS(100));
}

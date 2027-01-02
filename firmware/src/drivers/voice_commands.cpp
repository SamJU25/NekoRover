#include "drivers/voice_commands.h"
#include "core/event_queues.h"
#include "drivers/audio_full_duplex.h"
#include "drivers/hey_neko_wakeword.h"

#include <Arduino.h>
#include <atomic>
#include <esp32-hal-sr.h>
#include <esp_partition.h>
#include <freertos/FreeRTOS.h>
#include <freertos/stream_buffer.h>
#include <string.h>

namespace {

std::atomic<bool>     g_running{false};
std::atomic<bool>     g_listening{false};
std::atomic<bool>     g_sr_active{false};
std::atomic<bool>     g_wake_reset_req{false};
std::atomic<uint32_t> g_listening_since_ms{0};
StreamBufferHandle_t  g_wake_sb = nullptr;

constexpr uint32_t kListeningFailsafeMs = 8000u;

// Offline MultiNet English Commands (CMUdict ARPAbet -> Espressif MultiNet phoneme alphabet)
// Exclusive wake word: custom-trained "Hey Neko" (microWakeWord int8 TFLite in PSRAM; WakeNet "Hi ESP" disabled)
static const sr_cmd_t kVoiceCmds[] = {
    {static_cast<int>(VoiceCmdId::ComeHere), "Come here",    "KcM hmR"},
    {static_cast<int>(VoiceCmdId::Dance),    "Dance now",    "DaNS Nt"},
    {static_cast<int>(VoiceCmdId::Dance),    "Dance for me", "DaNS FeR Mm"},
    {static_cast<int>(VoiceCmdId::Sleep),    "Go to sleep",  "Gb To SLmP"},
    {static_cast<int>(VoiceCmdId::Sleep),    "Sleep now",    "SLmP Nt"},
    {static_cast<int>(VoiceCmdId::WakeUp),   "Wake up",      "WdK cP"},
    {static_cast<int>(VoiceCmdId::Stop),     "Stop now",     "STnP Nt"},
    {static_cast<int>(VoiceCmdId::Stop),     "Stop moving",  "STnP MoVgl"},
    {static_cast<int>(VoiceCmdId::Spin),     "Do a spin",    "Do c SPgN"},
    {static_cast<int>(VoiceCmdId::Spin),     "Spin around",  "SPgN ktND"},
    {static_cast<int>(VoiceCmdId::GoodBoy),  "Good boy",     "GwD Bu"},
    {static_cast<int>(VoiceCmdId::GoodBoy),  "Good kitty",   "GwD KgTm"},
    {static_cast<int>(VoiceCmdId::FollowMe), "Follow me",    "FnLb Mm"},
    {static_cast<int>(VoiceCmdId::BeCool),   "Be cool",      "Bm KoL"},
    {static_cast<int>(VoiceCmdId::BeCool),   "Show me off",  "sb Mm eF"},
    {static_cast<int>(VoiceCmdId::Explore),  "Explore",      "gKSPLeR"},
    {static_cast<int>(VoiceCmdId::Explore),  "Go play",      "Gb PLd"},
};

constexpr size_t kVoiceCmdCount = sizeof(kVoiceCmds) / sizeof(kVoiceCmds[0]);

// Feeds 16 kHz mono 16-bit PCM from AudioFullDuplex's echo-gated INMP441 tap into
// ESP-SR AFE/MultiNet, and copies PCM non-blockingly to the dedicated 6 KB HeyNekoWake task
// (avoids running TFLite Micro inside ESP-SR's 4 KB SR Feed Task stack!).
esp_err_t voiceFillCb(void* /*arg*/, void* out, size_t len, size_t* bytes_read, uint32_t /*timeout_ms*/) {
    const size_t n = AudioFullDuplex::readVoicePcm(out, len, 250u);
    if (n < len) {
        memset(static_cast<uint8_t*>(out) + n, 0, len - n);
    }
    if (bytes_read) {
        *bytes_read = len;
    }
    if (!g_listening.load() && g_wake_sb != nullptr && n >= sizeof(int16_t)) {
        xStreamBufferSend(g_wake_sb, out, n, 0);
    }
    return ESP_OK;
}

// Dedicated 10 KB Core-0 task — strictly single-threaded owner of HeyNekoWakeword (zero cross-core races!).
void heyNekoWakeTask(void* /*param*/) {
    int16_t pcm[256];
    while (true) {
        // Failsafe: if ESP-SR drops SR_EVENT_TIMEOUT, auto-exit listening after 8 s so wheels never stay frozen.
        if (g_listening.load()) {
            const uint32_t since = g_listening_since_ms.load();
            if (since != 0u &&
                static_cast<int32_t>(millis() - since) >= static_cast<int32_t>(kListeningFailsafeMs)) {
                if (g_sr_active.load()) {
                    sr_set_mode(SR_MODE_OFF);
                }
                g_wake_reset_req.store(true);
                g_listening.store(false);
                EventQueues::sendVoice({VoiceCmdId::Timeout});
            }
        }

        // Drain stale audio & reset TFLite streaming state exclusively on Core 0 after MultiNet finishes.
        if (!g_listening.load() && g_wake_reset_req.exchange(false)) {
            if (g_sr_active.load() && g_wake_sb != nullptr) {
                while (xStreamBufferReceive(g_wake_sb, pcm, sizeof(pcm), 0) > 0) {
                }
            }
            HeyNekoWakeword::reset();
        }

        size_t n = 0;
        if (g_sr_active.load() && g_wake_sb != nullptr) {
            n = xStreamBufferReceive(g_wake_sb, pcm, sizeof(pcm), pdMS_TO_TICKS(250));
        } else {
            n = AudioFullDuplex::readVoicePcm(pcm, sizeof(pcm), 250u);
        }
        if (n >= sizeof(int16_t) && !g_listening.load() && !g_wake_reset_req.load()) {
            if (HeyNekoWakeword::processAudio(pcm, n / sizeof(int16_t))) {
                if (g_sr_active.load()) {
                    if (sr_set_mode(SR_MODE_COMMAND) == ESP_OK) {
                        g_listening_since_ms.store(millis());
                        g_listening.store(true);
                    } else {
                        g_wake_reset_req.store(true);
                    }
                }
                EventQueues::sendVoice({VoiceCmdId::WakeWord});
            }
        }
    }
}

// Handles MultiNet events from ESP-SR Handler Task (Core 1 — never touches HeyNekoWakeword directly!).
void voiceEventCb(void* /*arg*/, sr_event_t event, int command_id, int /*phrase_id*/) {
    switch (event) {
        case SR_EVENT_WAKEWORD:
            break;

        case SR_EVENT_WAKEWORD_CHANNEL:
            // Disabled: only custom "Hey Neko" triggers SR_MODE_COMMAND!
            sr_set_mode(SR_MODE_OFF);
            break;

        case SR_EVENT_COMMAND:
            sr_set_mode(SR_MODE_OFF);
            g_wake_reset_req.store(true);
            g_listening.store(false);
            if (command_id >= 0 && command_id <= static_cast<int>(VoiceCmdId::Explore)) {
                EventQueues::sendVoice({static_cast<VoiceCmdId>(command_id)});
            }
            break;

        case SR_EVENT_TIMEOUT:
            sr_set_mode(SR_MODE_OFF);
            g_wake_reset_req.store(true);
            g_listening.store(false);
            EventQueues::sendVoice({VoiceCmdId::Timeout});
            break;

        default:
            break;
    }
}

bool hasFlashedSrModelPartition() {
    const esp_partition_t* part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "model");
    if (!part || part->size < 0x100000u) {
        Serial.println("[VOICE] No 'model' partition found; offline voice commands disabled.");
        return false;
    }
    uint8_t header[512]{};
    if (esp_partition_read(part, 0, header, sizeof(header)) != ESP_OK) {
        return false;
    }
    uint32_t model_count = 0;
    memcpy(&model_count, header, sizeof(model_count));
    if (model_count == 0xFFFFFFFFu || model_count == 0u || model_count > 32u) {
        Serial.println("[VOICE] 'model' partition is empty — run flash_voice_models.ps1 to enable offline voice commands.");
        return false;
    }
    // Verify BOTH WakeNet ("wn") and English MultiNet ("_en") exist in header so sr_start() can never NULL-deref!
    bool has_wn = false;
    bool has_mn_en = false;
    for (size_t i = 4; i + 8 < sizeof(header); ++i) {
        if (header[i] == 'w' && header[i + 1] == 'n' && (header[i + 2] >= '5' && header[i + 2] <= '9')) {
            has_wn = true;
        }
        if (header[i] == 'm' && header[i + 1] == 'n' &&
            memcmp(&header[i + 2], "5q8_en", 6) == 0) {
            has_mn_en = true;
        }
        if (header[i] == 'm' && header[i + 1] == 'n' && i + 10 < sizeof(header)) {
            for (size_t k = i + 2; k + 3 <= sizeof(header) && k < i + 16; ++k) {
                if (header[k] == '_' && header[k + 1] == 'e' && header[k + 2] == 'n') {
                    has_mn_en = true;
                    break;
                }
            }
        }
    }
    if (!has_wn || !has_mn_en) {
        Serial.println("[VOICE] 'model' partition missing WakeNet or English MultiNet — skipping ESP-SR safely.");
        return false;
    }
    return true;
}

}  // namespace

namespace VoiceCommands {

bool start() {
    if (g_running.load()) return true;

    const bool hey_neko_ok = HeyNekoWakeword::init();

    if (hey_neko_ok && hasFlashedSrModelPartition() &&
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= (96u * 1024u)) {
        g_wake_sb = xStreamBufferCreate(4096u, 320u);
        if (g_wake_sb != nullptr) {
            AudioFullDuplex::setVoiceTapEnabled(true);
            // Start in SR_MODE_WAKEWORD then immediately call sr_set_mode(SR_MODE_OFF) so
            // esp32-hal-sr actually calls afe_handle->disable_wakenet() to save idle CPU!
            const esp_err_t err = sr_start(
                voiceFillCb,
                nullptr,
                SR_CHANNELS_MONO,
                SR_MODE_WAKEWORD,
                kVoiceCmds,
                kVoiceCmdCount,
                voiceEventCb,
                nullptr);

            if (err == ESP_OK) {
                sr_set_mode(SR_MODE_OFF);
                g_sr_active.store(true);
                if (xTaskCreatePinnedToCore(heyNekoWakeTask, "HeyNekoWake", 10240, nullptr, 3, nullptr, 0) == pdPASS) {
                    g_running.store(true);
                    Serial.printf("[VOICE] Offline voice ready! Wake word: 'Hey Neko' (exclusive) | %u phrases loaded.\n",
                                  static_cast<unsigned>(kVoiceCmdCount));
                    return true;
                }
                Serial.println("[VOICE] HeyNekoWake task alloc failed!");
                g_sr_active.store(false);
            } else {
                Serial.printf("[VOICE] ESP-SR start failed (err=%d); falling back to standalone 'Hey Neko'.\n",
                              static_cast<int>(err));
            }
            vStreamBufferDelete(g_wake_sb);
            g_wake_sb = nullptr;
            AudioFullDuplex::setVoiceTapEnabled(false);
        } else {
            Serial.println("[VOICE] g_wake_sb alloc failed; falling back to standalone 'Hey Neko'.");
        }
    }

    if (hey_neko_ok) {
        AudioFullDuplex::setVoiceTapEnabled(true);
        if (xTaskCreatePinnedToCore(heyNekoWakeTask, "HeyNekoWake", 10240, nullptr, 3, nullptr, 0) == pdPASS) {
            g_running.store(true);
            Serial.println("[VOICE] Standalone 'Hey Neko' wake word active (flash srmodels.bin for MultiNet commands).");
            return true;
        }
        AudioFullDuplex::setVoiceTapEnabled(false);
        Serial.println("[VOICE] Standalone HeyNekoWake task alloc failed!");
    }
    return false;
}

bool isRunning() {
    return g_running.load();
}

bool isListening() {
    return g_listening.load();
}

void cancelListening() {
    if (!g_listening.load()) return;
    if (g_sr_active.load()) {
        sr_set_mode(SR_MODE_OFF);
    }
    g_wake_reset_req.store(true);
    g_listening.store(false);
}

}  // namespace VoiceCommands

#include "core/event_queues.h"

namespace {
QueueHandle_t g_touch_q  = nullptr;
QueueHandle_t g_safety_q = nullptr;
QueueHandle_t g_audio_q  = nullptr;
QueueHandle_t g_voice_q  = nullptr;
}  // namespace

namespace EventQueues {

bool init() {
    g_touch_q  = xQueueCreate(8, sizeof(TouchEvent));
    g_safety_q = xQueueCreate(8, sizeof(SafetyEvent));
    g_audio_q  = xQueueCreate(8, sizeof(AudioCueEvent));
    g_voice_q  = xQueueCreate(8, sizeof(VoiceEvent));
    return (g_touch_q != nullptr) && (g_safety_q != nullptr) &&
           (g_audio_q != nullptr) && (g_voice_q != nullptr);
}

bool sendTouch(const TouchEvent& ev) {
    return g_touch_q && (xQueueSend(g_touch_q, &ev, 0) == pdTRUE);
}

bool recvTouch(TouchEvent& out) {
    return g_touch_q && (xQueueReceive(g_touch_q, &out, 0) == pdTRUE);
}

bool sendSafety(const SafetyEvent& ev) {
    return g_safety_q && (xQueueSend(g_safety_q, &ev, 0) == pdTRUE);
}

bool recvSafety(SafetyEvent& out) {
    return g_safety_q && (xQueueReceive(g_safety_q, &out, 0) == pdTRUE);
}

bool sendAudioCue(const AudioCueEvent& ev) {
    return g_audio_q && (xQueueSend(g_audio_q, &ev, 0) == pdTRUE);
}

bool peekAudioCue(AudioCueEvent& out) {
    return g_audio_q && (xQueuePeek(g_audio_q, &out, 0) == pdTRUE);
}

bool recvAudioCue(AudioCueEvent& out) {
    return g_audio_q && (xQueueReceive(g_audio_q, &out, 0) == pdTRUE);
}

bool sendVoice(const VoiceEvent& ev) {
    return g_voice_q && (xQueueSend(g_voice_q, &ev, 0) == pdTRUE);
}

bool recvVoice(VoiceEvent& out) {
    return g_voice_q && (xQueueReceive(g_voice_q, &out, 0) == pdTRUE);
}

}  // namespace EventQueues

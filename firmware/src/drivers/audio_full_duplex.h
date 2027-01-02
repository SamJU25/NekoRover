#pragma once
#include "core/event_queues.h"
#include <stddef.h>
#include <stdint.h>

namespace AudioFullDuplex {

// Initializes shared full-duplex I2S_NUM_0 (16 kHz, 32-bit mono: MAX98357A TX + INMP441 RX)
// and spawns Core 0 AudioFullDuplexTask (Priority 5).
bool start();

// Enqueues a procedural EMO/Vector voice cue (non-blocking).
bool playCue(AudioCueId id, float pitch_jitter = 1.0f);

// Enables -6 dB audio ducking during FPV streaming or low battery (<20%).
void setDucking(bool duck);

// Returns true while speaker is actively outputting sound (or within 160 ms echo tail).
bool isTxActive();

// Enables/disables the 16 kHz 16-bit mono PCM tap for ESP-SR offline voice commands.
void setVoiceTapEnabled(bool enabled);

// Blocking read of echo-gated 16 kHz 16-bit mono PCM frames for ESP-SR sr_fill_cb.
// Feeds zeros during speaker TX + echo tail so NekoRover never triggers on its own chirps.
size_t readVoicePcm(void* out_buf, size_t target_bytes, uint32_t timeout_ms);

// --- Live Cloud/Flutter AI Audio Bridge (16 kHz, 16-bit signed mono PCM, Octal PSRAM ring buffers) ---
// Enqueues raw 16 kHz int16 mono TTS speech samples for MAX98357A playback (returns samples written).
size_t writeTtsPcm(const int16_t* samples, size_t count);
void   clearTtsPcm();

// Enables/disables & reads the live INMP441 16 kHz int16 mono mic stream (for GET /api/mic).
void   setMicStreamEnabled(bool enabled);
size_t readMicStreamPcm(int16_t* out_samples, size_t max_count);

}  // namespace AudioFullDuplex

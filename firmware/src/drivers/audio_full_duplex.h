#pragma once
#include "core/event_queues.h"
#include <stdint.h>

namespace AudioFullDuplex {

// Initializes shared full-duplex I2S_NUM_0 (16 kHz, 32-bit mono: MAX98357A TX + INMP441 RX)
// and spawns Core 0 AudioFullDuplexTask (Priority 5).
bool start();

// Enqueues a procedural EMO/Vector voice cue (non-blocking).
bool playCue(AudioCueId id, float pitch_jitter = 1.0f);

// Enables -6 dB audio ducking during FPV streaming or low battery (<20%).
void setDucking(bool duck);

// Returns true while speaker is actively outputting sound (or within 120 ms echo tail).
bool isTxActive();

}  // namespace AudioFullDuplex

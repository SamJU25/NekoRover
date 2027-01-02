#pragma once
#include <stddef.h>
#include <stdint.h>

// Offline "Hey Neko" streaming wake-word detector (microWakeWord MixedNet int8).
// Uses bit-accurate esp-micro-speech-features (40-bin mel + PCAN + log scale)
// and TFLite Micro in Octal PSRAM (0 bytes of internal SRAM for arenas).
namespace HeyNekoWakeword {

bool init();
bool isReady();

// Feed 16 kHz mono signed 16-bit PCM samples. Returns true once when "Hey Neko" triggers.
bool processAudio(const int16_t* pcm, size_t num_samples);

// Reset sliding probability window and streaming state (e.g., after command finishes).
void reset();

}  // namespace HeyNekoWakeword

#pragma once
#include <stdint.h>

namespace VoiceCommands {

// Starts offline on-device custom "Hey Neko" (microWakeWord TFLite) + ESP-SR MultiNet
// (9 pet command intents / 17 English phrases) fed from the shared echo-gated INMP441 stream.
// Safely checks whether the "model" flash partition contains flashed srmodels.bin;
// if empty, runs standalone "Hey Neko" gracefully with zero crash.
bool start();

// Returns true if offline voice engine is running.
bool isRunning();

// Returns true during the ~5.7s listening window right after wake-word detection.
bool isListening();

// Immediately exits MultiNet listening mode (e.g. when roof touch or safety interrupts)
// so wheels unfreeze immediately and wake-word detection resets cleanly on Core 0.
void cancelListening();

}  // namespace VoiceCommands

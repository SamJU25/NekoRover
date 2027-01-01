#pragma once
#include <stdint.h>

namespace VoiceCommands {

// Starts offline on-device WakeNet ("Hi ESP") + MultiNet (10 pet commands)
// fed from the shared echo-gated INMP441 I2S0 stream.
// Safely checks whether the "model" flash partition contains flashed srmodels.bin;
// if empty, disables gracefully with zero crash.
bool start();

// Returns true if ESP-SR offline voice engine is running.
bool isRunning();

// Returns true during the ~5.7s listening window right after wake-word detection.
bool isListening();

}  // namespace VoiceCommands

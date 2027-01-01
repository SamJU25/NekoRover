#pragma once
#include <stdint.h>

namespace PersonDetectorAi {

// Lazily initializes TensorFlow Lite Micro int8 MobileNetV1 person_detect model
// with its 192 KB tensor arena allocated strictly in Octal PSRAM (0 B internal SRAM).
bool init();

// Returns true if TFLite Micro interpreter is ready.
bool isReady();

// Fast (~0.8 ms) center-crop + 96x96 int8 grayscale copy from 160x120 RGB565 into input tensor.
// Call while holding camera framebuffer, then release fb + mutex BEFORE calling runInference()!
bool prepareInputFromRgb565(const uint8_t* rgb565_160x120);

// Runs ESP32-S3 SIMD-accelerated int8 MobileNetV1 inference on the prepared input tensor.
// Returns true if a real human is detected (person_score > no_person_score && person_score > 10).
bool runInference(int8_t& out_person_score, int8_t& out_no_person_score);

}  // namespace PersonDetectorAi

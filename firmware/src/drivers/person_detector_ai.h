#pragma once
#include <stdint.h>

namespace PersonDetectorAi {

// Lazily initializes TensorFlow Lite Micro int8 MobileNetV1 person_detect model
// with its 144 KB tensor arena allocated strictly in Octal PSRAM (0 B internal SRAM).
bool init();

// Returns true if TFLite Micro interpreter is ready.
bool isReady();

// Runs ESP32-S3 SIMD-accelerated int8 MobileNetV1 inference on a 160x120 big-endian RGB565 frame.
// Returns true if a real human is detected (person_score > no_person_score && person_score > 10).
bool detectRgb565(const uint8_t* rgb565_160x120, int8_t& out_person_score, int8_t& out_no_person_score);

}  // namespace PersonDetectorAi

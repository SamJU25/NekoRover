#include "drivers/person_detector_ai.h"
#include "assets/person_detect_model_data.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <new>

#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/schema/schema_generated.h"

namespace {

constexpr int    kModelW          = 96;
constexpr int    kModelH          = 96;
constexpr size_t kTensorArenaSize = 192u * 1024u;  // 192 KB in Octal PSRAM (generous ESP-NN SIMD headroom, 0 B internal SRAM!)
constexpr uint32_t kRetryMinMs    = 5000u;
constexpr uint32_t kRetryMaxMs    = 60000u;

uint8_t*                           g_arena          = nullptr;
tflite::MicroMutableOpResolver<5>* g_resolver       = nullptr;
tflite::MicroInterpreter*          g_interpreter    = nullptr;
TfLiteTensor*                      g_input          = nullptr;
TfLiteTensor*                      g_output         = nullptr;
bool                               g_ready          = false;
bool                               g_init_attempted = false;
bool                               g_permanent_fail = false;
uint32_t                           g_next_retry_ms  = 0;
uint32_t                           g_retry_delay_ms = kRetryMinMs;

void cleanupInitFailure() {
    delete g_interpreter;
    delete g_resolver;
    if (g_arena) heap_caps_free(g_arena);
    g_interpreter = nullptr;
    g_resolver    = nullptr;
    g_arena       = nullptr;
    g_input       = nullptr;
    g_output      = nullptr;
}

void scheduleInitRetry() {
    g_next_retry_ms = millis() + g_retry_delay_ms;
    if (g_retry_delay_ms < kRetryMaxMs) {
        const uint32_t doubled = g_retry_delay_ms * 2u;
        g_retry_delay_ms = (doubled > kRetryMaxMs) ? kRetryMaxMs : doubled;
    }
}

}  // namespace

namespace PersonDetectorAi {

bool init() {
    if (g_ready) return true;
    if (g_permanent_fail) return false;
    if (g_init_attempted && static_cast<int32_t>(millis() - g_next_retry_ms) < 0) return false;
    g_init_attempted = true;

    const tflite::Model* model = tflite::GetModel(g_person_detect_model_data);
    if (!model || model->version() != TFLITE_SCHEMA_VERSION) {
        Serial.println("[AI] TFLite person_detect schema mismatch!");
        g_permanent_fail = true;
        return false;
    }

    g_arena = static_cast<uint8_t*>(
        heap_caps_aligned_alloc(16, kTensorArenaSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_arena) {
        Serial.println("[AI] PSRAM tensor arena allocation failed! Will retry.");
        scheduleInitRetry();
        return false;
    }

    g_resolver = new (std::nothrow) tflite::MicroMutableOpResolver<5>();
    if (!g_resolver) {
        cleanupInitFailure();
        scheduleInitRetry();
        return false;
    }
    g_resolver->AddAveragePool2D();
    g_resolver->AddConv2D();
    g_resolver->AddDepthwiseConv2D();
    g_resolver->AddReshape();
    g_resolver->AddSoftmax();

    g_interpreter = new (std::nothrow) tflite::MicroInterpreter(
        model, *g_resolver, g_arena, kTensorArenaSize);
    if (!g_interpreter || g_interpreter->AllocateTensors() != kTfLiteOk) {
        Serial.println("[AI] TFLite AllocateTensors() failed! Will retry.");
        cleanupInitFailure();
        scheduleInitRetry();
        return false;
    }

    g_input  = g_interpreter->input(0);
    g_output = g_interpreter->output(0);
    if (!g_input || !g_output ||
        g_input->type != kTfLiteInt8 || g_output->type != kTfLiteInt8 ||
        g_input->bytes < static_cast<size_t>(kModelW * kModelH) || g_output->bytes < 2u) {
        Serial.println("[AI] Unexpected TFLite input/output tensor shape or type!");
        cleanupInitFailure();
        g_permanent_fail = true;
        return false;
    }

    g_ready          = true;
    g_init_attempted = false;
    g_retry_delay_ms = kRetryMinMs;
    Serial.printf("[AI] Offline TFLite Micro person_detect ready! Arena: %u KB PSRAM (used %u B)\n",
                  static_cast<unsigned>(kTensorArenaSize / 1024u),
                  static_cast<unsigned>(g_interpreter->arena_used_bytes()));
    return true;
}

bool isReady() {
    return g_ready;
}

bool prepareInputFromRgb565(const uint8_t* rgb565_160x120) {
    if (!g_ready || !rgb565_160x120) return false;

    // Center-crop 120x120 from 160x120 (x offset = 20) and downsample to 96x96 int8 grayscale (y - 128)
    int8_t* dst = g_input->data.int8;
    for (int dy = 0; dy < kModelH; ++dy) {
        const int      sy  = (dy * 120) / kModelH;
        const uint8_t* row = rgb565_160x120 + (static_cast<size_t>(sy) * 160u) * 2u;
        for (int dx = 0; dx < kModelW; ++dx) {
            const int      sx  = 20 + (dx * 120) / kModelW;
            const size_t   off = static_cast<size_t>(sx) * 2u;
            const uint16_t p16 = (static_cast<uint16_t>(row[off]) << 8) | row[off + 1u];
            const int      r   = ((p16 >> 11) & 0x1F) << 3;
            const int      g   = ((p16 >> 5) & 0x3F) << 2;
            const int      b   = (p16 & 0x1F) << 3;
            const int      y   = (77 * r + 150 * g + 29 * b) >> 8;
            dst[dy * kModelW + dx] = static_cast<int8_t>(y - 128);
        }
    }
    return true;
}

bool runInference(int8_t& out_person_score, int8_t& out_no_person_score) {
    out_person_score    = -128;
    out_no_person_score = 127;
    if (!g_ready) return false;

    if (g_interpreter->Invoke() != kTfLiteOk) {
        return false;
    }

    out_no_person_score = g_output->data.int8[0];
    out_person_score    = g_output->data.int8[1];
    return (out_person_score > out_no_person_score) && (out_person_score > 10);
}

}  // namespace PersonDetectorAi

#include "drivers/hey_neko_wakeword.h"
#include "assets/hey_neko_model_data.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <frontend.h>
#include <frontend_util.h>
#include <new>
#include <string.h>

#include "tensorflow/lite/micro/micro_allocator.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/micro/micro_resource_variable.h"
#include "tensorflow/lite/schema/schema_generated.h"

namespace {

constexpr uint32_t kSampleRateHz       = 16000u;
constexpr uint8_t  kFeatureSize        = 40u;
constexpr uint8_t  kFeatureDurationMs  = 30u;
constexpr uint8_t  kFeatureStepMs      = 10u;
constexpr size_t   kTensorArenaSize    = 96u * 1024u;  // 96 KB in Octal PSRAM (headroom for MixedNet)
constexpr size_t   kVarArenaSize       = 32u * 1024u;  // 32 KB in Octal PSRAM for streaming state vars
constexpr size_t   kSlidingWindowSize  = 5u;
constexpr uint8_t  kProbCutoff         = 217u;         // ~0.85 probability threshold (0..255)
constexpr uint32_t kCooldownMs         = 1500u;
constexpr int      kMinIgnoreWindows   = 8;            // Ignore initial streaming warm-up frames

FrontendConfig                     g_fe_cfg{};
FrontendState                      g_fe_state{};
bool                               g_fe_ready       = false;
uint8_t*                           g_tensor_arena   = nullptr;
uint8_t*                           g_var_arena      = nullptr;
tflite::MicroAllocator*            g_var_alloc      = nullptr;
tflite::MicroResourceVariables*    g_res_vars       = nullptr;
tflite::MicroMutableOpResolver<20>* g_resolver      = nullptr;
tflite::MicroInterpreter*          g_interpreter    = nullptr;
TfLiteTensor*                      g_input          = nullptr;
TfLiteTensor*                      g_output         = nullptr;
int                                g_stride_frames  = 3;
int                                g_stride_pos     = 0;
uint8_t                            g_prob_ring[kSlidingWindowSize]{};
size_t                             g_prob_idx       = 0;
int                                g_warmup_left    = kMinIgnoreWindows;
uint32_t                           g_cooldown_until = 0;
bool                               g_ready          = false;

// Small leftover sample buffer so arbitrary PCM chunk sizes feed 10 ms slices cleanly
int16_t                            g_pcm_buf[512];
size_t                             g_pcm_fill       = 0;

void cleanup() {
    if (g_fe_ready) {
        FrontendFreeStateContents(&g_fe_state);
        g_fe_ready = false;
    }
    delete g_interpreter;
    delete g_resolver;
    if (g_tensor_arena) heap_caps_free(g_tensor_arena);
    if (g_var_arena) heap_caps_free(g_var_arena);
    g_interpreter  = nullptr;
    g_resolver     = nullptr;
    g_var_alloc    = nullptr;
    g_res_vars     = nullptr;
    g_tensor_arena = nullptr;
    g_var_arena    = nullptr;
    g_input        = nullptr;
    g_output       = nullptr;
    g_ready        = false;
}

bool registerStreamingOps(tflite::MicroMutableOpResolver<20>& r) {
    if (r.AddCallOnce() != kTfLiteOk) return false;
    if (r.AddVarHandle() != kTfLiteOk) return false;
    if (r.AddReshape() != kTfLiteOk) return false;
    if (r.AddReadVariable() != kTfLiteOk) return false;
    if (r.AddStridedSlice() != kTfLiteOk) return false;
    if (r.AddConcatenation() != kTfLiteOk) return false;
    if (r.AddAssignVariable() != kTfLiteOk) return false;
    if (r.AddConv2D() != kTfLiteOk) return false;
    if (r.AddMul() != kTfLiteOk) return false;
    if (r.AddAdd() != kTfLiteOk) return false;
    if (r.AddMean() != kTfLiteOk) return false;
    if (r.AddFullyConnected() != kTfLiteOk) return false;
    if (r.AddLogistic() != kTfLiteOk) return false;
    if (r.AddQuantize() != kTfLiteOk) return false;
    if (r.AddDepthwiseConv2D() != kTfLiteOk) return false;
    if (r.AddAveragePool2D() != kTfLiteOk) return false;
    if (r.AddMaxPool2D() != kTfLiteOk) return false;
    if (r.AddPad() != kTfLiteOk) return false;
    if (r.AddPack() != kTfLiteOk) return false;
    if (r.AddSplitV() != kTfLiteOk) return false;
    return true;
}

bool pushFeatureSlice(const int8_t feat[kFeatureSize]) {
    int8_t* dst = g_input->data.int8 + (g_stride_pos * kFeatureSize);
    memcpy(dst, feat, kFeatureSize);
    ++g_stride_pos;
    if (g_stride_pos < g_stride_frames) {
        return false;
    }
    g_stride_pos = 0;

    if (g_interpreter->Invoke() != kTfLiteOk) {
        return false;
    }

    uint8_t prob = 0;
    if (g_output->type == kTfLiteUInt8) {
        prob = g_output->data.uint8[0];
    } else if (g_output->type == kTfLiteInt8) {
        const int v = static_cast<int>(g_output->data.int8[0]) + 128;
        prob = static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
    } else if (g_output->type == kTfLiteFloat32) {
        const int v = static_cast<int>(g_output->data.f[0] * 255.0f + 0.5f);
        prob = static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
    }

    g_prob_ring[g_prob_idx] = prob;
    g_prob_idx              = (g_prob_idx + 1u) % kSlidingWindowSize;

    if (g_warmup_left > 0) {
        --g_warmup_left;
        return false;
    }

    const uint32_t now_ms = millis();
    if (g_cooldown_until != 0u && static_cast<int32_t>(now_ms - g_cooldown_until) < 0) {
        return false;
    }

    uint32_t sum = 0;
    for (size_t i = 0; i < kSlidingWindowSize; ++i) {
        sum += g_prob_ring[i];
    }
    if (sum > static_cast<uint32_t>(kProbCutoff) * kSlidingWindowSize) {
        g_cooldown_until = now_ms + kCooldownMs;
        memset(g_prob_ring, 0, sizeof(g_prob_ring));
        return true;
    }
    return false;
}

}  // namespace

namespace HeyNekoWakeword {

bool init() {
    if (g_ready) return true;

    // 1. Configure exact microWakeWord audio frontend (matches pymicro-features bit-for-bit)
    FrontendFillConfigWithDefaults(&g_fe_cfg);
    g_fe_cfg.window.size_ms                           = kFeatureDurationMs;
    g_fe_cfg.window.step_size_ms                      = kFeatureStepMs;
    g_fe_cfg.filterbank.num_channels                  = kFeatureSize;
    g_fe_cfg.filterbank.lower_band_limit              = 125.0f;
    g_fe_cfg.filterbank.upper_band_limit              = 7500.0f;
    g_fe_cfg.noise_reduction.smoothing_bits           = 10;
    g_fe_cfg.noise_reduction.even_smoothing           = 0.025f;
    g_fe_cfg.noise_reduction.odd_smoothing            = 0.06f;
    g_fe_cfg.noise_reduction.min_signal_remaining     = 0.05f;
    g_fe_cfg.pcan_gain_control.enable_pcan            = 1;
    g_fe_cfg.pcan_gain_control.strength               = 0.95f;
    g_fe_cfg.pcan_gain_control.offset                 = 80.0f;
    g_fe_cfg.pcan_gain_control.gain_bits              = 21;
    g_fe_cfg.log_scale.enable_log                     = 1;
    g_fe_cfg.log_scale.scale_shift                    = 6;

    if (!FrontendPopulateState(&g_fe_cfg, &g_fe_state, kSampleRateHz)) {
        Serial.println("[WAKE] FrontendPopulateState failed!");
        return false;
    }
    g_fe_ready = true;

    // 2. Load TFLite streaming model + PSRAM arenas
    const tflite::Model* model = tflite::GetModel(g_hey_neko_model_data);
    if (!model || model->version() != TFLITE_SCHEMA_VERSION) {
        Serial.println("[WAKE] hey_neko.tflite schema mismatch!");
        cleanup();
        return false;
    }

    g_tensor_arena = static_cast<uint8_t*>(
        heap_caps_aligned_alloc(16, kTensorArenaSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    g_var_arena = static_cast<uint8_t*>(
        heap_caps_aligned_alloc(16, kVarArenaSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_tensor_arena || !g_var_arena) {
        Serial.println("[WAKE] PSRAM arena alloc failed!");
        cleanup();
        return false;
    }

    g_var_alloc = tflite::MicroAllocator::Create(g_var_arena, kVarArenaSize);
    g_res_vars  = g_var_alloc ? tflite::MicroResourceVariables::Create(g_var_alloc, 20) : nullptr;
    g_resolver  = new (std::nothrow) tflite::MicroMutableOpResolver<20>();
    if (!g_res_vars || !g_resolver || !registerStreamingOps(*g_resolver)) {
        Serial.println("[WAKE] TFLite resolver/resource vars init failed!");
        cleanup();
        return false;
    }

    g_interpreter = new (std::nothrow) tflite::MicroInterpreter(
        model, *g_resolver, g_tensor_arena, kTensorArenaSize, g_res_vars);
    if (!g_interpreter || g_interpreter->AllocateTensors() != kTfLiteOk) {
        Serial.println("[WAKE] TFLite AllocateTensors() failed!");
        cleanup();
        return false;
    }

    g_input  = g_interpreter->input(0);
    g_output = g_interpreter->output(0);
    const bool valid_out_type =
        g_output && (g_output->type == kTfLiteUInt8 ||
                     g_output->type == kTfLiteInt8 ||
                     g_output->type == kTfLiteFloat32) &&
        g_output->bytes >= 1u;
    if (!g_input || !valid_out_type || g_input->type != kTfLiteInt8 ||
        g_input->dims->size != 3 || g_input->dims->data[2] != kFeatureSize) {
        Serial.println("[WAKE] Unexpected hey_neko input/output tensor shape or type!");
        cleanup();
        return false;
    }

    g_stride_frames = g_input->dims->data[1];
    if (g_stride_frames < 1 || g_stride_frames > 8 ||
        g_input->bytes < static_cast<size_t>(g_stride_frames) * kFeatureSize) {
        Serial.println("[WAKE] hey_neko input tensor byte size mismatch!");
        cleanup();
        return false;
    }

    reset();
    g_ready = true;
    Serial.printf("[WAKE] Offline 'Hey Neko' microWakeWord ready! Stride=%d, Arena=%u B PSRAM\n",
                  g_stride_frames, static_cast<unsigned>(g_interpreter->arena_used_bytes()));
    return true;
}

bool isReady() {
    return g_ready;
}

void reset() {
    g_stride_pos  = 0;
    g_prob_idx    = 0;
    g_pcm_fill    = 0;
    g_warmup_left = kMinIgnoreWindows;
    memset(g_prob_ring, 0, sizeof(g_prob_ring));
    if (g_fe_ready) {
        FrontendReset(&g_fe_state);
    }
    if (g_interpreter) {
        g_interpreter->Reset();
    }
}

bool processAudio(const int16_t* pcm, size_t num_samples) {
    if (!g_ready || !pcm || num_samples == 0u) return false;

    bool triggered = false;
    size_t offset  = 0;
    while (offset < num_samples) {
        const size_t space = (sizeof(g_pcm_buf) / sizeof(g_pcm_buf[0])) - g_pcm_fill;
        const size_t copy  = (num_samples - offset < space) ? (num_samples - offset) : space;
        if (copy == 0u) {
            g_pcm_fill = 0u;
            break;
        }
        memcpy(g_pcm_buf + g_pcm_fill, pcm + offset, copy * sizeof(int16_t));
        g_pcm_fill += copy;
        offset     += copy;

        while (g_pcm_fill >= 160u) {
            size_t processed = 0;
            const FrontendOutput fe_out = FrontendProcessSamples(&g_fe_state, g_pcm_buf, g_pcm_fill, &processed);
            if (processed > 0u) {
                if (processed < g_pcm_fill) {
                    memmove(g_pcm_buf, g_pcm_buf + processed, (g_pcm_fill - processed) * sizeof(int16_t));
                }
                g_pcm_fill -= processed;
            }
            if (fe_out.size == kFeatureSize) {
                // Exact ESPHome microWakeWord int8 scaling: (val * 256 + 333) / 666 - 128
                int8_t feat[kFeatureSize];
                for (size_t i = 0; i < kFeatureSize; ++i) {
                    int32_t v = ((static_cast<int32_t>(fe_out.values[i]) * 256) + 333) / 666 - 128;
                    if (v < -128) v = -128;
                    if (v > 127) v = 127;
                    feat[i] = static_cast<int8_t>(v);
                }
                if (pushFeatureSlice(feat)) {
                    triggered = true;
                }
            }
            if (processed == 0u) break;
        }
    }
    return triggered;
}

}  // namespace HeyNekoWakeword

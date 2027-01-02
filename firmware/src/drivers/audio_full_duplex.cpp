#include "drivers/audio_full_duplex.h"
#include "config/pins.h"
#include "core/shared_state.h"
#include "drivers/motor_drv8833.h"

#include <Arduino.h>
#include <atomic>
#include <driver/i2s_std.h>
#include <esp_heap_caps.h>
#include <freertos/stream_buffer.h>
#include <math.h>
#include <string.h>

namespace {

constexpr uint32_t kSampleRate     = 16000;
constexpr size_t   kBlockSamples   = 256;   // 16 ms per DMA block
constexpr float    kTwoPi          = 6.283185307f;
constexpr uint32_t kEchoTailMs     = 160u;  // 160 ms covers 64 ms TX DMA pipeline + acoustic decay
constexpr float    kHardGainCap    = 0.85f; // Protects 5V rail from 3W speaker spikes

i2s_chan_handle_t   g_tx_chan   = nullptr;
i2s_chan_handle_t   g_rx_chan   = nullptr;
StreamBufferHandle_t g_voice_sb = nullptr;
std::atomic<bool>   g_ducking{false};
std::atomic<bool>   g_tx_gated{false};
std::atomic<bool>   g_voice_tap{false};
std::atomic<bool>   g_mic_stream_on{false};
std::atomic<bool>   g_tts_clear_req{false};
std::atomic<bool>   g_mic_clear_req{false};
std::atomic<bool>   g_bridge_ready{false};

// Lock-free SPSC ring buffers in 8 MB Octal PSRAM (0 B internal SRAM!) for Live TTS & Mic Bridge
constexpr size_t    kAudioRingMask = 8191u;  // 8192 int16 samples = 16 KB = 512 ms @ 16 kHz
struct PsramPcmRing {
    int16_t*            buf = nullptr;
    std::atomic<size_t> head{0};
    std::atomic<size_t> tail{0};

    bool init() {
        if (!buf) {
            buf = static_cast<int16_t*>(
                heap_caps_calloc(kAudioRingMask + 1u, sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        }
        return buf != nullptr;
    }
    void clear() {
        tail.store(head.load(std::memory_order_acquire), std::memory_order_release);
    }
    size_t write(const int16_t* src, size_t n) {
        if (!buf || !src || n == 0) return 0;
        size_t h = head.load(std::memory_order_relaxed);
        const size_t t = tail.load(std::memory_order_acquire);
        size_t free_sp = kAudioRingMask - ((h - t) & kAudioRingMask);
        if (n > free_sp) n = free_sp;
        for (size_t i = 0; i < n; ++i) {
            buf[h & kAudioRingMask] = src[i];
            ++h;
        }
        head.store(h, std::memory_order_release);
        return n;
    }
    size_t read(int16_t* dst, size_t n) {
        if (!buf || !dst || n == 0) return 0;
        const size_t h = head.load(std::memory_order_acquire);
        size_t t = tail.load(std::memory_order_relaxed);
        size_t avail = (h - t) & kAudioRingMask;
        if (n > avail) n = avail;
        for (size_t i = 0; i < n; ++i) {
            dst[i] = buf[t & kAudioRingMask];
            ++t;
        }
        tail.store(t, std::memory_order_release);
        return n;
    }
    size_t available() const {
        return (head.load(std::memory_order_acquire) - tail.load(std::memory_order_relaxed)) & kAudioRingMask;
    }
};

PsramPcmRing g_tts_ring;
PsramPcmRing g_mic_ring;

// =============================================================================
// 1. Procedural EMO / Anki Vector Voice Synthesizer (Zero SD Card!)
// =============================================================================
struct VoiceSegment {
    float    f0_hz;
    float    f1_hz;
    uint16_t dur_ms;
    float    fm_hz;      // Vibrato/warble rate (Hz)
    float    fm_depth;   // Vibrato depth (Hz)
    float    am_hz;      // Purr/grumble AM rate (Hz)
    float    am_depth;   // 0..1
    float    noise_mix;  // 0..1 breathy/gasp noise blend
    uint8_t  wave_type;  // 0=sine, 1=triangle, 2=soft-saw
};

struct SynthState {
    VoiceSegment segs[4]{};
    uint8_t      seg_count    = 0;
    uint8_t      seg_idx      = 0;
    uint32_t     seg_sample   = 0;
    uint32_t     seg_total    = 0;
    float        phase        = 0.0f;
    float        fm_phase     = 0.0f;
    float        am_phase     = 0.0f;
    float        noise_lp     = 0.0f;
    uint32_t     rng          = 0x71A2B3C4u;
    float        pitch_scale  = 1.0f;
    bool         active       = false;
};

SynthState g_synth;

inline float nextNoise(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return (static_cast<float>(s & 0xFFFFu) / 32767.5f) - 1.0f;
}

void loadCue(AudioCueId id, float jitter) {
    g_synth.seg_count   = 0;
    g_synth.seg_idx     = 0;
    g_synth.seg_sample  = 0;
    g_synth.pitch_scale = (jitter < 0.85f) ? 0.85f : ((jitter > 1.15f) ? 1.15f : jitter);

    auto addSeg = [&](float f0, float f1, uint16_t ms, float fm_hz = 0.0f, float fm_d = 0.0f,
                      float am_hz = 0.0f, float am_d = 0.0f, float n_mix = 0.0f, uint8_t w = 0) {
        if (g_synth.seg_count < 4) {
            g_synth.segs[g_synth.seg_count++] = {f0, f1, ms, fm_hz, fm_d, am_hz, am_d, n_mix, w};
        }
    };

    switch (id) {
        case AudioCueId::WakeChirp:
            addSeg(340, 560, 110, 10, 18);
            addSeg(0, 0, 35);
            addSeg(520, 740, 120, 12, 22);
            break;
        case AudioCueId::HappyPurr:
            // Classic warm 26 Hz purr + cute rising coo
            addSeg(112, 118, 320, 0, 0, 26, 0.72f, 0.15f, 1);
            addSeg(480, 700, 140, 11, 20, 0, 0, 0.05f, 0);
            break;
        case AudioCueId::ExcitedChirp:
            addSeg(560, 880, 85, 14, 24);
            addSeg(0, 0, 30);
            addSeg(820, 1280, 110, 16, 28);
            break;
        case AudioCueId::CuriousWarble:
            addSeg(490, 640, 95, 10, 15);
            addSeg(640, 580, 90, 12, 18);
            break;
        case AudioCueId::StartledGasp:
            addSeg(680, 1600, 95, 0, 0, 0, 0, 0.45f, 0);
            addSeg(0, 0, 25);
            addSeg(950, 1420, 80, 18, 35, 0, 0, 0.15f, 0);
            break;
        case AudioCueId::GrumpyGrumble:
            addSeg(245, 150, 230, 0, 0, 18, 0.55f, 0.12f, 2);
            break;
        case AudioCueId::SleepyYawn:
            addSeg(580, 250, 360, 5, 10, 0, 0, 0.30f, 0);
            break;
        case AudioCueId::AffectionSigh:
            addSeg(520, 430, 240, 7, 12, 0, 0, 0.22f, 0);
            break;
        case AudioCueId::DizzyWhimper:
            addSeg(640, 310, 320, 15, 45, 0, 0, 0.08f, 1);
            break;
        case AudioCueId::ListeningHmm:
            // Short 70 ms acknowledgment chirp so MultiNet isn't echo-gated for 300 ms!
            addSeg(460, 720, 70, 9, 14);
            break;
        case AudioCueId::ShutterClick:
            addSeg(1800, 400, 28, 0, 0, 0, 0, 0.80f, 2);
            break;
        case AudioCueId::LowBatteryChime:
            addSeg(520, 440, 120);
            addSeg(440, 310, 180);
            break;
        case AudioCueId::PairingChime:
            addSeg(660, 660, 80);
            addSeg(0, 0, 35);
            addSeg(880, 990, 120);
            break;
        case AudioCueId::ResetBeep:
            addSeg(1000, 1000, 70);
            break;
        default:
            break;
    }

    if (g_synth.seg_count > 0) {
        g_synth.seg_total = (static_cast<uint32_t>(g_synth.segs[0].dur_ms) * kSampleRate) / 1000u;
        g_synth.active    = true;
    }
}

void renderSynthBlock(int32_t* out_32bit, size_t count, float gain) {
    if (!g_synth.active || gain <= 0.001f) {
        memset(out_32bit, 0, count * sizeof(int32_t));
        if (gain <= 0.001f) g_synth.active = false;
        return;
    }

    constexpr uint32_t kFadeSamples = 80u;  // 5 ms fade-in/out (zero speaker clicks!)

    for (size_t i = 0; i < count; ++i) {
        if (!g_synth.active) {
            out_32bit[i] = 0;
            continue;
        }
        const VoiceSegment& seg = g_synth.segs[g_synth.seg_idx];
        const float         u   = (g_synth.seg_total > 0)
                                      ? (static_cast<float>(g_synth.seg_sample) / static_cast<float>(g_synth.seg_total))
                                      : 1.0f;

        float sample = 0.0f;
        if (seg.f0_hz > 1.0f || seg.noise_mix > 0.01f) {
            float freq = (seg.f0_hz + (seg.f1_hz - seg.f0_hz) * u) * g_synth.pitch_scale;
            if (seg.fm_hz > 0.1f) {
                g_synth.fm_phase += (kTwoPi * seg.fm_hz) / kSampleRate;
                if (g_synth.fm_phase >= kTwoPi) g_synth.fm_phase -= kTwoPi;
                freq += sinf(g_synth.fm_phase) * seg.fm_depth;
            }
            if (freq < 30.0f) freq = 30.0f;

            g_synth.phase += (kTwoPi * freq) / kSampleRate;
            if (g_synth.phase >= kTwoPi) g_synth.phase -= kTwoPi;

            float osc = 0.0f;
            if (seg.wave_type == 0) {
                // Layered 2nd harmonic gives warm EMO/Vector vocal timbre instead of bare sine beep!
                osc = 0.78f * sinf(g_synth.phase) + 0.22f * sinf(2.0f * g_synth.phase);
            } else if (seg.wave_type == 1) {
                osc = (2.0f / 3.1415926f) * asinf(sinf(g_synth.phase));
            } else {
                // Soft saw-triangle hybrid for cute grumpy grumbles
                const float tri = (2.0f / 3.1415926f) * asinf(sinf(g_synth.phase));
                const float saw = (g_synth.phase / 3.1415926f) - 1.0f;
                osc             = 0.6f * tri + 0.4f * saw;
            }

            if (seg.noise_mix > 0.01f) {
                const float n    = nextNoise(g_synth.rng);
                g_synth.noise_lp = g_synth.noise_lp * 0.72f + n * 0.28f;
                osc              = osc * (1.0f - seg.noise_mix) + g_synth.noise_lp * seg.noise_mix;
            }

            if (seg.am_hz > 0.1f) {
                g_synth.am_phase += (kTwoPi * seg.am_hz) / kSampleRate;
                if (g_synth.am_phase >= kTwoPi) g_synth.am_phase -= kTwoPi;
                const float mod = 1.0f - seg.am_depth * (0.5f + 0.5f * sinf(g_synth.am_phase));
                osc *= mod;
            }

            // 5 ms smooth fade-in / fade-out envelope
            float env = 1.0f;
            if (g_synth.seg_sample < kFadeSamples) {
                env = static_cast<float>(g_synth.seg_sample) / static_cast<float>(kFadeSamples);
            } else if (g_synth.seg_total > kFadeSamples && g_synth.seg_sample > (g_synth.seg_total - kFadeSamples)) {
                env = static_cast<float>(g_synth.seg_total - g_synth.seg_sample) / static_cast<float>(kFadeSamples);
            }
            sample = osc * env * gain;
        }

        if (sample > 0.95f) sample = 0.95f;
        if (sample < -0.95f) sample = -0.95f;
        // Pack signed 16-bit into upper 16 bits of 32-bit I2S Philips slot (unsigned shift avoids UB)
        const int32_t pcm16 = static_cast<int32_t>(sample * 32000.0f);
        out_32bit[i]        = static_cast<int32_t>(static_cast<uint32_t>(pcm16) << 16);

        ++g_synth.seg_sample;
        if (g_synth.seg_sample >= g_synth.seg_total) {
            ++g_synth.seg_idx;
            g_synth.seg_sample = 0;
            if (g_synth.seg_idx >= g_synth.seg_count) {
                g_synth.active = false;
            } else {
                g_synth.seg_total = (static_cast<uint32_t>(g_synth.segs[g_synth.seg_idx].dur_ms) * kSampleRate) / 1000u;
            }
        }
    }
}

// =============================================================================
// 2. Core 0 Full-Duplex Audio + INMP441 Mic DSP Task
// =============================================================================
void audioFullDuplexTask(void* /*param*/) {
    int32_t* tx_buf = static_cast<int32_t*>(
        heap_caps_malloc(kBlockSamples * sizeof(int32_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    int32_t* rx_buf = static_cast<int32_t*>(
        heap_caps_malloc(kBlockSamples * sizeof(int32_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    int16_t* pcm16_tap = static_cast<int16_t*>(
        heap_caps_malloc(kBlockSamples * sizeof(int16_t), MALLOC_CAP_INTERNAL));

    if (!tx_buf || !rx_buf || !pcm16_tap) {
        Serial.println("[FATAL] Audio DMA buffer allocation failed!");
        if (tx_buf) heap_caps_free(tx_buf);
        if (rx_buf) heap_caps_free(rx_buf);
        if (pcm16_tap) heap_caps_free(pcm16_tap);
        vTaskDelete(nullptr);
        return;
    }

    float    dc_prev_x       = 0.0f;
    float    dc_prev_y       = 0.0f;
    float    noise_floor_rms = 180.0f;
    uint32_t last_tx_ms      = 0;
    bool     has_tx          = false;
    uint32_t last_mot_ms     = 0;
    bool     has_mot         = false;
    uint32_t last_clap_ms    = 0;
    bool     clap_armed      = false;
    uint32_t last_startle_ms = 0;
    uint32_t last_beat_ms    = 0;
    uint32_t vad_since_ms    = 0;

    AudioSenseSnapshot sense{};

    while (true) {
        const uint32_t   now_ms = millis();
        const NekoConfig cfg    = g_state.config.read();

        // 1. Peek queue: interrupt idle synth immediately for StartledGasp / ResetBeep / ListeningHmm!
        AudioCueEvent ev{};
        if (EventQueues::peekAudioCue(ev)) {
            const bool high_prio = (ev.id == AudioCueId::StartledGasp ||
                                    ev.id == AudioCueId::ResetBeep ||
                                    ev.id == AudioCueId::ListeningHmm);
            if (!g_synth.active || high_prio) {
                EventQueues::recvAudioCue(ev);
                if (ev.id != AudioCueId::None) {
                    loadCue(ev.id, ev.pitch_jitter);
                }
            }
        }

        // 2. Render TX block (Live TTS drains unconditionally even when muted -> zero 170s deadlock!)
        if (g_tts_clear_req.exchange(false)) {
            g_tts_ring.clear();
        }
        float gain = cfg.audio_mute ? 0.0f : (static_cast<float>(cfg.audio_volume) * 0.0085f);
        if (gain > kHardGainCap) gain = kHardGainCap;
        if (g_ducking.load()) gain *= 0.50f;

        bool playing_now = false;
        if (g_tts_ring.available() > 0) {
            // Reuse heap-allocated pcm16_tap (unused until step 4 RX!) -> 0 extra stack!
            const size_t got = g_tts_ring.read(pcm16_tap, kBlockSamples);
            if (gain > 0.001f) {
                for (size_t i = 0; i < kBlockSamples; ++i) {
                    float s = (i < got) ? (static_cast<float>(pcm16_tap[i]) * gain) : 0.0f;
                    if (s > 30400.0f) s = 30400.0f;
                    if (s < -30400.0f) s = -30400.0f;
                    tx_buf[i] = static_cast<int32_t>(static_cast<uint32_t>(static_cast<int32_t>(s)) << 16);
                }
                playing_now = true;
            } else {
                memset(tx_buf, 0, kBlockSamples * sizeof(int32_t));
            }
            g_synth.active = false;
        } else {
            playing_now = g_synth.active && (gain > 0.001f);
            renderSynthBlock(tx_buf, kBlockSamples, gain);
        }
        if (playing_now) {
            last_tx_ms = now_ms;
            has_tx     = true;
        }
        const bool tx_gated = playing_now || (has_tx && ((now_ms - last_tx_ms) < kEchoTailMs));
        g_tx_gated.store(tx_gated);

        // 3. Full-duplex DMA write (TX) & read (RX) — 16 ms cadence
        size_t bytes_written = 0;
        size_t bytes_read    = 0;
        i2s_channel_write(g_tx_chan, tx_buf, kBlockSamples * sizeof(int32_t), &bytes_written, 40);
        i2s_channel_read(g_rx_chan, rx_buf, kBlockSamples * sizeof(int32_t), &bytes_read, 40);

        // 4. INMP441 Mic DSP (DC blocker -> RMS & transient peak -> gated clap/VAD/startle/beat)
        const size_t n_read = bytes_read / sizeof(int32_t);
        if (n_read > 0) {
            const bool tap_on    = g_voice_tap.load() && (g_voice_sb != nullptr);
            const bool mic_st_on = g_mic_stream_on.load();
            double sum_sq = 0.0;
            float  peak   = 0.0f;
            for (size_t i = 0; i < n_read; ++i) {
                // INMP441 outputs 24-bit left-justified in 32-bit slot; shift >> 14 -> ~18-bit range
                const float x = static_cast<float>(rx_buf[i] >> 14);
                const float y = x - dc_prev_x + 0.992f * dc_prev_y;
                dc_prev_x     = x;
                dc_prev_y     = y;
                const float a = fabsf(y);
                if (a > peak) peak = a;
                sum_sq += static_cast<double>(y) * static_cast<double>(y);

                if (tap_on || mic_st_on) {
                    if (tx_gated) {
                        pcm16_tap[i] = 0;  // Echo-gate: silence while speaker chirps or plays TTS!
                    } else {
                        // +24 dB net gain (>> 12) so 65 dB SPL speech at 1m hits WakeNet9 & STT sweet spot!
                        float s = y * 4.0f;
                        if (s > 32767.0f) s = 32767.0f;
                        if (s < -32768.0f) s = -32768.0f;
                        pcm16_tap[i] = static_cast<int16_t>(s);
                    }
                }
            }
            if (tap_on) {
                xStreamBufferSend(g_voice_sb, pcm16_tap, n_read * sizeof(int16_t), 0);
            }
            if (mic_st_on) {
                g_mic_ring.write(pcm16_tap, n_read);
            }

            const float rms = sqrtf(static_cast<float>(sum_sq / static_cast<double>(n_read)));
            sense.rms       = static_cast<uint16_t>(rms > 65535.0f ? 65535.0f : rms);

            const bool mot_now = MotorDrive::isMoving();
            if (mot_now) {
                last_mot_ms = now_ms;
                has_mot     = true;
            }
            const bool motor_gated = mot_now || (has_mot && ((now_ms - last_mot_ms) < 120u));

            if (!tx_gated && !motor_gated) {
                // Track slow ambient noise floor
                if (rms < noise_floor_rms * 1.8f) {
                    noise_floor_rms = noise_floor_rms * 0.985f + rms * 0.015f;
                    if (noise_floor_rms < 80.0f) noise_floor_rms = 80.0f;
                }

                const float clap_thr    = static_cast<float>(cfg.mic_clap_thresh);
                const float startle_thr = clap_thr * 2.2f;

                // Loud startle transient (>2.2x clap threshold, 1.5s cooldown)
                if (peak > startle_thr && (now_ms - last_startle_ms) > 1500u) {
                    last_startle_ms = now_ms;
                    ++sense.startle_seq;
                } else if (peak > clap_thr && rms > noise_floor_rms * 2.4f) {
                    // Double-clap detector (explicit arming prevents false boot/rollover triggers)
                    const uint32_t dt_clap = now_ms - last_clap_ms;
                    if (clap_armed && dt_clap >= 150u && dt_clap <= 450u) {
                        ++sense.clap_seq;
                        clap_armed = false;
                    } else if (!clap_armed || dt_clap > 450u) {
                        clap_armed   = true;
                        last_clap_ms = now_ms;
                    }
                    // Music beat onset (Dance mode, 240 ms minimum beat spacing)
                    if ((now_ms - last_beat_ms) >= 240u) {
                        last_beat_ms = now_ms;
                        ++sense.beat_seq;
                    }
                }

                // Voice Activity Detection (>300 ms sustained speech energy above floor)
                if (rms > noise_floor_rms * 2.1f && rms > 320.0f) {
                    if (vad_since_ms == 0) vad_since_ms = now_ms;
                    sense.vad_active = (now_ms - vad_since_ms) >= 300u;
                } else {
                    vad_since_ms     = 0;
                    sense.vad_active = false;
                }
            } else {
                // Speaker active (+120 ms echo tail): suppress self-triggering!
                vad_since_ms     = 0;
                sense.vad_active = false;
            }

            sense.timestamp_ms = now_ms;
            g_state.audio_sense.write(sense);
        }
    }
}

}  // namespace

namespace AudioFullDuplex {

bool start() {
    // Shared Full-Duplex I2S_NUM_0 (ESP-IDF 5.3 driver/i2s_std.h)
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num      = 4;
    chan_cfg.dma_frame_num     = kBlockSamples;
    chan_cfg.auto_clear        = true;  // Stream zeros when silent (zero speaker clicks!)

    if (i2s_new_channel(&chan_cfg, &g_tx_chan, &g_rx_chan) != ESP_OK) {
        Serial.println("[FATAL] I2S_NUM_0 full-duplex channel creation failed!");
        return false;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(kSampleRate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = static_cast<gpio_num_t>(Pins::I2S_BCLK),
            .ws   = static_cast<gpio_num_t>(Pins::I2S_LRC),
            .dout = static_cast<gpio_num_t>(Pins::I2S_DOUT),
            .din  = static_cast<gpio_num_t>(Pins::I2S_DIN),
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv   = false,
            },
        },
    };
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;  // INMP441 L/R tied GND = Left slot

    bool tx_en = false;
    bool rx_en = false;
    if (i2s_channel_init_std_mode(g_tx_chan, &std_cfg) != ESP_OK ||
        i2s_channel_init_std_mode(g_rx_chan, &std_cfg) != ESP_OK ||
        !(tx_en = (i2s_channel_enable(g_tx_chan) == ESP_OK)) ||
        !(rx_en = (i2s_channel_enable(g_rx_chan) == ESP_OK))) {
        Serial.println("[FATAL] I2S_NUM_0 init/enable failed!");
        if (tx_en) i2s_channel_disable(g_tx_chan);
        if (rx_en) i2s_channel_disable(g_rx_chan);
        i2s_del_channel(g_tx_chan);
        i2s_del_channel(g_rx_chan);
        g_tx_chan = nullptr;
        g_rx_chan = nullptr;
        return false;
    }

    if (!g_voice_sb) {
        // 4096 B = 128 ms of 16 kHz mono 16-bit PCM (trigger level = 512 B = 16 ms)
        g_voice_sb = xStreamBufferCreate(4096, 512);
    }
    const bool tts_ok = g_tts_ring.init();
    const bool mic_ok = g_mic_ring.init();
    g_bridge_ready.store(tts_ok && mic_ok);
    if (!tts_ok || !mic_ok) {
        Serial.println("[WARN] PSRAM audio bridge ring alloc failed; /api/tts and /api/mic disabled.");
    }

    const BaseType_t ok = xTaskCreatePinnedToCore(
        audioFullDuplexTask, "AudioFullDuplex", 6144, nullptr, 5, nullptr, 0);
    if (ok != pdPASS) {
        i2s_channel_disable(g_tx_chan);
        i2s_channel_disable(g_rx_chan);
        i2s_del_channel(g_tx_chan);
        i2s_del_channel(g_rx_chan);
        g_tx_chan = nullptr;
        g_rx_chan = nullptr;
        return false;
    }
    return true;
}

bool playCue(AudioCueId id, float pitch_jitter) {
    return EventQueues::sendAudioCue({id, pitch_jitter});
}

void setDucking(bool duck) {
    g_ducking.store(duck);
}

bool isTxActive() {
    return g_tx_gated.load();
}

void setVoiceTapEnabled(bool enabled) {
    g_voice_tap.store(enabled);
}

size_t readVoicePcm(void* out_buf, size_t target_bytes, uint32_t timeout_ms) {
    if (!g_voice_sb || !out_buf || target_bytes == 0) return 0;
    uint8_t*       dst       = static_cast<uint8_t*>(out_buf);
    size_t         collected = 0;
    const uint32_t deadline  = millis() + timeout_ms;
    while (collected < target_bytes) {
        const int32_t rem = static_cast<int32_t>(deadline - millis());
        if (rem <= 0) break;
        const size_t n = xStreamBufferReceive(
            g_voice_sb, dst + collected, target_bytes - collected, pdMS_TO_TICKS(rem));
        if (n == 0) break;
        collected += n;
    }
    return collected;
}

bool isAudioBridgeReady() {
    return g_bridge_ready.load();
}

size_t writeTtsPcm(const int16_t* samples, size_t count) {
    return g_bridge_ready.load() ? g_tts_ring.write(samples, count) : 0u;
}

void clearTtsPcm() {
    g_tts_clear_req.store(true);
}

void setMicStreamEnabled(bool enabled) {
    if (enabled && !g_mic_stream_on.load()) {
        g_mic_clear_req.store(true);
    }
    g_mic_stream_on.store(enabled);
}

size_t readMicStreamPcm(int16_t* out_samples, size_t max_count) {
    if (!g_bridge_ready.load()) return 0u;
    if (g_mic_clear_req.exchange(false)) {
        g_mic_ring.clear();
    }
    return g_mic_ring.read(out_samples, max_count);
}

}  // namespace AudioFullDuplex

#include "drivers/audio_full_duplex.h"
#include "assets/voice_pack.h"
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
// 1. Formant-Filtered Musical EMO / Anki Vector Voice Synthesizer (Zero SD Card!)
//    Uses exponential pitch S-curves, resonant 2-pole vocal-tract filter, soft ADSR,
//    and pentatonic/major intervals instead of harsh linear microcontroller beeps.
// =============================================================================
struct VoiceSegment {
    float    f0_hz;
    float    f1_hz;
    uint16_t dur_ms;
    float    fm_hz;      // Gentle vocal vibrato rate (Hz)
    float    fm_depth;   // Vibrato depth (Hz, tasteful ~2-3%)
    float    am_hz;      // Purr/trill AM rate (Hz)
    float    am_depth;   // 0..1
    float    noise_mix;  // 0..1 soft breathy air blend
    uint8_t  wave_type;  // 0=warm-vocal, 1=soft-bell, 2=purr-grumble
    float    formant_hz; // Resonant vocal-tract filter cutoff (Hz)
};

struct SynthState {
    VoiceSegment segs[6]{};
    uint8_t      seg_count    = 0;
    uint8_t      seg_idx      = 0;
    uint32_t     seg_sample   = 0;
    uint32_t     seg_total    = 0;
    float        phase        = 0.0f;
    float        fm_phase     = 0.0f;
    float        am_phase     = 0.0f;
    float        noise_lp     = 0.0f;
    float        svf_lp       = 0.0f;  // 2-pole Chamberlin State-Variable Filter (vocal formant)
    float        svf_bp       = 0.0f;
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

// =============================================================================
// 1b. Zero-Alloc 4-bit IMA-ADPCM Voice Pack Player (100% Offline Studio Clips!)
// =============================================================================
static constexpr int8_t kImaIdxTab[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8
};
static constexpr int16_t kImaStepTab[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
    724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
    3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

struct AdpcmPlayer {
    const VoiceAdpcmClip* clip     = nullptr;
    bool                  active   = false;
    int32_t               pred     = 0;
    int32_t               step_idx = 0;
    uint32_t              dec_idx  = 0;
    int16_t               prev_s   = 0;
    int16_t               cur_s    = 0;
    float                 frac_pos = 0.0f;
    float                 rate     = 1.0f;

    int16_t decodeNext() {
        if (!clip || dec_idx >= clip->num_samples) return 0;
        const uint8_t byte   = clip->data[dec_idx >> 1];
        const uint8_t nibble = (dec_idx & 1u) ? (byte >> 4) : (byte & 0x0Fu);
        ++dec_idx;
        const int32_t step = kImaStepTab[step_idx];
        int32_t       diff = step >> 3;
        if (nibble & 4u) diff += step;
        if (nibble & 2u) diff += (step >> 1);
        if (nibble & 1u) diff += (step >> 2);
        pred = (nibble & 8u) ? (pred - diff) : (pred + diff);
        if (pred > 32767) pred = 32767;
        if (pred < -32768) pred = -32768;
        step_idx += kImaIdxTab[nibble];
        if (step_idx < 0) step_idx = 0;
        if (step_idx > 88) step_idx = 88;
        return static_cast<int16_t>(pred);
    }

    void start(VoiceClipId id, float pitch_rate) {
        clip     = &getVoiceClip(id);
        pred     = 0;
        step_idx = 0;
        dec_idx  = 0;
        rate     = (pitch_rate < 0.80f) ? 0.80f : ((pitch_rate > 1.25f) ? 1.25f : pitch_rate);
        prev_s   = 0;
        cur_s    = decodeNext();
        frac_pos = 0.0f;
        active   = (clip && clip->data && clip->num_samples > 0);
    }

    void render(int32_t* out_32bit, size_t count, float gain) {
        if (!active || gain <= 0.001f) {
            memset(out_32bit, 0, count * sizeof(int32_t));
            if (gain <= 0.001f) active = false;
            return;
        }
        for (size_t i = 0; i < count; ++i) {
            if (!active) {
                out_32bit[i] = 0;
                continue;
            }
            const float s = (static_cast<float>(prev_s) + (static_cast<float>(cur_s) - static_cast<float>(prev_s)) * frac_pos) * gain;
            int32_t     v = static_cast<int32_t>(s);
            if (v > 30400) v = 30400;
            if (v < -30400) v = -30400;
            out_32bit[i] = static_cast<int32_t>(static_cast<uint32_t>(v) << 16);
            frac_pos += rate;
            while (frac_pos >= 1.0f) {
                frac_pos -= 1.0f;
                prev_s = cur_s;
                if (dec_idx >= clip->num_samples) {
                    active = false;
                    cur_s  = 0;
                    break;
                }
                cur_s = decodeNext();
            }
        }
    }
};

AdpcmPlayer g_adpcm;

bool mapCueToVoiceClip(AudioCueId id, VoiceClipId& out) {
    switch (id) {
        case AudioCueId::WakeChirp:       out = VoiceClipId::Wake; return true;
        case AudioCueId::HappyPurr:       out = VoiceClipId::HappyPurr; return true;
        case AudioCueId::ExcitedChirp:    out = VoiceClipId::Excited; return true;
        case AudioCueId::CuriousWarble:   out = VoiceClipId::Curious; return true;
        case AudioCueId::StartledGasp:    out = VoiceClipId::Gasp; return true;
        case AudioCueId::GrumpyGrumble:   out = VoiceClipId::Grumpy; return true;
        case AudioCueId::SleepyYawn:      out = VoiceClipId::Yawn; return true;
        case AudioCueId::AffectionSigh:   out = VoiceClipId::Affection; return true;
        case AudioCueId::DizzyWhimper:    out = VoiceClipId::Dizzy; return true;
        // ListeningHmm uses a snappy 55 ms procedural chime below so fast "Hi ESP, dance now" is never echo-clipped!
        case AudioCueId::LowBatteryChime: out = VoiceClipId::LowBatt; return true;
        case AudioCueId::PairingChime:    out = VoiceClipId::Pairing; return true;
        default: return false;
    }
}

void loadCue(AudioCueId id, float jitter) {
    g_synth.seg_count   = 0;
    g_synth.seg_idx     = 0;
    g_synth.seg_sample  = 0;
    g_synth.svf_lp      = 0.0f;
    g_synth.svf_bp      = 0.0f;
    g_synth.pitch_scale = (jitter < 0.90f) ? 0.90f : ((jitter > 1.10f) ? 1.10f : jitter);

    auto addSeg = [&](float f0, float f1, uint16_t ms, float fm_hz = 0.0f, float fm_d = 0.0f,
                      float am_hz = 0.0f, float am_d = 0.0f, float n_mix = 0.0f,
                      uint8_t w = 0, float fmt_hz = 1700.0f) {
        if (g_synth.seg_count < 6) {
            g_synth.segs[g_synth.seg_count++] = {f0, f1, ms, fm_hz, fm_d, am_hz, am_d, n_mix, w, fmt_hz};
        }
    };

    g_adpcm.active = false;
    VoiceClipId clip_id = VoiceClipId::Wake;
    if (mapCueToVoiceClip(id, clip_id)) {
        g_synth.active = false;
        g_adpcm.start(clip_id, jitter);
        return;
    }

    if (id == AudioCueId::ListeningHmm) {
        // Ultra-snappy 55 ms rising chime -> mic un-gates quickly so natural speech after "Hi ESP" never clips!
        addSeg(660, 880, 28, 0, 0, 0, 0, 0.01f, 0, 2000);
        addSeg(880, 1175, 27, 0, 0, 0, 0, 0.01f, 0, 2200);
        g_synth.active = true;
        return;
    }

    switch (id) {
        case AudioCueId::WakeChirp:
            // Bubbly 3-syllable C-major greeting: C5 -> E5 -> G5-C6 scoop ("bi-bo-bweep!")
            addSeg(523, 587,  75,  7.5f, 10, 0, 0, 0.03f, 0, 1850);
            addSeg(0,   0,    22);
            addSeg(659, 784,  80,  8.0f, 12, 0, 0, 0.03f, 0, 2100);
            addSeg(0,   0,    22);
            addSeg(784, 1046, 130, 8.5f, 16, 0, 0, 0.04f, 1, 2400);
            break;
        case AudioCueId::HappyPurr:
            // Soft velvety 24 Hz kitten purr + sweet rising major-third coo
            addSeg(118, 128, 250, 0, 0, 24, 0.62f, 0.14f, 2, 520);
            addSeg(0,   0,    18);
            addSeg(659, 880, 135, 7.0f, 12, 0, 0, 0.06f, 0, 1950);
            break;
        case AudioCueId::ExcitedChirp:
            // Joyful 4-note pentatonic sparkle: E5 -> G5 -> A5 -> C6!
            addSeg(659, 740,  62,  9.0f, 12, 0, 0, 0.02f, 1, 2100);
            addSeg(0,   0,    16);
            addSeg(784, 880,  62,  9.5f, 14, 0, 0, 0.02f, 1, 2300);
            addSeg(0,   0,    16);
            addSeg(880, 1046, 70, 10.0f, 16, 0, 0, 0.03f, 1, 2600);
            addSeg(1046, 1318, 120, 9.0f, 18, 0, 0, 0.04f, 1, 2800);
            break;
        case AudioCueId::CuriousWarble:
            // Inquisitive Pixar "mm-WEE?" (gentle dip then playful rising fifth)
            addSeg(523, 466,  85,  6.5f,  8, 0, 0, 0.05f, 0, 1450);
            addSeg(0,   0,    20);
            addSeg(523, 880, 155,  7.5f, 14, 0, 0, 0.04f, 0, 2200);
            break;
        case AudioCueId::StartledGasp:
            // Crisp airy gasp + cute surprised "eep-oh!" (zero harsh sawtooth!)
            addSeg(740, 1396,  82, 0, 0, 0, 0, 0.34f, 0, 2500);
            addSeg(0,   0,     24);
            addSeg(1174, 659, 115, 9.0f, 16, 0, 0, 0.10f, 0, 1650);
            break;
        case AudioCueId::GrumpyGrumble:
            // Cute resonant 2-syllable pouting mumble ("mm-mph!")
            addSeg(262, 196, 125, 6.0f,  6, 18, 0.42f, 0.08f, 2, 720);
            addSeg(0,   0,    26);
            addSeg(220, 147, 150, 5.5f,  5, 16, 0.48f, 0.10f, 2, 580);
            break;
        case AudioCueId::SleepyYawn:
            // Warm breathy sighing yawn ("haa-uuu...")
            addSeg(587, 659,  95, 5.0f,  6, 0, 0, 0.20f, 0, 1350);
            addSeg(659, 277, 320, 4.5f,  7, 0, 0, 0.26f, 0, 950);
            break;
        case AudioCueId::AffectionSigh:
            // Tender heart-melting "mii-iii~" major-sixth glow
            addSeg(659, 880, 130, 6.5f, 10, 0, 0, 0.10f, 1, 1850);
            addSeg(0,   0,    24);
            addSeg(880, 1174, 190, 6.0f, 12, 0, 0, 0.14f, 1, 2100);
            break;
        case AudioCueId::DizzyWhimper:
            // Playful spinning cartoon wobble ("woo-ooo-ooo")
            addSeg(659, 349, 340, 11.5f, 42, 0, 0, 0.08f, 0, 1500);
            break;
        case AudioCueId::ListeningHmm:
            // Short crisp 75 ms "hm?" prompt (keeps MultiNet echo-gate minimal!)
            addSeg(587, 880, 75, 7.0f, 10, 0, 0, 0.03f, 1, 2200);
            break;
        case AudioCueId::ShutterClick:
            addSeg(1600, 420, 24, 0, 0, 0, 0, 0.72f, 2, 2600);
            break;
        case AudioCueId::LowBatteryChime:
            // Gentle descending minor-third "uh-oh..." (A4 -> F#4 -> D4)
            addSeg(440, 415, 110, 5.0f, 6, 0, 0, 0.04f, 0, 1300);
            addSeg(0,   0,    24);
            addSeg(370, 294, 195, 5.0f, 6, 0, 0, 0.06f, 0, 1050);
            break;
        case AudioCueId::PairingChime:
            // Crisp musical C5 -> E5 -> G5 chime
            addSeg(523, 523,  75, 0, 0, 0, 0, 0.02f, 1, 2200);
            addSeg(0,   0,    20);
            addSeg(659, 659,  75, 0, 0, 0, 0, 0.02f, 1, 2400);
            addSeg(0,   0,    20);
            addSeg(784, 1046, 130, 6.0f, 10, 0, 0, 0.02f, 1, 2600);
            break;
        case AudioCueId::ResetBeep:
            addSeg(880, 880, 65, 0, 0, 0, 0, 0.0f, 1, 2400);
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
    if (g_adpcm.active) {
        g_adpcm.render(out_32bit, count, gain);
        return;
    }
    if (!g_synth.active || gain <= 0.001f) {
        memset(out_32bit, 0, count * sizeof(int32_t));
        if (gain <= 0.001f) g_synth.active = false;
        return;
    }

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
            // Smooth S-curve exponential pitch glide (organic vocal scoop, never robotic linear ramp!)
            const float s_u  = u * u * (3.0f - 2.0f * u);
            float       freq = (seg.f0_hz > 1.0f && seg.f1_hz > 1.0f)
                                   ? (seg.f0_hz * powf(seg.f1_hz / seg.f0_hz, s_u))
                                   : (seg.f0_hz + (seg.f1_hz - seg.f0_hz) * s_u);
            freq *= g_synth.pitch_scale;

            if (seg.fm_hz > 0.1f) {
                g_synth.fm_phase += (kTwoPi * seg.fm_hz) / kSampleRate;
                if (g_synth.fm_phase >= kTwoPi) g_synth.fm_phase -= kTwoPi;
                // Vibrato blooms smoothly after the first 20% of the syllable
                const float v_env = (u < 0.25f) ? (u * 4.0f) : 1.0f;
                freq += sinf(g_synth.fm_phase) * seg.fm_depth * v_env;
            }
            if (freq < 35.0f) freq = 35.0f;

            g_synth.phase += (kTwoPi * freq) / kSampleRate;
            if (g_synth.phase >= kTwoPi) g_synth.phase -= kTwoPi;

            float osc = 0.0f;
            if (seg.wave_type == 0) {
                // Warm vocal timbre (fundamental + soft 2nd + tiny 3rd harmonic)
                osc = 0.72f * sinf(g_synth.phase) + 0.22f * sinf(2.0f * g_synth.phase) +
                      0.06f * sinf(3.0f * g_synth.phase);
            } else if (seg.wave_type == 1) {
                // Clear EMO bell/marimba sparkle (pure fundamental + airy octave)
                osc = 0.80f * sinf(g_synth.phase) + 0.16f * sinf(2.0f * g_synth.phase) +
                      0.04f * sinf(4.0f * g_synth.phase);
            } else {
                // Soft rounded purr/grumble (triangle + gentle 2nd harmonic, no harsh buzz)
                const float tri = (2.0f / 3.1415926f) * asinf(sinf(g_synth.phase));
                osc             = 0.75f * tri + 0.25f * sinf(2.0f * g_synth.phase);
            }

            if (seg.noise_mix > 0.01f) {
                const float n    = nextNoise(g_synth.rng);
                g_synth.noise_lp = g_synth.noise_lp * 0.78f + n * 0.22f;
                osc              = osc * (1.0f - seg.noise_mix) + g_synth.noise_lp * seg.noise_mix * 1.4f;
            }

            if (seg.am_hz > 0.1f) {
                g_synth.am_phase += (kTwoPi * seg.am_hz) / kSampleRate;
                if (g_synth.am_phase >= kTwoPi) g_synth.am_phase -= kTwoPi;
                const float mod = 1.0f - seg.am_depth * (0.5f + 0.5f * sinf(g_synth.am_phase));
                osc *= mod;
            }

            // 2-pole resonant Chamberlin SVF vocal-tract formant filter (gives signature Vector/EMO warmth!)
            const float f_cut = fminf(3400.0f, seg.formant_hz * (0.85f + 0.30f * s_u));
            const float f_svf = fminf(0.85f, 2.0f * sinf(3.1415926f * f_cut / kSampleRate));
            constexpr float q_damp = 0.55f;  // Gentle Q ≈ 1.8 vocal resonance
            const float hp         = osc - g_synth.svf_lp - q_damp * g_synth.svf_bp;
            g_synth.svf_bp        += f_svf * hp;
            g_synth.svf_lp        += f_svf * g_synth.svf_bp;
            const float voiced     = 0.78f * g_synth.svf_lp + 0.22f * g_synth.svf_bp;

            // Organic vocal ADSR envelope (fast smooth 12% attack, curved tail release)
            float env = 1.0f;
            if (u < 0.12f) {
                const float a = u / 0.12f;
                env           = a * (2.0f - a);
            } else if (u > 0.72f) {
                const float r = (1.0f - u) / 0.28f;
                env           = r * r;
            }
            sample = voiced * env * gain;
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

        // 1. Drain queue to latest vocal cue so every new expression's voice starts immediately at t=0 (zero stale delay!)
        AudioCueEvent ev{};
        AudioCueEvent latest{};
        bool          got_ev = false;
        while (EventQueues::recvAudioCue(ev)) {
            if (ev.id != AudioCueId::None) {
                latest = ev;
                got_ev = true;
            }
        }
        if (got_ev) {
            loadCue(latest.id, latest.pitch_jitter);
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
            g_adpcm.active = false;
        } else {
            playing_now = (g_synth.active || g_adpcm.active) && (gain > 0.001f);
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

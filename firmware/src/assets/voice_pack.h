#pragma once
#include <stddef.h>
#include <stdint.h>

enum class VoiceClipId : uint8_t {
    Wake = 0,
    HappyPurr = 1,
    Excited = 2,
    Curious = 3,
    Gasp = 4,
    Grumpy = 5,
    Yawn = 6,
    Affection = 7,
    Dizzy = 8,
    Listening = 9,
    LowBatt = 10,
    Pairing = 11,
    Count = 12
};

struct VoiceAdpcmClip {
    const uint8_t* data;
    size_t         bytes;
    uint32_t       num_samples;
};

const VoiceAdpcmClip& getVoiceClip(VoiceClipId id);

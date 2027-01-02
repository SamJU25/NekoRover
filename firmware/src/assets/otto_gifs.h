#pragma once
#include <stddef.h>
#include <stdint.h>

enum class OttoGifId : uint8_t {
    Neutral = 0,
    Happy = 1,
    Laughing = 2,
    Loving = 3,
    Kissy = 4,
    Cool = 5,
    Winking = 6,
    Relaxed = 7,
    Confused = 8,
    Shocked = 9,
    Angry = 10,
    Embarrassed = 11,
    Sad = 12,
    Crying = 13,
    Sleepy = 14,
    Dizzy = 15,
    Count = 16
};

struct OttoGifAsset {
    const uint8_t* data;
    size_t         size;
    const char*    name;
};

const OttoGifAsset& getOttoGifAsset(OttoGifId id);

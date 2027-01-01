#pragma once
#include <stddef.h>
#include <stdint.h>

enum class OttoGifId : uint8_t {
    Neutral = 0,
    Happy = 1,
    Laughing = 2,
    Loving = 3,
    Kissy = 4,
    Funny = 5,
    Cool = 6,
    Winking = 7,
    Silly = 8,
    Confident = 9,
    Relaxed = 10,
    Delicious = 11,
    Thinking = 12,
    Confused = 13,
    Surprised = 14,
    Shocked = 15,
    Angry = 16,
    Embarrassed = 17,
    Sad = 18,
    Crying = 19,
    Sleepy = 20,
    Dizzy = 21,
    Count = 22
};

struct OttoGifAsset {
    const uint8_t* data;
    size_t         size;
    const char*    name;
};

const OttoGifAsset& getOttoGifAsset(OttoGifId id);

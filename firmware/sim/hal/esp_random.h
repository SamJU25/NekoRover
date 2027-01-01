#pragma once
#include <stddef.h>
#include <stdint.h>

inline uint32_t esp_random() {
    static uint32_t s = 0xA5A51234u;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}
inline void esp_fill_random(void* buf, size_t len) {
    uint8_t* p = static_cast<uint8_t*>(buf);
    for (size_t i = 0; i < len; ++i) p[i] = static_cast<uint8_t>(esp_random() & 0xFFu);
}

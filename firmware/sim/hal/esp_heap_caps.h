#pragma once
#include <stddef.h>
#include <stdint.h>
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_SPIRAM   2
#define MALLOC_CAP_DMA      4
inline size_t heap_caps_get_free_size(uint32_t cap) {
    return (cap & MALLOC_CAP_SPIRAM) ? (7600u * 1024u) : (210u * 1024u);
}

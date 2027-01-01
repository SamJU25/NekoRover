#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_SPIRAM   2
#define MALLOC_CAP_DMA      4
inline void*  heap_caps_malloc(size_t sz, uint32_t) { return malloc(sz); }
inline void*  heap_caps_calloc(size_t n, size_t sz, uint32_t) { return calloc(n, sz); }
inline void   heap_caps_free(void* p) { free(p); }
inline size_t heap_caps_get_free_size(uint32_t cap) {
    return (cap & MALLOC_CAP_SPIRAM) ? (7600u * 1024u) : (210u * 1024u);
}

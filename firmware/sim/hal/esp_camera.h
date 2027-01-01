#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct {
    uint8_t* buf;
    size_t   len;
} camera_fb_t;

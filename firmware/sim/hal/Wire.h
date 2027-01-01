#pragma once
#include <stdint.h>
struct TwoWire {
    bool begin(int, int, uint32_t) { return true; }
    void setTimeOut(uint16_t) {}
};
extern TwoWire Wire1;

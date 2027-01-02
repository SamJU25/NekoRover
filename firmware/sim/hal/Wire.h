#pragma once
#include <stdint.h>
struct TwoWire {
    bool    begin(int, int, uint32_t) { return true; }
    void    setTimeOut(uint16_t) {}
    void    beginTransmission(uint8_t) {}
    size_t  write(uint8_t) { return 1; }
    uint8_t endTransmission(bool = true) { return 2; }  // NACK by default in HIL unless mocked
    uint8_t requestFrom(uint8_t, uint8_t, uint8_t = 1) { return 0; }
    int     read() { return -1; }
};
extern TwoWire Wire1;

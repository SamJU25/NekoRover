#pragma once
#include "Arduino.h"
#include "Wire.h"

class VL53L0X {
public:
    uint8_t last_status = 0;
    enum regAddr { RESULT_INTERRUPT_STATUS = 0x13, RESULT_RANGE_STATUS = 0x14, SYSTEM_INTERRUPT_CLEAR = 0x0B };

    void setBus(TwoWire*) {}
    void setTimeout(uint16_t) {}
    bool init() { return SimHal::g_tof_init_ok; }
    bool setMeasurementTimingBudget(uint32_t) { return true; }
    void startContinuous(uint32_t = 0) {}
    void stopContinuous() {}
    uint16_t readRangeContinuousMillimeters() {
        last_status = SimHal::g_tof_last_status;
        return static_cast<uint16_t>(SimHal::g_tof_mm);
    }
    bool timeoutOccurred() const { return false; }
    uint8_t readReg(uint8_t) {
        last_status = SimHal::g_tof_last_status;
        return SimHal::g_tof_ready ? 0x07u : 0x00u;
    }
    uint16_t readReg16Bit(uint8_t) {
        last_status = SimHal::g_tof_last_status;
        return static_cast<uint16_t>(SimHal::g_tof_mm);
    }
    void writeReg(uint8_t, uint8_t) { last_status = SimHal::g_tof_last_status; }
};

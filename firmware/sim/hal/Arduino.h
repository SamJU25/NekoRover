#pragma once
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2
#define OUTPUT_OPEN_DRAIN 3
#define LOW 0
#define HIGH 1
#define ADC_11db 3

namespace SimHal {
extern uint32_t g_now_ms;
extern uint32_t g_now_us;
extern uint16_t g_pwm_duty[64];
extern int      g_pin_val[64];
extern uint32_t g_adc_mv[64];
extern int16_t  g_tof_mm;
extern uint8_t  g_tof_last_status;
extern bool     g_tof_ready;
extern bool     g_tof_init_ok;
}  // namespace SimHal

inline uint32_t millis() { return SimHal::g_now_ms; }
inline uint32_t micros() { return SimHal::g_now_us; }
inline void     delay(uint32_t ms) { SimHal::g_now_ms += ms; SimHal::g_now_us += ms * 1000u; }
inline void     delayMicroseconds(uint32_t us) { SimHal::g_now_us += us; }
inline void     pinMode(int, int) {}
inline void     digitalWrite(int p, int v) { if (p >= 0 && p < 64) SimHal::g_pin_val[p] = v; }
inline int      digitalRead(int p) { return (p >= 0 && p < 64) ? SimHal::g_pin_val[p] : 0; }
inline void     analogReadResolution(int) {}
inline void     analogSetAttenuation(int) {}
inline void     analogSetPinAttenuation(int, int) {}
inline uint32_t analogReadMilliVolts(int p) { return (p >= 0 && p < 64) ? SimHal::g_adc_mv[p] : 0; }
inline bool     ledcAttach(int, uint32_t, uint8_t) { return true; }
inline bool     ledcDetach(int) { return true; }
inline bool     ledcWrite(int p, uint32_t duty) {
    if (p >= 0 && p < 64) SimHal::g_pwm_duty[p] = static_cast<uint16_t>(duty);
    return true;
}

struct SimSerial {
    void begin(int) {}
    void println(const char*) {}
    void printf(const char*, ...) {}
};
extern SimSerial Serial;

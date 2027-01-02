#pragma once
#include <stddef.h>
#include <stdint.h>

// Programmable fake GY-521 MPU6050 on the simulated Wire1 bus (0x68).
// Tests set physical accel (g) / gyro (deg/s) in the SENSOR frame; the mock encodes them
// exactly like the real chip (+/-8g = 4096 LSB/g, +/-500 dps = 65.5 LSB/dps, big-endian).
namespace SimHal {
extern bool    g_mpu_present;
extern bool    g_mpu_nack;        // Simulate bus loss / unplugged wire
extern uint8_t g_mpu_whoami;
extern float   g_mpu_accel_g[3];
extern float   g_mpu_gyro_dps[3];
extern uint8_t g_mpu_regs[128];   // Written config registers (0x6B, 0x1A, 0x1B, 0x1C ...)
}  // namespace SimHal

struct TwoWire {
    uint8_t addr_ = 0;
    uint8_t tx_[8]{};
    uint8_t tx_n_ = 0;
    uint8_t ptr_  = 0;
    uint8_t rx_[32]{};
    uint8_t rx_n_ = 0;
    uint8_t rx_i_ = 0;

    bool    begin(int, int, uint32_t) { return true; }
    void    setTimeOut(uint16_t) {}
    void    beginTransmission(uint8_t a) { addr_ = a; tx_n_ = 0; }
    size_t  write(uint8_t b) { if (tx_n_ < sizeof(tx_)) tx_[tx_n_++] = b; return 1; }

    bool mpuAck() const { return addr_ == 0x68 && SimHal::g_mpu_present && !SimHal::g_mpu_nack; }

    uint8_t endTransmission(bool = true) {
        if (!mpuAck()) return 2;  // Address NACK
        if (tx_n_ >= 1) ptr_ = tx_[0];
        if (tx_n_ >= 2 && ptr_ < 128) SimHal::g_mpu_regs[ptr_] = tx_[1];
        return 0;
    }

    static void put16(uint8_t* p, float v) {
        long r = static_cast<long>(v >= 0.0f ? v + 0.5f : v - 0.5f);
        if (r > 32767) r = 32767;
        if (r < -32768) r = -32768;
        const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(r));
        p[0] = static_cast<uint8_t>(u >> 8);
        p[1] = static_cast<uint8_t>(u & 0xFF);
    }

    uint8_t requestFrom(uint8_t a, uint8_t len, uint8_t = 1) {
        addr_ = a;
        rx_n_ = rx_i_ = 0;
        if (!mpuAck() || len > sizeof(rx_)) return 0;
        uint8_t map[128]{};
        for (int i = 0; i < 128; ++i) map[i] = SimHal::g_mpu_regs[i];
        map[0x75] = SimHal::g_mpu_whoami;
        for (int k = 0; k < 3; ++k) {
            put16(&map[0x3B + 2 * k], SimHal::g_mpu_accel_g[k] * 4096.0f);
            put16(&map[0x43 + 2 * k], SimHal::g_mpu_gyro_dps[k] * 65.5f);
        }
        for (uint8_t i = 0; i < len; ++i) rx_[i] = map[(ptr_ + i) & 0x7F];
        rx_n_ = len;
        return len;
    }

    int read() { return (rx_i_ < rx_n_) ? rx_[rx_i_++] : -1; }
};
extern TwoWire Wire1;

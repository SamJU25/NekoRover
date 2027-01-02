#include "drivers/display_st7789.h"
#include "config/pins.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

namespace {

class LGFX_NekoST7789 : public lgfx::LGFX_Device {
    lgfx::Panel_ST7789 _panel;
    lgfx::Bus_SPI      _bus;

public:
    LGFX_NekoST7789() {
        {
            auto cfg        = _bus.config();
            cfg.spi_host    = SPI2_HOST;
            cfg.spi_mode    = 3;          // MANDATORY when CS is hardwired to GND!
            cfg.freq_write  = 40000000;   // 40 MHz safe on jumper wires (no CS resync needed)
            cfg.freq_read   = 16000000;
            cfg.spi_3wire   = false;
            cfg.use_lock    = true;
            cfg.dma_channel = SPI_DMA_CH_AUTO;
            cfg.pin_sclk    = Pins::TFT_SCLK;
            cfg.pin_mosi    = Pins::TFT_MOSI;
            cfg.pin_miso    = -1;
            cfg.pin_dc      = Pins::TFT_DC;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            auto cfg             = _panel.config();
            cfg.pin_cs           = Pins::TFT_CS;   // -1 (hardwired GND)
            cfg.pin_rst          = Pins::TFT_RST;  // -1 (tied to ESP32 EN/RST)
            cfg.pin_busy         = -1;
            cfg.panel_width      = 240;            // RBD-3802 native portrait width
            cfg.panel_height     = 280;            // RBD-3802 native portrait height
            cfg.offset_x         = 0;
            cfg.offset_y         = 20;             // Centered inside 240x320 ST7789V2 GRAM
            cfg.offset_rotation  = 0;
            cfg.dummy_read_pixel = 8;
            cfg.dummy_read_bits  = 1;
            cfg.readable         = false;
            cfg.invert           = true;           // ST7789V2 IPS requires display inversion ON
            cfg.rgb_order        = false;
            cfg.dlen_16bit       = false;
            cfg.bus_shared       = false;
            _panel.config(cfg);
        }
        setPanel(&_panel);
    }
};

LGFX_NekoST7789 g_tft;
uint16_t*       g_stripes[2] = {nullptr, nullptr};

}  // namespace

namespace Display {

bool init(uint8_t rotation) {
    // Pre-latch SCLK HIGH BEFORE enabling OUTPUT driver so CS->GND ST7789V2 sees ZERO stray rising edge!
    digitalWrite(Pins::TFT_SCLK, HIGH);
    pinMode(Pins::TFT_SCLK, OUTPUT);

    const size_t stripe_bytes = static_cast<size_t>(kEyeBandW) * kStripeH * sizeof(uint16_t);
    for (int i = 0; i < 2; ++i) {
        if (!g_stripes[i]) {
            g_stripes[i] = static_cast<uint16_t*>(
                heap_caps_malloc(stripe_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
        }
        if (!g_stripes[i]) {
            return false;
        }
    }

    g_tft.init();
    g_tft.setRotation((rotation == 3) ? 3 : 1);  // Landscape 280x240
    g_tft.setSwapBytes(false);                   // Eye renderer outputs pre-swapped RGB565
    g_tft.fillScreen(0x0000);
    return true;
}

void setRotation(uint8_t rotation) {
    g_tft.setRotation((rotation == 3) ? 3 : 1);
    g_tft.fillScreen(0x0000);
}

uint16_t* getStripeBuffer(int index) {
    return g_stripes[index & 1];
}

void beginBatch() {
    g_tft.startWrite();
}

void pushStripeDma(int x, int y, int w, int h, const uint16_t* rgb565_swapped) {
    g_tft.pushImageDMA(x, y, w, h, reinterpret_cast<const lgfx::swap565_t*>(rgb565_swapped));
}

void waitDma() {
    g_tft.waitDMA();
}

void endBatch() {
    g_tft.endWrite();
}

lgfx::LGFX_Device& gfx() {
    return g_tft;
}

}  // namespace Display

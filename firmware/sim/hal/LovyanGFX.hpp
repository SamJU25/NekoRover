#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace lgfx {
namespace fonts {
struct FontTag {};
static constexpr FontTag Font0{};
static constexpr FontTag Font2{};
static constexpr FontTag Font4{};
}  // namespace fonts

enum textdatum_t {
    top_left = 0,
    top_center,
    top_right,
    middle_left,
    middle_center,
    middle_right,
    bottom_left,
    bottom_center,
    bottom_right
};

class LGFX_Device {
public:
    static constexpr int W = 280;
    static constexpr int H = 240;
    uint16_t fb[W * H]{};  // native little-endian RGB565
    uint16_t fg_color = 0xFFFF;
    uint16_t bg_color = 0x0000;
    textdatum_t datum = top_left;
    float text_size = 1.0f;
    int cur_x = 0, cur_y = 0;

    void startWrite() {}
    void endWrite() {}
    void setCursor(int x, int y) { cur_x = x; cur_y = y; }
    void print(const char* s) {
        textdatum_t prev = datum;
        datum = top_left;
        drawString(s, cur_x, cur_y);
        datum = prev;
    }

    void clear() { memset(fb, 0, sizeof(fb)); }
    void putPx(int x, int y, uint16_t c) {
        if (x >= 0 && x < W && y >= 0 && y < H) fb[y * W + x] = c;
    }
    void fillScreen(uint16_t c) {
        for (int i = 0; i < W * H; ++i) fb[i] = c;
    }
    void fillRect(int x, int y, int w, int h, uint16_t c) {
        for (int yy = y; yy < y + h; ++yy)
            for (int xx = x; xx < x + w; ++xx) putPx(xx, yy, c);
    }
    void drawRect(int x, int y, int w, int h, uint16_t c) {
        for (int xx = x; xx < x + w; ++xx) { putPx(xx, y, c); putPx(xx, y + h - 1, c); }
        for (int yy = y; yy < y + h; ++yy) { putPx(x, yy, c); putPx(x + w - 1, yy, c); }
    }
    void fillRoundRect(int x, int y, int w, int h, int /*r*/, uint16_t c) { fillRect(x, y, w, h, c); }
    void drawRoundRect(int x, int y, int w, int h, int /*r*/, uint16_t c) { drawRect(x, y, w, h, c); }
    void fillCircle(int cx, int cy, int r, uint16_t c) {
        for (int dy = -r; dy <= r; ++dy)
            for (int dx = -r; dx <= r; ++dx)
                if (dx * dx + dy * dy <= r * r) putPx(cx + dx, cy + dy, c);
    }
    void drawFastHLine(int x, int y, int w, uint16_t c) { fillRect(x, y, w, 1, c); }
    void drawFastVLine(int x, int y, int h, uint16_t c) { fillRect(x, y, 1, h, c); }
    void drawLine(int x0, int y0, int x1, int y1, uint16_t c) { putPx(x0, y0, c); putPx(x1, y1, c); }
    void setTextColor(uint16_t fg, uint16_t bg = 0x0000) { fg_color = fg; bg_color = bg; }
    void setTextDatum(textdatum_t d) { datum = d; }
    void setTextSize(float s) { text_size = s; }
    void setFont(const fonts::FontTag*) {}
    void drawString(const char* s, int x, int y) {
        if (!s) return;
        // Draw crisp 5x7 indicator blocks for HUD/Overlay text in simulation preview
        int len = static_cast<int>(strlen(s));
        int cw = static_cast<int>(6 * text_size);
        int ch = static_cast<int>(8 * text_size);
        int sx = x;
        if (datum == middle_center || datum == top_center || datum == bottom_center) sx -= (len * cw) / 2;
        else if (datum == top_right || datum == middle_right || datum == bottom_right) sx -= len * cw;
        int sy = y;
        if (datum == middle_center || datum == middle_left || datum == middle_right) sy -= ch / 2;
        fillRect(sx - 2, sy - 1, len * cw + 4, ch + 2, bg_color);
        for (int i = 0; i < len; ++i) {
            if (s[i] != ' ') drawRect(sx + i * cw, sy, cw - 2, ch - 1, fg_color);
        }
    }
    uint16_t color565(uint8_t r, uint8_t g, uint8_t b) const {
        return static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
    }
};
}  // namespace lgfx

#pragma once
// RGB565 software canvas with an M5GFX-like API, sized for the PicoCalc's 320x320 panel.
#include "compat.h"
#include <vector>

enum class Datum { TL, TC, TR, ML, MC, MR };
#define TL_DATUM Datum::TL
#define TC_DATUM Datum::TC
#define TR_DATUM Datum::TR
#define MC_DATUM Datum::MC
#define ML_DATUM Datum::ML

class Canvas {
public:
    int w = 0, h = 0;
    std::vector<uint16_t> px;

    void create(int W, int H) { w = W; h = H; px.assign((size_t)W * H, 0); clearClip(); }
    int width() const { return w; }
    int height() const { return h; }

    // clip rectangle
    void setClip(int x, int y, int cw, int ch) { cx0 = x; cy0 = y; cx1 = x + cw; cy1 = y + ch; }
    void clearClip() { cx0 = 0; cy0 = 0; cx1 = w; cy1 = h; }

    inline void drawPixel(int x, int y, uint16_t c) {
        if (x < cx0 || y < cy0 || x >= cx1 || y >= cy1) return;
        px[(size_t)y * w + x] = c;
    }
    uint16_t readPixel(int x, int y) const { return (x < 0 || y < 0 || x >= w || y >= h) ? 0 : px[(size_t)y * w + x]; }
    void fillSprite(uint16_t c) { std::fill(px.begin(), px.end(), c); }
    void fillRect(int x, int y, int rw, int rh, uint16_t c);
    void drawRect(int x, int y, int rw, int rh, uint16_t c);
    void drawFastHLine(int x, int y, int l, uint16_t c) { fillRect(x, y, l, 1, c); }
    void drawFastVLine(int x, int y, int l, uint16_t c) { fillRect(x, y, 1, l, c); }
    void drawLine(int x0, int y0, int x1, int y1, uint16_t c);
    void drawCircle(int x, int y, int r, uint16_t c);
    void fillCircle(int x, int y, int r, uint16_t c);
    void drawRoundRect(int x, int y, int rw, int rh, int r, uint16_t c);
    void fillRoundRect(int x, int y, int rw, int rh, int r, uint16_t c);
    void fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c);
    void drawTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) {
        drawLine(x0, y0, x1, y1, c); drawLine(x1, y1, x2, y2, c); drawLine(x2, y2, x0, y0, c);
    }

    // text: built-in 5x7 font in a 6x8 cell, scaled by textSize
    void setTextSize(int s) { tsize = s < 1 ? 1 : s; }
    int textSize() const { return tsize; }
    void setTextColor(uint16_t fg) { tfg = fg; tbgOn = false; }
    void setTextColor(uint16_t fg, uint16_t bg) { tfg = fg; tbg = bg; tbgOn = true; }
    void setTextDatum(Datum d) { datum = d; }
    int textWidth(const String &s) const { return s.length() * 6 * tsize; }
    int fontHeight() const { return 8 * tsize; }
    void drawChar(int x, int y, char ch);
    int drawString(const String &s, int x, int y);

private:
    int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;
    int tsize = 1;
    uint16_t tfg = 0xFFFF, tbg = 0;
    bool tbgOn = false;
    Datum datum = Datum::TL;
    void hspan(int x0, int x1, int y, uint16_t c);
};

extern Canvas canvas; // full-screen back buffer

// Font ids used by the UI: 1 = 6x8, 2 = 12x16, 3 = 18x24 (big values)
inline void setFontN(uint8_t f) { canvas.setTextSize(f < 1 ? 1 : f); }
#define FONT_BIG 3

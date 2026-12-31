#include "gfx.h"
#include "font5x7.h"
#include <cstdarg>
#include <ctime>
#include <thread>

Canvas canvas;

// ---- time helpers (compat.h) ----
static uint64_t monoNs() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static const uint64_t T0 = monoNs();
uint64_t nanos() { return monoNs() - T0; }
uint64_t micros() { return nanos() / 1000; }
uint32_t millis() { return (uint32_t)(nanos() / 1000000); }
void delay(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
void delayMicroseconds(uint32_t us) {
    if (us > 200) { std::this_thread::sleep_for(std::chrono::microseconds(us)); return; }
    uint64_t end = nanos() + us * 1000ull;
    while (nanos() < end) {}
}
String strf(const char *fmt, ...) {
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    return String(b);
}

// ---- primitives ----
void Canvas::fillRect(int x, int y, int rw, int rh, uint16_t c) {
    int x0 = std::max(x, cx0), y0 = std::max(y, cy0), x1 = std::min(x + rw, cx1), y1 = std::min(y + rh, cy1);
    for (int yy = y0; yy < y1; yy++) {
        uint16_t *p = &px[(size_t)yy * w];
        for (int xx = x0; xx < x1; xx++) p[xx] = c;
    }
}
void Canvas::drawRect(int x, int y, int rw, int rh, uint16_t c) {
    fillRect(x, y, rw, 1, c); fillRect(x, y + rh - 1, rw, 1, c);
    fillRect(x, y, 1, rh, c); fillRect(x + rw - 1, y, 1, rh, c);
}
void Canvas::hspan(int x0, int x1, int y, uint16_t c) {
    if (x1 < x0) std::swap(x0, x1);
    fillRect(x0, y, x1 - x0 + 1, 1, c);
}
void Canvas::drawLine(int x0, int y0, int x1, int y1, uint16_t c) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, e = dx + dy;
    while (true) {
        drawPixel(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}
void Canvas::drawCircle(int xc, int yc, int r, uint16_t c) {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        drawPixel(xc + x, yc + y, c); drawPixel(xc + y, yc + x, c); drawPixel(xc - y, yc + x, c); drawPixel(xc - x, yc + y, c);
        drawPixel(xc - x, yc - y, c); drawPixel(xc - y, yc - x, c); drawPixel(xc + y, yc - x, c); drawPixel(xc + x, yc - y, c);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}
void Canvas::fillCircle(int xc, int yc, int r, uint16_t c) {
    for (int dy = -r; dy <= r; dy++) {
        int dx = (int)sqrtf((float)(r * r - dy * dy));
        hspan(xc - dx, xc + dx, yc + dy, c);
    }
}
void Canvas::drawRoundRect(int x, int y, int rw, int rh, int r, uint16_t c) {
    r = std::min(r, std::min(rw, rh) / 2);
    if (r <= 0) { drawRect(x, y, rw, rh, c); return; }
    fillRect(x + r, y, rw - 2 * r, 1, c); fillRect(x + r, y + rh - 1, rw - 2 * r, 1, c);
    fillRect(x, y + r, 1, rh - 2 * r, c); fillRect(x + rw - 1, y + r, 1, rh - 2 * r, c);
    int f = 1 - r, ddx = 1, ddy = -2 * r, xx = 0, yy = r;
    int ax = x + r, ay = y + r, bx = x + rw - r - 1, by = y + rh - r - 1;
    while (xx < yy) {
        if (f >= 0) { yy--; ddy += 2; f += ddy; }
        xx++; ddx += 2; f += ddx;
        drawPixel(bx + xx, by + yy, c); drawPixel(bx + yy, by + xx, c);
        drawPixel(ax - xx, by + yy, c); drawPixel(ax - yy, by + xx, c);
        drawPixel(bx + xx, ay - yy, c); drawPixel(bx + yy, ay - xx, c);
        drawPixel(ax - xx, ay - yy, c); drawPixel(ax - yy, ay - xx, c);
    }
}
void Canvas::fillRoundRect(int x, int y, int rw, int rh, int r, uint16_t c) {
    r = std::min(r, std::min(rw, rh) / 2);
    if (r <= 0) { fillRect(x, y, rw, rh, c); return; }
    fillRect(x, y + r, rw, rh - 2 * r, c);
    for (int i = 0; i < r; i++) {
        float d = r - i - 0.5f;
        int inset = r - (int)lroundf(sqrtf(std::max(0.0f, (float)r * r - d * d)));
        fillRect(x + inset, y + i, rw - 2 * inset, 1, c);
        fillRect(x + inset, y + rh - 1 - i, rw - 2 * inset, 1, c);
    }
}
void Canvas::fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) {
    if (y0 > y1) { std::swap(y0, y1); std::swap(x0, x1); }
    if (y1 > y2) { std::swap(y1, y2); std::swap(x1, x2); }
    if (y0 > y1) { std::swap(y0, y1); std::swap(x0, x1); }
    if (y0 == y2) { hspan(std::min({x0, x1, x2}), std::max({x0, x1, x2}), y0, c); return; }
    for (int y = y0; y <= y2; y++) {
        float xa = x0 + (float)(x2 - x0) * (y - y0) / (y2 - y0);
        float xb = y < y1 ? (y1 == y0 ? x1 : x0 + (float)(x1 - x0) * (y - y0) / (y1 - y0))
                          : (y2 == y1 ? x1 : x1 + (float)(x2 - x1) * (y - y1) / (y2 - y1));
        hspan((int)lroundf(xa), (int)lroundf(xb), y, c);
    }
}

// ---- text ----
void Canvas::drawChar(int x, int y, char ch) {
    unsigned char u = (unsigned char)ch;
    if (u < 32 || u > 126) u = '?';
    const uint8_t *g = FONT5X7[u - 32];
    if (tbgOn) fillRect(x, y, 6 * tsize, 8 * tsize, tbg);
    for (int col = 0; col < 5; col++) {
        uint8_t bits = g[col];
        for (int row = 0; row < 8; row++)
            if (bits & (1 << row)) {
                if (tsize == 1) drawPixel(x + col, y + row, tfg);
                else fillRect(x + col * tsize, y + row * tsize, tsize, tsize, tfg);
            }
    }
}
int Canvas::drawString(const String &s, int x, int y) {
    int tw = textWidth(s), th = fontHeight();
    switch (datum) {
        case Datum::TC: x -= tw / 2; break;
        case Datum::TR: x -= tw; break;
        case Datum::ML: y -= th / 2; break;
        case Datum::MC: x -= tw / 2; y -= th / 2; break;
        case Datum::MR: x -= tw; y -= th / 2; break;
        default: break;
    }
    for (int i = 0; i < s.length(); i++) drawChar(x + i * 6 * tsize, y, s[i]);
    return tw;
}

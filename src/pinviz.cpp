#include "pinviz.h"
#include "io.h"

using namespace theme;

namespace pinviz {

void History::push(uint32_t mask) {
    ring[head] = mask;
    head = (head + 1) % N;
    if (filled < N) filled++;
}

bool History::at(int age, int pin) const {
    if (age < 0 || age >= filled) return false;
    int i = (head - 1 - age + N * 2) % N;
    return (ring[i] >> pin) & 1;
}

int History::edges(int pin, int window) const {
    int n = 0, lim = std::min(window, filled - 1);
    for (int a = 0; a < lim; a++) n += at(a, pin) != at(a + 1, pin);
    return n;
}

uint16_t mix(uint16_t a, uint16_t b, int t) {
    int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31;
    int br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    int r = ar + ((br - ar) * t >> 8), g = ag + ((bg - ag) * t >> 8), bl = ab + ((bb - ab) * t >> 8);
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

uint16_t kindColor(Kind k) {
    switch (k) {
        case IN: case IN_PU: case IN_PD: return INFO;
        case OUT_LO: case OUT_HI: return WARN;
        case PWM: return A_SIG;
        default: return DIM;
    }
}

const char *kindShort(Kind k) {
    static const char *S[] = {"IN", "PU", "PD", "LO", "HI", "PWM", "--"};
    return S[k];
}

void led(int cx, int cy, int r, bool on, uint16_t col) {
    if (on) {
        canvas.fillCircle(cx, cy, r + 2, mix(BG, col, 70)); // glow
        canvas.fillCircle(cx, cy, r, col);
        canvas.fillCircle(cx - r / 3, cy - r / 3, std::max(1, r / 3), mix(col, TEXT, 150)); // highlight
    } else {
        canvas.fillCircle(cx, cy, r, SURFACE2);
        canvas.drawCircle(cx, cy, r, DIM);
    }
}

void trace(int x, int y, int w, int h, const History &hist, int pin, uint16_t col) {
    uint16_t fill = mix(BG, col, 60), low = mix(BG, col, 110);
    canvas.fillRect(x, y, w, h, BG);
    for (int gx = x + w - 1; gx >= x; gx -= 16) canvas.drawFastVLine(gx, y, h, SURFACE); // time grid
    int prev = -1;
    for (int i = 0; i < w; i++) {
        int age = w - 1 - i;
        if (age >= hist.filled) continue;
        int v = hist.at(age, pin);
        int px = x + i;
        if (v) {
            canvas.drawFastVLine(px, y + 1, h - 2, fill);
            canvas.drawPixel(px, y, col);
        } else canvas.drawPixel(px, y + h - 1, low);
        if (prev >= 0 && prev != v) canvas.drawFastVLine(px, y, h, col); // edge
        prev = v;
    }
}

void pwmWave(int x, int y, int w, int h, float duty, uint16_t col, int cycles) {
    duty = constrain(duty, 0.0f, 1.0f);
    uint16_t fill = mix(BG, col, 60);
    canvas.fillRect(x, y, w, h, BG);
    float period = (float)w / cycles;
    float shift = (millis() % 2000) / 2000.0f * period; // slow scroll so it reads as live
    int prev = -1;
    for (int i = 0; i < w; i++) {
        float ph = fmodf(i + shift, period) / period;
        int v = ph < duty;
        if (v) { canvas.drawFastVLine(x + i, y + 1, h - 2, fill); canvas.drawPixel(x + i, y, col); }
        else canvas.drawPixel(x + i, y + h - 1, col);
        if (prev >= 0 && prev != v) canvas.drawFastVLine(x + i, y, h, col);
        prev = v;
    }
}

void strip(int x, int y, int w, const std::vector<Kind> &kinds, const std::vector<bool> &lv, int sel) {
    int n = kinds.size();
    if (!n) return;
    canvas.fillRoundRect(x, y, w, 20, 4, SURFACE2); // connector body
    canvas.drawRoundRect(x, y, w, 20, 4, BORDER);
    int pitch = (w - 8) / n, pad = std::min(12, pitch - 3);
    for (int i = 0; i < n; i++) {
        int px = x + 4 + i * pitch + (pitch - pad) / 2, py = y + 4;
        Kind k = kinds[i];
        uint16_t c = k == OFF ? DIM : k == PWM ? A_SIG : lv[i] ? GOOD : mix(BG, kindColor(k), 90);
        if (i == sel) canvas.drawRoundRect(px - 2, py - 2, pad + 4, pad + 4, 3, TEXT);
        canvas.fillRoundRect(px, py, pad, pad, 2, c);
        canvas.fillRect(px + pad / 2 - 1, py + pad / 2 - 1, 3, 3, mix(c, BG, 140)); // pin hole
        // direction tick under the pad: outputs point down/out, inputs point up/in
        int cx = px + pad / 2, ty = y + 21;
        uint16_t dc = kindColor(k);
        if (k == OUT_LO || k == OUT_HI || k == PWM) canvas.fillTriangle(cx - 3, ty, cx + 3, ty, cx, ty + 4, dc);
        else if (k != OFF) canvas.fillTriangle(cx - 3, ty + 4, cx + 3, ty + 4, cx, ty, dc);
    }
}

void sidePanel(int x, int y, int w, int h, const History &hist, const std::vector<Kind> &kinds,
               const std::vector<bool> &lv) {
    ui::card(x, y, w, h, BORDER);
    int n = std::min<int>(kinds.size(), pins::count());
    ui::textAt(x + 6, y + 5, "PIN I/O", A_SCOPE, 1);
    int act = 0;
    for (int i = 0; i < n; i++) act += hist.edges(i, 40) > 0;
    String as = act ? strf("%d act", act) : String("idle");
    ui::textAt(x + w - 6 - 6 * as.length(), y + 5, as, act ? WARN : DIM, 1);
    int rowH = 28, maxRows = (h - 70) / rowH;
    int ry = y + 17;
    for (int i = 0; i < n && i < maxRows; i++, ry += rowH) {
        Kind k = kinds[i];
        ui::textAt(x + 6, ry + 1, pins::at(i).label, k == OFF ? DIM : TEXT, 1);
        ui::textAt(x + 36, ry + 1, kindShort(k), kindColor(k), 1);
        led(x + w - 11, ry + 4, 3, k != OFF && lv[i], k == PWM ? A_SIG : GOOD);
        if (k == OFF) { canvas.fillRect(x + 6, ry + 11, w - 12, 12, BG); ui::textAt(x + 10, ry + 13, "busy", DIM, 1); }
        else trace(x + 6, ry + 11, w - 12, 12, hist, i, lv[i] ? GOOD : A_SCOPE);
    }
    int sy = y + h - 56;
    ui::textAt(x + 6, sy, "header", DIM, 1);
    strip(x + 4, sy + 11, w - 8, kinds, lv, -1);
    int hi = 0;
    for (int i = 0; i < n; i++) hi += kinds[i] != OFF && lv[i];
    ui::textAt(x + 6, y + h - 11, strf("%d/%d high", hi, n), MUTED, 1);
}

} // namespace pinviz

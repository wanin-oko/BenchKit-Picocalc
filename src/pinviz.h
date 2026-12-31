#pragma once
// Pin I/O graphics shared by the home screen and the GPIO tools:
// level history, digital traces, LEDs, PWM waveforms and a header-strip diagram.
#include "ui.h"
#include <vector>

namespace pinviz {

enum Kind { IN, IN_PU, IN_PD, OUT_LO, OUT_HI, PWM, OFF };

// Ring of level snapshots; bit i of each entry = level of probe pin i.
struct History {
    static const int N = 320;
    uint32_t ring[N] = {0};
    int head = 0, filled = 0;
    void push(uint32_t mask);
    void clear() { head = filled = 0; }
    bool at(int age, int pin) const; // age 0 = newest
    int edges(int pin, int window) const;
};

uint16_t mix(uint16_t a, uint16_t b, int t256); // t=0 -> a, 256 -> b
uint16_t kindColor(Kind k);
const char *kindShort(Kind k); // "IN", "PU", "PD", "LO", "HI", "PWM", "--"

void led(int cx, int cy, int r, bool on, uint16_t col);
// Digital trace, newest sample on the right, 1 px per sample.
void trace(int x, int y, int w, int h, const History &hist, int pin, uint16_t col);
// Ideal PWM waveform, scrolls with time.
void pwmWave(int x, int y, int w, int h, float duty, uint16_t col, int cycles = 3);
// Header strip: one pad per probe pin, coloured by mode/level, sel highlighted (-1 none).
void strip(int x, int y, int w, const std::vector<Kind> &kinds, const std::vector<bool> &lv, int sel);

// Home-screen side panel: pin rows with LED + trace, strip and activity.
void sidePanel(int x, int y, int w, int h, const History &hist, const std::vector<Kind> &kinds,
               const std::vector<bool> &lv);

} // namespace pinviz

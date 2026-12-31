#pragma once
// Edge capture engine plus passive protocol decoders.
// A sampler thread pinned to one Cortex-A7 core (SCHED_FIFO) reads the GPIO
// input registers in a tight loop (memory mapped when running as root, else
// through the GPIO character device) and stores one event per level change
// with a nanosecond timestamp. With 128 MB of RAM the buffer holds millions of
// edges, so captures can be seconds long instead of 120 ms.
#include "io.h"
#include <vector>

namespace cap {

struct Ev {
    uint32_t v; // bit i = level of channel i
    uint64_t t; // ns since capture start
};

extern std::vector<Ev> buf;
extern size_t count;
extern bool overflow;
extern bool aborted;
extern double sampleRate; // achieved loop rate in Hz (for display)
extern std::vector<int> chPins; // channel -> probe pin

inline bool lvl(const Ev &e, int ch) { return ch >= 0 && ((e.v >> ch) & 1); }
inline float us(uint64_t ns) { return ns / 1000.0f; }

struct Opts {
    uint32_t windowUs = 100000;  // total window once started
    uint32_t idleUs = 0;         // stop after this long without edges (0 = off)
    uint32_t waitUs = 0;         // wait up to this long for the first edge (0 = start now)
    int trigCh = -1;             // trigger channel (-1 = any change)
    int trigEdge = 0;            // 0 any, 1 rising, 2 falling
    size_t maxEvents = 2000000;
    bool allowFast = true;
};
// Capture channels (probe pin indices). Returns number of events; first = initial state.
size_t capture(const std::vector<int> &pins, const Opts &o);
// Convenience matching the old API
size_t capture(const std::vector<int> &pins, uint32_t windowUs, uint32_t idleUs = 0, uint32_t waitUs = 0);
String engineInfo();
String timerInfo(); // time base used for edge timestamps

// exports (into the data dir), return path
String exportVCD(const std::vector<String> &names);
String exportCSV(const std::vector<String> &names);

// ---- decoders: human readable lines (channel indices, not pins) ----
struct Line { String text; uint16_t color; };
void decodeI2C(int sda, int scl, std::vector<Line> &out);
void decodeSPI(int sck, int mosi, int miso, int cs, int mode, bool lsbFirst, std::vector<Line> &out);
void decodeOneWire(int ch, std::vector<Line> &out);
void decodeWS2812(int ch, std::vector<Line> &out);
void decodeUARTsw(int ch, uint32_t baud, bool invert, std::vector<Line> &out);
void decodeIR(int ch, std::vector<Line> &out); // NEC / RC5 / Sony / raw
struct PulseStats {
    uint32_t edges = 0, periods = 0;
    float freqHz = 0, duty = 0, highUs = 0, lowUs = 0, minHighUs = 0, maxHighUs = 0, minPulseUs = 0;
};
PulseStats pulseStats(int ch);
uint32_t guessBaud(int ch);
} // namespace cap

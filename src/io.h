#pragma once
// Linux I/O wrappers: GPIO (chardev v2 + optional memory-mapped fast read),
// I2C (i2c-dev or bit-banged on any two header pins), SPI (spidev), UART
// (termios2, any baud), ADC (IIO), PWM (sysfs or software).
#include "core/compat.h"
#include <vector>

// ---------------------------------------------------------------- header pins
// A probe pin = one GPIO line with a friendly label. Loaded from pins.conf;
// defaults are the PicoCalc side header (J703) as wired to the Luckfox Lyra.
struct PinDef {
    String label;   // "GP2"
    String bank;    // "gpio0" (chip label) or "gpiochip0"
    int line = 0;   // line offset in that bank
    String note;    // shown in the pin picker / pinout
    int chip = -1;  // resolved /dev/gpiochipN
};
namespace pins {
void load();                     // reads <data>/pins.conf (creates it on first run)
const std::vector<PinDef> &all();
int count();
const PinDef &at(int i);
String name(int i);              // "GP2" or "--"
int next(int cur, int dir, bool allowNone, const std::vector<int> &skip = {});
} // namespace pins

namespace gpio {
enum Mode { IN, IN_PU, IN_PD, OUT, OUT_OD };
bool setMode(int pin, Mode m, int initial = 0);
Mode mode(int pin);
bool read(int pin);
void write(int pin, bool v);
void release(int pin);
void releaseAll();
// Bulk sample of up to 32 probe pins: bit i = level of pins[i].
uint32_t readMask(const std::vector<int> &pins);
// Fast path: memory-mapped GPIO_EXT_PORT reads (root, Rockchip GPIO v1/v2).
bool fastAvailable();
String fastInfo();
// Edge events from the kernel (timestamped in ns, no polling).
struct Edge { uint64_t tNs; int pin; bool rising; };
bool watchEdges(const std::vector<int> &pins);
int readEdges(std::vector<Edge> &out, int timeoutMs);
void stopEdges();
// Bulk sampler used by the capture engine: one request per bank, or mmap.
struct Bulk {
    bool open(const std::vector<int> &pins, bool allowFast = true);
    uint32_t read(); // bit i = pins[i]
    // Raw register access for the capture hot loop (mmap only, up to two banks).
    bool rawRegs(volatile uint32_t *&r0, uint32_t &m0, volatile uint32_t *&r1, uint32_t &m1) const;
    uint32_t remap(uint32_t w0, uint32_t w1) const; // raw words -> bit i = pins[i]
    void close();
    bool fast() const { return useFast; }
    ~Bulk() { close(); }
    struct Grp { int fd = -1; int chip = -1; std::vector<int> idx; std::vector<int> lines; volatile uint32_t *reg = nullptr; };
    std::vector<Grp> grps;
    bool useFast = false;
};
} // namespace gpio

// ---------------------------------------------------------------- I2C
namespace i2c {
struct Bus {
    String name;      // "/dev/i2c-1" or "soft GP2/GP3"
    int devNum = -1;  // i2c-dev number, -1 = software
    int sda = -1, scl = -1;
};
std::vector<Bus> buses(); // kernel buses + one software bus on header pins
bool open(const Bus &b, uint32_t hz = 100000);
void close();
bool probe(uint8_t addr);
bool write(uint8_t addr, const uint8_t *d, size_t n);
bool read(uint8_t addr, uint8_t *d, size_t n);
bool writeRead(uint8_t addr, const uint8_t *w, size_t wn, uint8_t *r, size_t rn);
bool readReg(uint8_t addr, uint8_t reg, uint8_t *d, size_t n);
bool writeReg(uint8_t addr, uint8_t reg, uint8_t v);
const char *guess(uint8_t addr); // common device at that address
String busName();
} // namespace i2c

// ---------------------------------------------------------------- SPI
namespace spi {
std::vector<String> devices(); // /dev/spidevX.Y
bool open(const String &dev, uint32_t hz, int mode, bool lsb = false);
void close();
bool transfer(const uint8_t *tx, uint8_t *rx, size_t n);
} // namespace spi

// ---------------------------------------------------------------- UART
namespace uart {
std::vector<String> ports(); // ttyS*, ttyUSB*, ttyACM*, ttyAMA*
struct Port {
    int fd = -1;
    String dev;
    bool open(const String &d, uint32_t baud, bool invert = false);
    void close();
    bool setBaud(uint32_t baud);
    int read(uint8_t *b, size_t n);   // non-blocking
    int write(const uint8_t *b, size_t n);
    int write(const String &s) { return write((const uint8_t *)s.c_str(), s.length()); }
    bool isOpen() const { return fd >= 0; }
    ~Port() { close(); }
};
} // namespace uart

// ---------------------------------------------------------------- ADC (IIO)
namespace adc {
struct Chan { String name; String rawPath; float scale = 1; }; // volts = raw*scale/1000
std::vector<Chan> channels();
float readVolts(const Chan &c); // NAN on error
int readRaw(const Chan &c);
// Sample n values at rateHz (0 = as fast as possible); returns achieved S/s.
double sampleBlock(const Chan &c, std::vector<float> &out, size_t n, uint32_t rateHz);
String label(const Chan &c); // user label from adc.conf, or ""
// External ADS1115 on the active I2C bus (channel 0-3, single ended, +-4.096 V).
float ads1115(uint8_t addr, int ch);
} // namespace adc

// ---------------------------------------------------------------- PWM
namespace pwm {
struct Chan { int chip; int ch; String name; };
std::vector<Chan> channels(); // /sys/class/pwm
bool hwStart(const Chan &c, double hz, double duty, bool inverted = false);
void hwStop(const Chan &c);
// Software PWM on any GPIO pin (thread, ~1 us jitter, practical up to ~5 kHz).
bool softStart(int pin, double hz, double duty);
void softUpdate(double hz, double duty);
void softStop();
} // namespace pwm

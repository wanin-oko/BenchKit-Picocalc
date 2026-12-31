#include "io.h"
#include "hal.h"
#include <asm/ioctls.h>
#include <asm/termbits.h>
#include <atomic>
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <linux/spi/spidev.h>
#include <map>
#include <poll.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

// ======================================================================== pins
namespace pins {
static std::vector<PinDef> P;

static const char *DEFAULT_CONF =
    "# BenchKit pin map: label  bank  line  note\n"
    "# bank is the gpiochip label (gpio0..gpio4) or gpiochipN. Defaults are the\n"
    "# PicoCalc side header J703 with a Luckfox Lyra (RM_IOn = gpio0 line n for n<24).\n"
    "GP2  gpio0 12 J703-2 RM_IO12, keep floating at power-on (USB storage strap)\n"
    "GP3  gpio0 13 J703-3 RM_IO13, keep floating at power-on (download strap)\n"
    "GP4  gpio0 0  J703-4 RM_IO0, used by PWM audio mod on some images\n"
    "GP5  gpio0 1  J703-5 RM_IO1\n"
    "GP21 gpio1 11 J703-6 RM_IO26 (GPIO1_B3)\n"
    "GP28 gpio1 9  J703-7 RM_IO24 (GPIO1_B1)\n";

static int resolveChip(const String &bank) {
    for (auto &n : hal::listDir("/dev", "gpiochip")) {
        String dev = "/dev/" + n;
        int fd = ::open(dev.c_str(), O_RDONLY);
        if (fd < 0) continue;
        gpiochip_info ci{};
        int r = ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &ci);
        ::close(fd);
        if (r) continue;
        if (bank == ci.label || bank == ci.name || bank == n) return (int)String(n.substring(8)).toInt();
    }
    // gpio0 -> gpiochip0 as a last resort
    if (bank.startsWith("gpio") && !bank.startsWith("gpiochip")) return (int)bank.substring(4).toInt();
    return -1;
}

void load() {
    P.clear();
    String conf = hal::sdRead("pins.conf");
    if (conf.isEmpty()) {
        conf = DEFAULT_CONF;
        hal::sdWrite("pins.conf", conf);
    }
    int i = 0;
    while (i < conf.length()) {
        int e = conf.indexOf('\n', i);
        if (e < 0) e = conf.length();
        String l = conf.substring(i, e);
        i = e + 1;
        l.trim();
        if (l.isEmpty() || l[0] == '#') continue;
        char lab[32] = {0}, bank[32] = {0};
        int line = 0, used = 0;
        if (sscanf(l.c_str(), "%31s %31s %d %n", lab, bank, &line, &used) < 3) continue;
        PinDef d;
        d.label = lab; d.bank = bank; d.line = line;
        d.note = used ? l.substring(used) : "";
        d.chip = resolveChip(d.bank);
        P.push_back(d);
    }
}
const std::vector<PinDef> &all() { return P; }
int count() { return (int)P.size(); }
const PinDef &at(int i) { return P[i]; }
String name(int i) { return i < 0 || i >= count() ? String("--") : P[i].label; }
int next(int cur, int dir, bool allowNone, const std::vector<int> &skip) {
    int total = count() + (allowNone ? 1 : 0);
    if (!total) return -1;
    int pos = cur < 0 ? count() : cur;
    for (int k = 0; k < total; k++) {
        pos = (pos + dir + total) % total;
        int cand = pos == count() ? -1 : pos;
        if (cand >= 0 && std::find(skip.begin(), skip.end(), cand) != skip.end()) continue;
        return cand;
    }
    return cur;
}
} // namespace pins

// ======================================================================== gpio
namespace gpio {
struct St { int fd = -1; Mode m = IN; };
static std::map<int, St> S;
static std::map<int, int> chipFds;

static int chipFd(int chip) {
    auto it = chipFds.find(chip);
    if (it != chipFds.end()) return it->second;
    int fd = ::open(("/dev/gpiochip" + String(chip)).c_str(), O_RDWR | O_CLOEXEC);
    chipFds[chip] = fd;
    return fd;
}
static uint64_t flagsFor(Mode m) {
    switch (m) {
        case IN: return GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_BIAS_DISABLED;
        case IN_PU: return GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
        case IN_PD: return GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_BIAS_PULL_DOWN;
        case OUT: return GPIO_V2_LINE_FLAG_OUTPUT;
        case OUT_OD: return GPIO_V2_LINE_FLAG_OUTPUT | GPIO_V2_LINE_FLAG_OPEN_DRAIN | GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
    }
    return GPIO_V2_LINE_FLAG_INPUT;
}

bool setMode(int pin, Mode m, int initial) {
    if (pin < 0 || pin >= pins::count()) return false;
    const PinDef &d = pins::at(pin);
    auto &st = S[pin];
    if (st.fd >= 0) {
        gpio_v2_line_config cfg{};
        cfg.flags = flagsFor(m);
        if (m == OUT || m == OUT_OD) {
            cfg.num_attrs = 1;
            cfg.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
            cfg.attrs[0].attr.values = initial ? 1 : 0;
            cfg.attrs[0].mask = 1;
        }
        if (ioctl(st.fd, GPIO_V2_LINE_SET_CONFIG_IOCTL, &cfg) == 0) { st.m = m; return true; }
        ::close(st.fd);
        st.fd = -1;
    }
    int cfd = chipFd(d.chip);
    if (cfd < 0) return false;
    gpio_v2_line_request rq{};
    rq.offsets[0] = d.line;
    rq.num_lines = 1;
    strncpy(rq.consumer, "benchkit", sizeof rq.consumer);
    rq.config.flags = flagsFor(m);
    if (m == OUT || m == OUT_OD) {
        rq.config.num_attrs = 1;
        rq.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
        rq.config.attrs[0].attr.values = initial ? 1 : 0;
        rq.config.attrs[0].mask = 1;
    }
    if (ioctl(cfd, GPIO_V2_GET_LINE_IOCTL, &rq)) {
        // some controllers reject bias flags; retry without them
        rq.config.flags &= ~(uint64_t)(GPIO_V2_LINE_FLAG_BIAS_DISABLED | GPIO_V2_LINE_FLAG_BIAS_PULL_UP | GPIO_V2_LINE_FLAG_BIAS_PULL_DOWN);
        if (ioctl(cfd, GPIO_V2_GET_LINE_IOCTL, &rq)) return false;
    }
    st.fd = rq.fd;
    st.m = m;
    return true;
}
Mode mode(int pin) { auto it = S.find(pin); return it == S.end() || it->second.fd < 0 ? IN : it->second.m; }
bool read(int pin) {
    auto it = S.find(pin);
    if (it == S.end() || it->second.fd < 0) { if (!setMode(pin, IN)) return false; it = S.find(pin); }
    gpio_v2_line_values v{};
    v.mask = 1;
    if (ioctl(it->second.fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &v)) return false;
    return v.bits & 1;
}
void write(int pin, bool val) {
    auto it = S.find(pin);
    if (it == S.end() || it->second.fd < 0 || (it->second.m != OUT && it->second.m != OUT_OD)) {
        setMode(pin, OUT, val);
        return;
    }
    gpio_v2_line_values v{};
    v.mask = 1;
    v.bits = val ? 1 : 0;
    ioctl(it->second.fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &v);
}
void release(int pin) {
    auto it = S.find(pin);
    if (it == S.end()) return;
    if (it->second.fd >= 0) ::close(it->second.fd);
    S.erase(it);
}
void releaseAll() {
    for (auto &kv : S) if (kv.second.fd >= 0) ::close(kv.second.fd);
    S.clear();
}
uint32_t readMask(const std::vector<int> &p) {
    uint32_t m = 0;
    for (size_t i = 0; i < p.size(); i++) if (p[i] >= 0 && read(p[i])) m |= 1u << i;
    return m;
}

// ---- memory-mapped fast read ----
struct Fast { volatile uint32_t *base = nullptr; uint32_t ext = 0x70; uint32_t phys = 0; };
static std::map<int, Fast> fastMap;
static int memFd = -2;
static Fast *fastFor(int chip) {
    auto it = fastMap.find(chip);
    if (it != fastMap.end()) return it->second.base ? &it->second : nullptr;
    Fast f;
    fastMap[chip] = f;
    if (memFd == -2) memFd = ::open("/dev/mem", O_RDONLY | O_SYNC | O_CLOEXEC);
    if (memFd < 0) return nullptr;
    char link[512] = {0};
    String sys = "/sys/bus/gpio/devices/gpiochip" + String(chip);
    if (readlink(sys.c_str(), link, sizeof link - 1) <= 0) return nullptr;
    // path contains ".../ff940000.gpio/gpiochip0"
    const char *g = strstr(link, ".gpio");
    if (!g) return nullptr;
    const char *s = g;
    while (s > link && isxdigit((unsigned char)s[-1])) s--;
    uint32_t phys = strtoul(s, nullptr, 16);
    if (!phys) return nullptr;
    void *m = mmap(nullptr, 4096, PROT_READ, MAP_SHARED, memFd, phys & ~0xFFFu);
    if (m == MAP_FAILED) return nullptr;
    f.base = (volatile uint32_t *)((uint8_t *)m + (phys & 0xFFF));
    f.phys = phys;
    // Rockchip GPIO v2 has a version id at 0x78 and EXT_PORT at 0x70; v1 has EXT_PORT at 0x50.
    uint32_t ver = f.base[0x78 / 4];
    f.ext = ver ? 0x70 : 0x50;
    fastMap[chip] = f;
    return &fastMap[chip];
}
bool fastAvailable() {
    if (!pins::count()) return false;
    return fastFor(pins::at(0).chip) != nullptr;
}
String fastInfo() {
    String s;
    for (int i = 0; i < pins::count(); i++) {
        Fast *f = fastFor(pins::at(i).chip);
        if (f) { s = strf("mmap GPIO @%08X ext+%02X", f->phys, f->ext); break; }
    }
    return s.isEmpty() ? String("chardev (no /dev/mem)") : s;
}

bool Bulk::open(const std::vector<int> &p, bool allowFast) {
    close();
    useFast = allowFast;
    for (size_t i = 0; i < p.size(); i++) {
        if (p[i] < 0) continue;
        const PinDef &d = pins::at(p[i]);
        Grp *g = nullptr;
        for (auto &x : grps) if (x.chip == d.chip) g = &x;
        if (!g) { grps.push_back(Grp()); g = &grps.back(); g->chip = d.chip; }
        g->idx.push_back((int)i);
        g->lines.push_back(d.line);
    }
    for (auto &g : grps) {
        for (int pin : p) if (pin >= 0 && pins::at(pin).chip == g.chip) release(pin);
        // always hold the lines as inputs so nobody drives them
        int cfd = chipFd(g.chip);
        if (cfd < 0) return false;
        gpio_v2_line_request rq{};
        for (size_t k = 0; k < g.lines.size(); k++) rq.offsets[k] = g.lines[k];
        rq.num_lines = g.lines.size();
        strncpy(rq.consumer, "benchkit-cap", sizeof rq.consumer);
        rq.config.flags = GPIO_V2_LINE_FLAG_INPUT;
        if (ioctl(cfd, GPIO_V2_GET_LINE_IOCTL, &rq)) return false;
        g.fd = rq.fd;
        Fast *f = allowFast ? fastFor(g.chip) : nullptr;
        if (f) g.reg = f->base + f->ext / 4;
        else useFast = false;
    }
    return !grps.empty();
}
uint32_t Bulk::read() {
    uint32_t m = 0;
    if (useFast) {
        for (auto &g : grps) {
            uint32_t v = *g.reg;
            for (size_t k = 0; k < g.idx.size(); k++) if ((v >> g.lines[k]) & 1) m |= 1u << g.idx[k];
        }
        return m;
    }
    for (auto &g : grps) {
        gpio_v2_line_values v{};
        v.mask = (1ull << g.lines.size()) - 1;
        if (ioctl(g.fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &v)) continue;
        for (size_t k = 0; k < g.idx.size(); k++) if ((v.bits >> k) & 1) m |= 1u << g.idx[k];
    }
    return m;
}
bool Bulk::rawRegs(volatile uint32_t *&r0, uint32_t &m0, volatile uint32_t *&r1, uint32_t &m1) const {
    if (!useFast || grps.empty() || grps.size() > 2) return false;
    r0 = grps[0].reg; m0 = 0;
    for (int l : grps[0].lines) m0 |= 1u << l;
    r1 = nullptr; m1 = 0;
    if (grps.size() == 2) { r1 = grps[1].reg; for (int l : grps[1].lines) m1 |= 1u << l; }
    return true;
}
uint32_t Bulk::remap(uint32_t w0, uint32_t w1) const {
    uint32_t m = 0;
    for (size_t gi = 0; gi < grps.size() && gi < 2; gi++) {
        uint32_t v = gi ? w1 : w0;
        const Grp &g = grps[gi];
        for (size_t k = 0; k < g.idx.size(); k++) if ((v >> g.lines[k]) & 1) m |= 1u << g.idx[k];
    }
    return m;
}
void Bulk::close() {    for (auto &g : grps) if (g.fd >= 0) ::close(g.fd);
    grps.clear();
}

// ---- kernel edge events ----
struct EdgeGrp { int fd; std::vector<int> pins; };
static std::vector<EdgeGrp> eg;
bool watchEdges(const std::vector<int> &p) {
    stopEdges();
    std::map<int, std::vector<int>> byChip;
    for (int pin : p) if (pin >= 0) { release(pin); byChip[pins::at(pin).chip].push_back(pin); }
    for (auto &kv : byChip) {
        int cfd = chipFd(kv.first);
        if (cfd < 0) return false;
        gpio_v2_line_request rq{};
        for (size_t k = 0; k < kv.second.size(); k++) rq.offsets[k] = pins::at(kv.second[k]).line;
        rq.num_lines = kv.second.size();
        strncpy(rq.consumer, "benchkit-edge", sizeof rq.consumer);
        rq.config.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_RISING | GPIO_V2_LINE_FLAG_EDGE_FALLING;
        rq.event_buffer_size = 4096;
        if (ioctl(cfd, GPIO_V2_GET_LINE_IOCTL, &rq)) return false;
        eg.push_back({rq.fd, kv.second});
    }
    return !eg.empty();
}
int readEdges(std::vector<Edge> &out, int timeoutMs) {
    if (eg.empty()) return 0;
    std::vector<pollfd> pf;
    for (auto &g : eg) pf.push_back({g.fd, POLLIN, 0});
    if (::poll(pf.data(), pf.size(), timeoutMs) <= 0) return 0;
    int n = 0;
    for (size_t i = 0; i < eg.size(); i++) {
        if (!(pf[i].revents & POLLIN)) continue;
        gpio_v2_line_event ev[64];
        ssize_t r = ::read(eg[i].fd, ev, sizeof ev);
        for (int k = 0; k < r / (ssize_t)sizeof(gpio_v2_line_event); k++) {
            int pin = -1;
            for (int p : eg[i].pins) if ((uint32_t)pins::at(p).line == ev[k].offset) pin = p;
            out.push_back({ev[k].timestamp_ns, pin, ev[k].id == GPIO_V2_LINE_EVENT_RISING_EDGE});
            n++;
        }
    }
    return n;
}
void stopEdges() {
    for (auto &g : eg) ::close(g.fd);
    eg.clear();
}
} // namespace gpio

namespace hal {
void releasePins() {
    pwm::softStop();
    gpio::stopEdges();
    gpio::releaseAll();
}
} // namespace hal

// ======================================================================== i2c
namespace i2c {
static int fd = -1;
static Bus cur;
static uint32_t halfUs = 5;

std::vector<Bus> buses() {
    std::vector<Bus> v;
    for (auto &n : hal::listDir("/dev", "i2c-")) {
        Bus b;
        b.devNum = (int)n.substring(4).toInt();
        String nm = hal::readFile("/sys/class/i2c-dev/" + n + "/name", 64);
        nm.trim();
        b.name = "/dev/" + n + (nm.isEmpty() ? String("") : "  " + nm.substring(0, 24));
        v.push_back(b);
    }
    int sda = -1, scl = -1;
    for (int i = 0; i < pins::count(); i++) {
        if (pins::at(i).label == "GP2") sda = i;
        if (pins::at(i).label == "GP3") scl = i;
    }
    if (sda < 0 && pins::count() >= 2) { sda = 0; scl = 1; }
    if (sda >= 0) {
        Bus b;
        b.sda = sda; b.scl = scl;
        b.name = "soft  SDA " + pins::name(sda) + " / SCL " + pins::name(scl);
        v.push_back(b);
    }
    return v;
}
String busName() { return cur.name; }

// ---- bit-banged master (open drain via gpio chardev) ----
static inline void dly() { delayMicroseconds(halfUs); }
static inline void sdaW(bool v) { gpio::write(cur.sda, v); }
static inline void sclW(bool v) {
    gpio::write(cur.scl, v);
    if (v) { uint32_t t = 0; while (!gpio::read(cur.scl) && t++ < 1000) delayMicroseconds(1); } // clock stretching
}
static inline bool sdaR() { return gpio::read(cur.sda); }
static void start() { sdaW(1); sclW(1); dly(); sdaW(0); dly(); sclW(0); dly(); }
static void stop() { sdaW(0); dly(); sclW(1); dly(); sdaW(1); dly(); }
static bool wbyte(uint8_t b) {
    for (int i = 7; i >= 0; i--) { sdaW((b >> i) & 1); dly(); sclW(1); dly(); sclW(0); }
    sdaW(1); dly(); sclW(1); dly();
    bool ack = !sdaR();
    sclW(0); dly();
    return ack;
}
static uint8_t rbyte(bool ack) {
    uint8_t b = 0;
    sdaW(1);
    for (int i = 0; i < 8; i++) { dly(); sclW(1); dly(); b = (b << 1) | sdaR(); sclW(0); }
    sdaW(!ack); dly(); sclW(1); dly(); sclW(0); sdaW(1);
    return b;
}

bool open(const Bus &b, uint32_t hz) {
    close();
    cur = b;
    if (b.devNum >= 0) {
        fd = ::open(("/dev/i2c-" + String(b.devNum)).c_str(), O_RDWR | O_CLOEXEC);
        return fd >= 0;
    }
    halfUs = std::max<uint32_t>(1, 500000 / std::max<uint32_t>(hz, 1000));
    bool ok = gpio::setMode(b.sda, gpio::OUT_OD, 1) && gpio::setMode(b.scl, gpio::OUT_OD, 1);
    if (ok) { // bus recovery: clock out a stuck slave
        for (int i = 0; i < 9 && !sdaR(); i++) { sclW(0); dly(); sclW(1); dly(); }
        stop();
    }
    return ok;
}
void close() {
    if (fd >= 0) ::close(fd);
    fd = -1;
    if (cur.devNum < 0 && cur.sda >= 0) { gpio::release(cur.sda); gpio::release(cur.scl); }
    cur = Bus();
}
bool writeRead(uint8_t a, const uint8_t *w, size_t wn, uint8_t *r, size_t rn) {
    if (fd >= 0) {
        i2c_msg m[2];
        int n = 0;
        if (wn) m[n++] = {a, 0, (uint16_t)wn, (uint8_t *)w};
        if (rn) m[n++] = {a, I2C_M_RD, (uint16_t)rn, r};
        if (!n) { // zero-length write probe
            uint8_t dummy;
            m[0] = {a, I2C_M_RD, 1, &dummy};
            n = 1;
        }
        i2c_rdwr_ioctl_data d{m, (uint32_t)n};
        return ioctl(fd, I2C_RDWR, &d) >= 0;
    }
    if (cur.sda < 0) return false;
    bool ok = true;
    if (wn || !rn) {
        start();
        ok = wbyte(a << 1);
        for (size_t i = 0; ok && i < wn; i++) ok = wbyte(w[i]);
        if (!ok || !rn) { stop(); return ok; }
    }
    start();
    ok = wbyte((a << 1) | 1);
    for (size_t i = 0; ok && i < rn; i++) r[i] = rbyte(i + 1 < rn);
    stop();
    return ok;
}
bool probe(uint8_t a) {
    if (fd >= 0) {
        // same policy as i2cdetect: read probe for EEPROM ranges, quick write elsewhere
        if ((a >= 0x30 && a <= 0x37) || (a >= 0x50 && a <= 0x5F)) { uint8_t b; return writeRead(a, nullptr, 0, &b, 1); }
        if (ioctl(fd, I2C_SLAVE, a) < 0) return false;
        i2c_smbus_ioctl_data q{I2C_SMBUS_WRITE, 0, I2C_SMBUS_QUICK, nullptr};
        return ioctl(fd, I2C_SMBUS, &q) >= 0;
    }
    return writeRead(a, nullptr, 0, nullptr, 0);
}
bool write(uint8_t a, const uint8_t *d, size_t n) { return writeRead(a, d, n, nullptr, 0); }
bool read(uint8_t a, uint8_t *d, size_t n) { return writeRead(a, nullptr, 0, d, n); }
bool readReg(uint8_t a, uint8_t reg, uint8_t *d, size_t n) { return writeRead(a, &reg, 1, d, n); }
bool writeReg(uint8_t a, uint8_t reg, uint8_t v) { uint8_t b[2] = {reg, v}; return write(a, b, 2); }

const char *guess(uint8_t a) {
    switch (a) {
        case 0x0C: return "AK8975 mag";
        case 0x1D: return "ADXL345 / LIS3DH";
        case 0x1E: return "HMC5883 / LSM303";
        case 0x1F: return "PicoCalc keyboard MCU";
        case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: return "PCF8574 / MCP23017";
        case 0x29: return "VL53L0X / TSL2591";
        case 0x38: case 0x39: return "AHT20 / PCF8574A";
        case 0x3C: case 0x3D: return "SSD1306 OLED";
        case 0x40: case 0x41: case 0x44: case 0x45: return "INA219 / SHT3x / HDC";
        case 0x48: case 0x49: case 0x4A: case 0x4B: return "ADS1115 / TMP102 / LM75";
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57: return "24Cxx EEPROM";
        case 0x5A: return "MLX90614 / CCS811";
        case 0x5C: return "AM2320 / BH1750";
        case 0x60: return "MCP4725 / Si5351";
        case 0x62: return "SCD4x CO2";
        case 0x68: return "MPU6050 / DS3231 RTC";
        case 0x69: return "MPU6050 / BMI270";
        case 0x70: return "TCA9548 mux / HT16K33";
        case 0x76: case 0x77: return "BME280 / BMP280 / MS5611";
    }
    return "";
}
} // namespace i2c

// ======================================================================== spi
namespace spi {
static int fd = -1;
static uint32_t speed = 1000000;
std::vector<String> devices() {
    std::vector<String> v;
    for (auto &n : hal::listDir("/dev", "spidev")) v.push_back("/dev/" + n);
    return v;
}
bool open(const String &dev, uint32_t hz, int mode, bool lsb) {
    close();
    fd = ::open(dev.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    uint8_t m = mode & 3, bits = 8, l = lsb;
    speed = hz;
    ioctl(fd, SPI_IOC_WR_MODE, &m);
    ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits);
    ioctl(fd, SPI_IOC_WR_LSB_FIRST, &l);
    ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed);
    return true;
}
void close() { if (fd >= 0) ::close(fd); fd = -1; }
bool transfer(const uint8_t *tx, uint8_t *rx, size_t n) {
    if (fd < 0) return false;
    spi_ioc_transfer t{};
    t.tx_buf = (uintptr_t)tx;
    t.rx_buf = (uintptr_t)rx;
    t.len = n;
    t.speed_hz = speed;
    t.bits_per_word = 8;
    return ioctl(fd, SPI_IOC_MESSAGE(1), &t) >= 0;
}
} // namespace spi

// ======================================================================== uart
namespace uart {
std::vector<String> ports() {
    std::vector<String> v;
    for (const char *pre : {"ttyUSB", "ttyACM", "ttyS", "ttyAMA", "ttyFIQ"})
        for (auto &n : hal::listDir("/dev", pre)) {
            String d = "/dev/" + n;
            // skip legacy 8250 placeholders that have no hardware behind them
            if (String(pre) == "ttyS" && !hal::exists("/sys/class/tty/" + n + "/device")) continue;
            v.push_back(d);
        }
    return v;
}
bool Port::open(const String &d, uint32_t baud, bool) {
    close();
    fd = ::open(d.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return false;
    dev = d;
    if (!setBaud(baud)) { close(); return false; }
    return true;
}
bool Port::setBaud(uint32_t baud) {
    termios2 t{};
    if (ioctl(fd, TCGETS2, &t)) return false;
    t.c_iflag = 0; t.c_oflag = 0; t.c_lflag = 0;
    t.c_cflag = CS8 | CREAD | CLOCAL | BOTHER;
    t.c_ispeed = t.c_ospeed = baud;
    t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
    return ioctl(fd, TCSETS2, &t) == 0;
}
void Port::close() { if (fd >= 0) ::close(fd); fd = -1; }
int Port::read(uint8_t *b, size_t n) { if (fd < 0) return 0; int r = ::read(fd, b, n); return r < 0 ? 0 : r; }
int Port::write(const uint8_t *b, size_t n) { if (fd < 0) return 0; int r = ::write(fd, b, n); return r < 0 ? 0 : r; }
} // namespace uart

// ======================================================================== adc
namespace adc {
std::vector<Chan> channels() {
    std::vector<Chan> v;
    String root = "/sys/bus/iio/devices/";
    for (auto &d : hal::listDir(root, "iio:device")) {
        String dir = root + d + "/";
        String nm = hal::readFile(dir + "name", 64);
        nm.trim();
        String common = hal::readFile(dir + "in_voltage_scale", 32);
        for (auto &f : hal::listDir(dir, "in_voltage")) {
            if (!f.endsWith("_raw")) continue;
            String base = f.substring(0, f.length() - 4); // in_voltage2
            String sc = hal::readFile(dir + base + "_scale", 32);
            if (sc.isEmpty()) sc = common;
            Chan c;
            c.name = (nm.isEmpty() ? d : nm) + " ch" + base.substring(10);
            c.rawPath = dir + f;
            c.scale = sc.isEmpty() ? 1.0f : sc.toFloat();
            v.push_back(c);
        }
    }
    return v;
}
// sysfs ADC reads are the bottleneck: keep each *_raw file open and pread() it
// instead of open/read/close per sample (several times faster on the Lyra).
static std::map<std::string, int> rawFds;
static int rawFd(const Chan &c) {
    auto it = rawFds.find(c.rawPath.c_str());
    if (it != rawFds.end()) return it->second;
    int fd = ::open(c.rawPath.c_str(), O_RDONLY);
    rawFds[c.rawPath.c_str()] = fd;
    return fd;
}
int readRaw(const Chan &c) {
    int fd = rawFd(c);
    if (fd < 0) return -1;
    char b[24];
    ssize_t n = pread(fd, b, sizeof b - 1, 0);
    if (n <= 0) return -1;
    b[n] = 0;
    return atoi(b);
}
float readVolts(const Chan &c) {
    int r = readRaw(c);
    return r < 0 ? NAN : r * c.scale / 1000.0f;
}
double sampleBlock(const Chan &c, std::vector<float> &out, size_t n, uint32_t rateHz) {
    out.resize(n);
    int fd = rawFd(c);
    if (fd < 0) { std::fill(out.begin(), out.end(), NAN); return 0; }
    uint64_t per = rateHz ? 1000000000ull / rateHz : 0;
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t t0 = (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec, next = t0, t = t0;
    char b[24];
    for (size_t i = 0; i < n; i++) {
        ssize_t k = pread(fd, b, sizeof b - 1, 0);
        if (k > 0) { b[k] = 0; out[i] = atoi(b) * c.scale / 1000.0f; } else out[i] = NAN;
        if (per) {
            next += per;
            do { clock_gettime(CLOCK_MONOTONIC, &ts); t = (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec; } while (t < next);
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &ts);
    t = (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
    return t > t0 ? n * 1e9 / (double)(t - t0) : 0;
}
String label(const Chan &c) {
    // <data>/adc.conf: "<channel name> <label...>", e.g. "saradc ch2 Battery divider"
    String conf = hal::sdRead("adc.conf", 8192);
    int pos = 0;
    while (pos < (int)conf.length()) {
        int e = conf.indexOf('\n', pos);
        if (e < 0) e = conf.length();
        String l = conf.substring(pos, e);
        pos = e + 1;
        l.trim();
        if (l.isEmpty() || l[0] == '#') continue;
        if (l.startsWith(c.name + " ")) { String r = l.substring(c.name.length() + 1); r.trim(); return r; }
    }
    return "";
}
float ads1115(uint8_t addr, int ch) {
    uint16_t cfg = 0x8000 | ((4 + (ch & 3)) << 12) | (1 << 9) | (1 << 8) | (4 << 5) | 3;
    uint8_t w[3] = {1, (uint8_t)(cfg >> 8), (uint8_t)cfg};
    if (!i2c::write(addr, w, 3)) return NAN;
    delay(9);
    uint8_t r[2];
    if (!i2c::readReg(addr, 0, r, 2)) return NAN;
    return (int16_t)(r[0] << 8 | r[1]) * 4.096f / 32768.0f;
}
} // namespace adc

// ======================================================================== pwm
namespace pwm {
std::vector<Chan> channels() {
    std::vector<Chan> v;
    for (auto &n : hal::listDir("/sys/class/pwm", "pwmchip")) {
        int chip = (int)n.substring(7).toInt();
        int np = (int)hal::readFile("/sys/class/pwm/" + n + "/npwm", 16).toInt();
        char link[256] = {0};
        readlink(("/sys/class/pwm/" + n).c_str(), link, sizeof link - 1);
        String dev = link;
        int s = dev.lastIndexOf('/');
        dev = dev.substring(0, s);
        dev = dev.substring(dev.lastIndexOf('/') + 1);
        for (int c = 0; c < np; c++) v.push_back({chip, c, "pwm" + String(chip) + "." + String(c) + " " + dev.substring(0, 18)});
    }
    return v;
}
static String dirOf(const Chan &c) { return "/sys/class/pwm/pwmchip" + String(c.chip) + "/pwm" + String(c.ch); }
bool hwStart(const Chan &c, double hz, double duty, bool inv) {
    String d = dirOf(c);
    if (!hal::exists(d)) {
        hal::writeFile("/sys/class/pwm/pwmchip" + String(c.chip) + "/export", String(c.ch));
        for (int i = 0; i < 50 && !hal::exists(d + "/period"); i++) delay(10);
    }
    uint64_t per = (uint64_t)(1e9 / std::max(hz, 0.01)), dc = (uint64_t)(per * constrain(duty, 0.0, 1.0));
    hal::writeFile(d + "/enable", "0");
    hal::writeFile(d + "/duty_cycle", "0");
    if (!hal::writeFile(d + "/period", String((unsigned long long)per))) return false;
    hal::writeFile(d + "/duty_cycle", String((unsigned long long)dc));
    hal::writeFile(d + "/polarity", inv ? "inversed" : "normal");
    return hal::writeFile(d + "/enable", "1");
}
void hwStop(const Chan &c) {
    hal::writeFile(dirOf(c) + "/enable", "0");
    hal::writeFile("/sys/class/pwm/pwmchip" + String(c.chip) + "/unexport", String(c.ch));
}

static std::thread th;
static std::atomic<bool> run{false};
static std::atomic<double> sHz{1000}, sDuty{0.5};
static int sPin = -1;
bool softStart(int pin, double hz, double duty) {
    softStop();
    if (!gpio::setMode(pin, gpio::OUT, 0)) return false;
    sPin = pin; sHz = hz; sDuty = duty; run = true;
    th = std::thread([]() {
        sched_param sp{50};
        sched_setscheduler(0, SCHED_FIFO, &sp); // best effort, needs root
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        auto add = [&](uint64_t ns) { t.tv_nsec += ns; while (t.tv_nsec >= 1000000000) { t.tv_nsec -= 1000000000; t.tv_sec++; } };
        while (run) {
            uint64_t per = (uint64_t)(1e9 / std::max(0.1, sHz.load()));
            uint64_t hi = (uint64_t)(per * constrain(sDuty.load(), 0.0, 1.0));
            if (hi) { gpio::write(sPin, 1); add(hi); clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, nullptr); }
            if (per - hi) { gpio::write(sPin, 0); add(per - hi); clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, nullptr); }
        }
        gpio::write(sPin, 0);
    });
    return true;
}
void softUpdate(double hz, double duty) { sHz = hz; sDuty = duty; }
void softStop() {
    if (!run) return;
    run = false;
    if (th.joinable()) th.join();
}
} // namespace pwm

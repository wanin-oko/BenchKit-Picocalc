#include "capture.h"
#include "hal.h"
#include "ui.h"
#include <pthread.h>
#include <sched.h>
#include <csetjmp>
#include <csignal>
#include <sys/mman.h>
#include <thread>

namespace cap {

std::vector<Ev> buf;
size_t count = 0;
bool overflow = false, aborted = false;
double sampleRate = 0;
std::vector<int> chPins;
static bool lastFast = false;

String engineInfo() {
    return strf("%s, %.1f MS/s, %u edges", lastFast ? "mmap" : "chardev", sampleRate / 1e6, (unsigned)count);
}

static uint64_t nowNs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

// ---- fast time base: the ARM generic timer (CNTVCT), readable from user space
// when the kernel enables it (it does for the vDSO). Probed once; SIGILL -> fallback.
static bool cntOk = false;
static uint64_t cntHz = 1000000000ull;
#if defined(__arm__)
static inline uint64_t rdcnt() {
    uint32_t lo, hi;
    asm volatile("mrrc p15, 1, %0, %1, c14" : "=r"(lo), "=r"(hi));
    return ((uint64_t)hi << 32) | lo;
}
static sigjmp_buf probeJmp;
static void onIll(int) { siglongjmp(probeJmp, 1); }
static void probeCounter() {
    static bool done = false;
    if (done) return;
    done = true;
    struct sigaction sa{}, old{};
    sa.sa_handler = onIll;
    sigaction(SIGILL, &sa, &old);
    if (!sigsetjmp(probeJmp, 1)) {
        uint32_t f;
        asm volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(f));
        uint64_t a = rdcnt(), t0 = nowNs();
        while (nowNs() - t0 < 2000000) {}
        uint64_t b = rdcnt();
        if (f >= 1000000 && b > a) { cntHz = f; cntOk = true; }
    }
    sigaction(SIGILL, &old, nullptr);
}
#else
static inline uint64_t rdcnt() { return nowNs(); }
static void probeCounter() {}
#endif
static inline uint64_t ticks() { return cntOk ? rdcnt() : nowNs(); }
static inline uint64_t tickHz() { return cntOk ? cntHz : 1000000000ull; }

// ---- CPU governor: run captures at full clock, restore afterwards
struct PerfMode {
    std::vector<std::pair<String, String>> saved;
    PerfMode() {
        for (auto &c : hal::listDir("/sys/devices/system/cpu", "cpu")) {
            String p = "/sys/devices/system/cpu/" + c + "/cpufreq/scaling_governor";
            String g = hal::readFile(p, 32);
            g.trim();
            if (g.isEmpty() || g == "performance") continue;
            if (hal::writeFile(p, "performance")) saved.push_back({p, g});
        }
    }
    ~PerfMode() { for (auto &s : saved) hal::writeFile(s.first, s.second); }
};

String timerInfo() {
    probeCounter();
    return cntOk ? strf("CNTVCT %.0f MHz", cntHz / 1e6) : String("clock_gettime");
}

size_t capture(const std::vector<int> &pins, const Opts &o) {
    chPins = pins;
    count = 0;
    overflow = aborted = false;
    probeCounter();
    gpio::Bulk bulk;
    if (!bulk.open(pins, o.allowFast)) return 0;
    lastFast = bulk.fast();
    if (buf.size() < o.maxEvents) buf.resize(o.maxEvents);
    volatile uint32_t *r0 = nullptr, *r1 = nullptr;
    uint32_t m0 = 0, m1 = 0;
    bool raw = bulk.rawRegs(r0, m0, r1, m1);
    static std::vector<uint32_t> hiWord; // second bank word per event (raw mode)
    if (raw && r1 && hiWord.size() < o.maxEvents) hiWord.resize(o.maxEvents);
    mlock(buf.data(), o.maxEvents * sizeof(Ev));
    PerfMode perf;

    size_t n = 0;
    uint64_t loops = 0, tStart = 0, tEnd = 0;
    const uint64_t hz = tickHz();
    const uint64_t wait = (uint64_t)o.waitUs * hz / 1000000, win = (uint64_t)o.windowUs * hz / 1000000,
                   idle = (uint64_t)o.idleUs * hz / 1000000;
    std::thread th([&]() {
        // Pin the sampler to the last core and make it real-time for short windows.
        int ncpu = std::max(1, (int)std::thread::hardware_concurrency());
        cpu_set_t cs;
        CPU_ZERO(&cs);
        CPU_SET(ncpu - 1, &cs);
        pthread_setaffinity_np(pthread_self(), sizeof cs, &cs);
        if (o.windowUs + o.waitUs <= 900000) {
            sched_param sp{90};
            pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
        }
        auto trig = [&](uint32_t a, uint32_t b) {
            if (a == b) return false;
            if (o.trigCh < 0) return true;
            bool pa = (a >> o.trigCh) & 1, pb = (b >> o.trigCh) & 1;
            if (pa == pb) return false;
            return o.trigEdge == 0 || (o.trigEdge == 1 && pb) || (o.trigEdge == 2 && !pb);
        };
        if (raw) {
            // Hot loop on raw register words: no remapping, timer read only on edges
            // and every 64th idle loop for the window check.
            uint32_t a = *r0 & m0, b = r1 ? (*r1 & m1) : 0;
            uint64_t t0 = ticks();
            if (wait) {
                uint32_t chk = 0;
                while (true) {
                    uint32_t ca = *r0 & m0, cb = r1 ? (*r1 & m1) : 0;
                    if ((ca != a || cb != b) && trig(bulk.remap(a, b), bulk.remap(ca, cb))) {
                        t0 = ticks();
                        buf[n] = {a, 0}; if (r1) hiWord[n] = b; n++;
                        buf[n] = {ca, 1}; if (r1) hiWord[n] = cb; n++;
                        a = ca; b = cb;
                        break;
                    }
                    a = ca; b = cb;
                    if ((++chk & 0x3FFF) == 0 && ticks() - t0 > wait) { tStart = t0; tEnd = ticks(); return; }
                }
            } else { buf[n] = {a, 0}; if (r1) hiWord[n] = b; n++; }
            tStart = t0;
            uint64_t lastEdge = 0;
            while (true) {
                uint32_t ca = *r0 & m0, cb = r1 ? (*r1 & m1) : 0;
                loops++;
                if (ca != a || cb != b) {
                    uint64_t t = ticks() - t0;
                    buf[n] = {ca, t}; if (r1) hiWord[n] = cb; n++;
                    a = ca; b = cb;
                    lastEdge = t;
                    if (n >= o.maxEvents) { overflow = true; break; }
                } else if ((loops & 63) == 0) {
                    uint64_t t = ticks() - t0;
                    if (t > win) break;
                    if (idle && n > 1 && t - lastEdge > idle) break;
                }
            }
            tEnd = ticks();
            return;
        }
        uint32_t last = bulk.read();
        uint64_t t0 = ticks();
        if (wait) {
            uint32_t chk = 0;
            while (true) {
                uint32_t cur = bulk.read();
                if (trig(last, cur)) { t0 = ticks(); buf[n++] = {last, 0}; buf[n++] = {cur, 1}; last = cur; break; }
                last = cur;
                if ((++chk & 0x3FF) == 0 && ticks() - t0 > wait) { tStart = t0; tEnd = ticks(); return; }
            }
        } else buf[n++] = {last, 0};
        uint64_t lastEdge = 0;
        tStart = t0;
        while (true) {
            uint32_t cur = bulk.read();
            loops++;
            if (cur != last) {
                uint64_t t = ticks() - t0;
                buf[n++] = {cur, t};
                last = cur;
                lastEdge = t;
                if (n >= o.maxEvents) { overflow = true; break; }
            } else if ((loops & 15) == 0) {
                uint64_t t = ticks() - t0;
                if (t > win) break;
                if (idle && n > 1 && t - lastEdge > idle) break;
            }
        }
        tEnd = ticks();
    });
    th.join();
    munlock(buf.data(), o.maxEvents * sizeof(Ev));
    // convert ticks -> ns and raw words -> channel bits
    for (size_t i = 0; i < n; i++) {
        if (raw) buf[i].v = bulk.remap(buf[i].v, r1 ? hiWord[i] : 0);
        buf[i].t = hz == 1000000000ull ? buf[i].t : (buf[i].t / hz) * 1000000000ull + (buf[i].t % hz) * 1000000000ull / hz;
    }
    count = n;
    double dt = (double)(tEnd - tStart) / hz;
    sampleRate = dt > 0 ? loops / dt : 0;
    return n;
}
size_t capture(const std::vector<int> &pins, uint32_t windowUs, uint32_t idleUs, uint32_t waitUs) {
    Opts o;
    o.windowUs = windowUs;
    o.idleUs = idleUs;
    o.waitUs = waitUs;
    return capture(pins, o);
}

// ------------------------------------------------------------------ exports
static String stampName(const char *ext) {
    time_t t = time(nullptr);
    char b[64];
    strftime(b, sizeof b, "logs/capture-%Y%m%d-%H%M%S.", localtime(&t));
    return String(b) + ext;
}
String exportVCD(const std::vector<String> &names) {
    if (!count) return "";
    String rel = stampName("vcd");
    String p = hal::path(rel);
    hal::sdWrite(rel.c_str(), "");
    FILE *f = fopen(p.c_str(), "w");
    if (!f) return "";
    fprintf(f, "$comment BenchKit Lyra capture, %s $end\n$timescale 1ns $end\n$scope module benchkit $end\n", engineInfo().c_str());
    for (size_t i = 0; i < names.size(); i++) fprintf(f, "$var wire 1 %c %s $end\n", (char)('!' + i), names[i].c_str());
    fprintf(f, "$upscope $end\n$enddefinitions $end\n");
    uint32_t prev = ~buf[0].v;
    for (size_t k = 0; k < count; k++) {
        fprintf(f, "#%llu\n", (unsigned long long)buf[k].t);
        for (size_t i = 0; i < names.size(); i++) {
            bool a = (prev >> i) & 1, b = (buf[k].v >> i) & 1;
            if (k == 0 || a != b) fprintf(f, "%d%c\n", b, (char)('!' + i));
        }
        prev = buf[k].v;
    }
    fclose(f);
    return p;
}
String exportCSV(const std::vector<String> &names) {
    if (!count) return "";
    String rel = stampName("csv");
    String p = hal::path(rel);
    hal::sdWrite(rel.c_str(), "");
    FILE *f = fopen(p.c_str(), "w");
    if (!f) return "";
    fprintf(f, "t_ns");
    for (auto &n : names) fprintf(f, ",%s", n.c_str());
    fprintf(f, "\n");
    for (size_t k = 0; k < count; k++) {
        fprintf(f, "%llu", (unsigned long long)buf[k].t);
        for (size_t i = 0; i < names.size(); i++) fprintf(f, ",%d", (int)((buf[k].v >> i) & 1));
        fprintf(f, "\n");
    }
    fclose(f);
    return p;
}

// ------------------------------------------------------------------ I2C
void decodeI2C(int sda, int scl, std::vector<Line> &out) {
    String line;
    bool active = false, first = false;
    uint16_t v = 0;
    int bits = 0;
    for (size_t i = 1; i < count; i++) {
        const Ev &a = buf[i - 1], &b = buf[i];
        bool ad = lvl(a, sda), bd = lvl(b, sda), ac = lvl(a, scl), bc = lvl(b, scl);
        if (ac && bc && ad != bd) {
            if (!bd) {
                line += active ? " Sr" : "S";
                active = first = true;
                v = bits = 0;
            } else if (active) {
                line += " P";
                out.push_back({line, theme::A_SNIFF});
                line = "";
                active = false;
            }
        } else if (active && !ac && bc) {
            if (bits < 8) { v = (v << 1) | bd; bits++; }
            else {
                String s = " ";
                if (first) s += ui::hex2(v >> 1) + ((v & 1) ? "R" : "W");
                else s += ui::hex2(v);
                s += bd ? "-" : "+";
                line += s;
                first = false;
                v = bits = 0;
            }
        }
    }
    if (line.length()) out.push_back({line + " ...", theme::WARN});
}

// ------------------------------------------------------------------ SPI
void decodeSPI(int sck, int mosi, int miso, int cs, int mode, bool lsb, std::vector<Line> &out) {
    bool cpol = mode & 2, cpha = mode & 1;
    bool sampleRising = (cpol == cpha);
    std::vector<uint8_t> mo, mi;
    uint8_t x = 0, y = 0;
    int n = 0;
    const uint64_t gap = 50000; // 50 us frame gap without CS
    auto endFrame = [&]() {
        if (mo.size()) {
            out.push_back({"MOSI " + ui::hexList(mo.data(), std::min<size_t>(mo.size(), 48)), theme::A_SNIFF});
            if (miso >= 0) out.push_back({"MISO " + ui::hexList(mi.data(), std::min<size_t>(mi.size(), 48)), theme::INFO});
        }
        mo.clear(); mi.clear();
        x = y = n = 0;
    };
    for (size_t i = 1; i < count; i++) {
        const Ev &a = buf[i - 1], &b = buf[i];
        if (cs >= 0) {
            if (lvl(b, cs)) { if (!lvl(a, cs)) endFrame(); continue; }
        } else if (b.t - a.t > gap) endFrame();
        bool ac = lvl(a, sck), bc = lvl(b, sck);
        if (ac == bc || bc != sampleRising) continue;
        bool bo = lvl(b, mosi), bi = lvl(b, miso);
        if (lsb) { x |= bo << n; y |= bi << n; }
        else { x = (x << 1) | bo; y = (y << 1) | bi; }
        if (++n == 8) { mo.push_back(x); mi.push_back(y); x = y = n = 0; }
    }
    endFrame();
}

// ------------------------------------------------------------------ 1-Wire
static const char *owCmd(uint8_t c) {
    switch (c) {
        case 0x33: return "READ ROM";
        case 0x55: return "MATCH ROM";
        case 0xCC: return "SKIP ROM";
        case 0xF0: return "SEARCH ROM";
        case 0xEC: return "ALARM SEARCH";
        case 0x44: return "CONVERT T";
        case 0xBE: return "READ SCRATCH";
        case 0x4E: return "WRITE SCRATCH";
        case 0x48: return "COPY SCRATCH";
        case 0xB8: return "RECALL E2";
        case 0xB4: return "READ POWER";
    }
    return nullptr;
}
void decodeOneWire(int pin, std::vector<Line> &out) {
    String line;
    uint8_t v = 0;
    int bits = 0, byteNo = 0;
    uint64_t fall = 0, lastRise = 0;
    bool low = false, haveReset = false;
    auto pushByte = [&]() {
        line += " " + ui::hex2(v);
        if (byteNo == 0 || byteNo == 1 || byteNo == 9) {
            const char *n = owCmd(v);
            if (n) line += String("(") + n + ")";
        }
        byteNo++;
        v = bits = 0;
    };
    for (size_t i = 1; i < count; i++) {
        bool a = lvl(buf[i - 1], pin), b = lvl(buf[i], pin);
        if (a && !b) { fall = buf[i].t; low = true; }
        else if (!a && b && low) {
            low = false;
            float d = us(buf[i].t - fall);
            float sinceRise = us(fall - lastRise);
            lastRise = buf[i].t;
            if (d >= 400) {
                if (line.length()) out.push_back({line, theme::A_SNIFF});
                line = "RST";
                haveReset = true;
                v = bits = byteNo = 0;
            } else if (haveReset && byteNo == 0 && bits == 0 && d >= 50 && sinceRise < 90) {
                line += " PRES";
            } else if (d < 120) {
                v |= (d < 20 ? 1 : 0) << bits;
                if (++bits == 8) pushByte();
            }
        }
    }
    if (line.length()) out.push_back({line, theme::A_SNIFF});
}

// ------------------------------------------------------------------ WS2812
void decodeWS2812(int pin, std::vector<Line> &out) {
    std::vector<uint8_t> bytes;
    uint8_t v = 0;
    int bits = 0, frame = 0;
    uint64_t rise = 0;
    auto flushFrame = [&]() {
        if (bytes.size() >= 3) {
            out.push_back({"frame " + String(frame++) + ": " + String((int)(bytes.size() / 3)) + " LEDs", theme::A_SNIFF});
            for (size_t k = 0; k + 2 < bytes.size() && k / 3 < 64; k += 3)
                out.push_back({strf(" #%-3u R%3u G%3u B%3u", (unsigned)(k / 3), bytes[k + 1], bytes[k], bytes[k + 2]), theme::TEXT});
        }
        bytes.clear();
        v = bits = 0;
    };
    for (size_t i = 1; i < count; i++) {
        bool a = lvl(buf[i - 1], pin), b = lvl(buf[i], pin);
        if (!a && b) {
            if (us(buf[i].t - buf[i - 1].t) > 50) flushFrame();
            rise = buf[i].t;
        } else if (a && !b) {
            float h = us(buf[i].t - rise);
            v = (v << 1) | (h > 0.55f ? 1 : 0);
            if (++bits == 8) { bytes.push_back(v); v = bits = 0; }
        }
    }
    flushFrame();
}

// ------------------------------------------------------------------ UART (software)
void decodeUARTsw(int pin, uint32_t baud, bool inv, std::vector<Line> &out) {
    if (count < 2 || !baud) return;
    double bitNs = 1e9 / baud;
    size_t idx = 0;
    auto levelAt = [&](uint64_t t) {
        while (idx + 1 < count && buf[idx + 1].t <= t) idx++;
        return lvl(buf[idx], pin) ^ inv;
    };
    String txt, hex;
    for (size_t i = 1; i < count; i++) {
        bool a = lvl(buf[i - 1], pin) ^ inv, b = lvl(buf[i], pin) ^ inv;
        if (!(a && !b)) continue;
        uint64_t ts = buf[i].t;
        idx = i;
        uint8_t v = 0;
        for (int k = 0; k < 8; k++) v |= levelAt(ts + (uint64_t)((1.5 + k) * bitNs)) << k;
        bool stop = levelAt(ts + (uint64_t)(9.5 * bitNs));
        hex += ui::hex2(v) + (stop ? " " : "! ");
        txt += (v >= 32 && v < 127) ? (char)v : '.';
        uint64_t next = ts + (uint64_t)(9.6 * bitNs);
        while (i + 1 < count && buf[i + 1].t < next) i++;
    }
    if (txt.length()) {
        out.push_back({"ASCII " + txt, theme::A_SNIFF});
        out.push_back({"HEX " + hex, theme::MUTED});
    }
}

// ------------------------------------------------------------------ IR (demodulated receiver output, active low)
void decodeIR(int ch, std::vector<Line> &out) {
    std::vector<std::pair<bool, float>> d; // level(active), duration us
    for (size_t i = 1; i < count; i++)
        d.push_back({!lvl(buf[i - 1], ch), us(buf[i].t - buf[i - 1].t)});
    auto near = [](float v, float t) { return fabsf(v - t) < t * 0.3f; };
    size_t i = 0;
    while (i < d.size()) {
        if (!d[i].first) { i++; continue; }
        // NEC: 9 ms mark, 4.5 ms space, 32 bits
        if (near(d[i].second, 9000) && i + 1 < d.size()) {
            if (near(d[i + 1].second, 2250)) { out.push_back({"NEC repeat", theme::MUTED}); i += 2; continue; }
            if (near(d[i + 1].second, 4500)) {
                uint32_t v = 0;
                int b = 0;
                size_t k = i + 2;
                for (; b < 32 && k + 1 < d.size(); b++, k += 2) if (d[k + 1].second > 1000) v |= 1u << b;
                if (b == 32) {
                    uint8_t a = v, na = v >> 8, c = v >> 16, nc = v >> 24;
                    bool ok = (uint8_t)~c == nc;
                    out.push_back({strf("NEC addr %02X%s cmd %02X %s", a, (uint8_t)~a == na ? "" : strf("/%02X", na).c_str(), c, ok ? "" : "(bad chk)"), ok ? theme::A_SNIFF : theme::WARN});
                    i = k;
                    continue;
                }
            }
        }
        // Sony SIRC: 2.4 ms start, 12/15/20 bits of 600 us space + 600/1200 mark
        if (near(d[i].second, 2400)) {
            uint32_t v = 0;
            int b = 0;
            size_t k = i + 2;
            for (; k < d.size() && d[k].first && b < 20; k += 2, b++) if (d[k].second > 900) v |= 1u << b;
            if (b >= 12) {
                out.push_back({strf("Sony%d cmd %02X addr %02X", b, v & 0x7F, v >> 7), theme::A_SNIFF});
                i = k;
                continue;
            }
        }
        // RC5: manchester 889 us half bits
        if (near(d[i].second, 889) || near(d[i].second, 1778)) {
            std::vector<int> half;
            size_t k = i;
            half.push_back(0); // first half of start bit is space
            for (; k < d.size() && d[k].second < 2500; k++) {
                int n = d[k].second > 1300 ? 2 : 1;
                for (int z = 0; z < n; z++) half.push_back(d[k].first);
            }
            if (half.size() >= 26) {
                uint32_t v = 0;
                for (size_t h = 0; h + 1 < half.size() && h / 2 < 14; h += 2) v = (v << 1) | (half[h + 1] ? 1 : 0);
                out.push_back({strf("RC5 addr %02X cmd %02X tog %d", (v >> 6) & 0x1F, (v & 0x3F) | (((~v >> 12) & 1) << 6), (v >> 11) & 1), theme::A_SNIFF});
                i = k;
                continue;
            }
        }
        // raw fallback
        String raw = "raw";
        size_t k = i;
        for (; k < d.size() && k < i + 24 && d[k].second < 20000; k++) raw += " " + String((int)d[k].second);
        out.push_back({raw, theme::MUTED});
        i = std::max(k, i + 1);
        while (i < d.size() && d[i].second < 20000) i++;
    }
}

// ------------------------------------------------------------------ pulses
PulseStats pulseStats(int pin) {
    PulseStats s;
    uint64_t firstRise = 0, lastRise = 0, rise = 0;
    bool haveRise = false;
    double hiSum = 0;
    int hiN = 0;
    float minP = 1e9;
    for (size_t i = 1; i < count; i++) {
        bool a = lvl(buf[i - 1], pin), b = lvl(buf[i], pin);
        if (a == b) continue;
        s.edges++;
        if (i > 1) minP = std::min(minP, us(buf[i].t - buf[i - 1].t));
        if (b) {
            if (!haveRise) firstRise = buf[i].t;
            else s.periods++;
            lastRise = rise = buf[i].t;
            haveRise = true;
        } else if (haveRise) {
            float h = us(buf[i].t - rise);
            hiSum += h;
            hiN++;
            if (hiN == 1 || h < s.minHighUs) s.minHighUs = h;
            if (h > s.maxHighUs) s.maxHighUs = h;
        }
    }
    if (s.periods) {
        float per = us(lastRise - firstRise) / s.periods;
        s.freqHz = 1e6f / per;
        s.highUs = hiN ? hiSum / hiN : 0;
        s.lowUs = per - s.highUs;
        s.duty = s.highUs / per * 100;
    }
    s.minPulseUs = minP < 1e9 ? minP : 0;
    return s;
}

uint32_t guessBaud(int pin) {
    float minP = 1e9;
    for (size_t i = 2; i < count; i++)
        if (lvl(buf[i - 1], pin) != lvl(buf[i], pin)) minP = std::min(minP, us(buf[i].t - buf[i - 1].t));
    if (minP >= 1e9 || minP <= 0) return 0;
    static const uint32_t STD[] = {300, 1200, 2400, 4800, 9600, 14400, 19200, 28800, 38400, 57600,
                                   74880, 115200, 230400, 250000, 460800, 500000, 921600, 1000000};
    float raw = 1e6f / minP;
    uint32_t best = 0;
    float bestErr = 1;
    for (uint32_t b : STD) {
        float e = fabsf(raw - b) / b;
        if (e < bestErr) { bestErr = e; best = b; }
    }
    return bestErr < 0.12f ? best : (uint32_t)raw;
}

} // namespace cap

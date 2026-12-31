#include "apps.h"
#include <fcntl.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <functional>

using namespace theme;

// =====================================================================
// Shared loop for capture-based sniffers: wait for bursts, decode, show, log.
struct SniffCfg {
    const char *title;
    uint16_t accent;
    std::vector<int> pins;
    uint32_t windowUs = 500000, idleUs = 3000;
    const char *logName;
    std::vector<const char *> help;
    std::function<void(std::vector<cap::Line> &)> decode;
    std::function<void()> extraKeysHint;
};

static void sniffLoop(SniffCfg &c) {
    ui::LogView log;
    bool paused = false, logging = false;
    uint32_t bursts = 0;
    String status = "waiting for activity";
    while (true) {
        ui::frame(c.title, c.accent, "spc:pause  l:log  c:clear  v:vcd  F1:help  esc:back");
        ui::textAt(6, ui::BODY_Y, status.substring(0, 40), paused ? WARN : MUTED, 1);
        if (logging) ui::pill(ui::W - 44, ui::BODY_Y - 2, "LOG", ERR, TEXT);
        log.draw(6, ui::BODY_Y + 13, ui::W - 12, ui::BODY_H - 14);
        hal::flush();
        Key k = hal::poll();
        if (k) {
            if (ui::isBack(k)) break;
            if (log.handleScroll(k)) continue;
            if (k.is(' ')) paused = !paused;
            if (k.is('c')) { log.clear(); bursts = 0; }
            if (k.is('l')) logging = !logging;
            if (k.is('v') && cap::count) {
                std::vector<String> n;
                for (int p : c.pins) n.push_back(pinName(p));
                String p = cap::exportVCD(n);
                ui::toast(p.isEmpty() ? String("export failed") : "saved " + p.substring(p.lastIndexOf('/') + 1), p.isEmpty() ? ERR : GOOD, 1200);
            }
            if (ui::isHelp(k)) ui::help(c.title, c.accent, c.help);
        }
        if (paused) { delay(30); continue; }
        cap::Opts o;
        o.windowUs = c.windowUs;
        o.idleUs = c.idleUs;
        o.waitUs = 150000; // short waits keep the keyboard responsive
        size_t n = cap::capture(c.pins, o);
        if (n < 3) continue;
        bursts++;
        std::vector<cap::Line> out;
        c.decode(out);
        status = strf("burst %u  %s%s", bursts, cap::engineInfo().c_str(), cap::overflow ? " FULL" : "");
        for (auto &l : out) {
            log.add(l.text, l.color);
            if (logging) hal::sdAppend(c.logName, timestamp() + " " + l.text + "\n");
        }
        if (out.empty()) log.add(strf("(%u edges, nothing decoded)", (unsigned)n), DIM);
    }
}

// =====================================================================
// Logic analyzer
void appLogic() {
    static int p[8] = {0, 1, 2, 3, 4, 5, -1, -1};
    const char *names[] = {"CH0", "CH1", "CH2", "CH3", "CH4", "CH5", "CH6", "CH7"};
    int nch = std::min(8, std::max(1, pins::count()));
    for (int i = 0; i < nch; i++) if (p[i] >= pins::count()) p[i] = -1;
    if (!assignPins("Logic analyzer", A_SNIFF, names, p, nch, true)) return;
    std::vector<int> used;
    std::vector<String> chName;
    for (int i = 0; i < nch; i++) if (p[i] >= 0) { used.push_back(p[i]); chName.push_back(pinName(p[i])); }
    if (used.empty()) return;
    static const uint32_t WINS[] = {1000, 10000, 100000, 500000, 2000000, 10000000};
    static int win = 2, trigCh = -1, trigEdge = 0;
    double viewT0 = 0, span = 0; // ns
    double curA = -1, curB = -1;
    bool have = false;
    String info;
    auto doCapture = [&]() {
        ui::frame("Logic analyzer", A_SNIFF, "esc:abort wait");
        ui::centered(140, trigCh < 0 ? "Waiting for any edge..." : "Waiting for trigger on " + chName[trigCh], WARN, 1);
        ui::centered(156, "window " + ui::fmtSI(WINS[win] / 1e6f, "s", 0), MUTED, 1);
        hal::flush();
        cap::Opts o;
        o.windowUs = WINS[win];
        o.trigCh = trigCh;
        o.trigEdge = trigEdge;
        o.maxEvents = 4000000;
        // wait in slices so esc works
        for (int tries = 0; tries < 200; tries++) {
            o.waitUs = 200000;
            if (cap::capture(used, o) > 1) break;
            Key k = hal::poll();
            if (ui::isBack(k)) break;
        }
        have = cap::count > 1;
        viewT0 = 0;
        span = have ? std::max<double>(1000, (double)cap::buf[cap::count - 1].t) : WINS[win] * 1000.0;
        if (have && span < WINS[win] * 1000.0 * 0.1) span = std::max(span, 2000.0);
        curA = curB = -1;
        info = cap::engineInfo() + (cap::overflow ? " FULL" : "");
    };
    doCapture();
    const int gx = 40, gw = ui::W - gx - 4;
    while (true) {
        ui::frame("Logic analyzer", A_SNIFF, "enter:run  +/-:zoom  l/r:pan  a/b:cursor  F1:help");
        ui::textAt(4, ui::BODY_Y, info.substring(0, 52), MUTED, 1);
        int rowH = std::min(34, (ui::BODY_H - 56) / (int)used.size());
        int y0 = ui::BODY_Y + 14;
        double nsPerPx = span / gw;
        for (size_t ch = 0; ch < used.size(); ch++) {
            int y = y0 + ch * rowH, hi = y + 4, lo = y + rowH - 8;
            ui::textAt(2, y + rowH / 2 - 6, chName[ch], (int)ch == trigCh ? WARN : A_SNIFF, 1);
            canvas.drawFastHLine(gx, y + rowH - 3, gw, rgb(24, 30, 38));
            if (!have) continue;
            // walk events in view
            auto first = std::upper_bound(cap::buf.begin(), cap::buf.begin() + cap::count, (uint64_t)std::max(0.0, viewT0),
                                          [](uint64_t t, const cap::Ev &e) { return t < e.t; });
            size_t idx = first == cap::buf.begin() ? 0 : (first - cap::buf.begin()) - 1;
            bool level = cap::lvl(cap::buf[idx], ch);
            int px = gx;
            for (size_t k = idx + 1; k < cap::count; k++) {
                if (cap::lvl(cap::buf[k], ch) == level) continue;
                double x = gx + (cap::buf[k].t - viewT0) / nsPerPx;
                if (x >= gx + gw) break;
                int xi = (int)x;
                canvas.drawFastHLine(px, level ? hi : lo, std::max(1, xi - px), GOOD);
                canvas.drawFastVLine(xi, hi, lo - hi + 1, GOOD);
                level = !level;
                px = xi;
            }
            canvas.drawFastHLine(px, level ? hi : lo, gx + gw - px, GOOD);
        }
        // time axis
        int ay = y0 + used.size() * rowH + 2;
        canvas.drawFastHLine(gx, ay, gw, BORDER);
        for (int i = 0; i <= 4; i++) {
            int x = gx + gw * i / 4;
            canvas.drawFastVLine(x, ay, 4, BORDER);
            String t = ui::fmtSI((viewT0 + span * i / 4) / 1e9, "s", 1);
            ui::textAt(std::min(x, ui::W - (int)t.length() * 6 - 2), ay + 6, t, DIM, 1);
        }
        auto drawCur = [&](double t, uint16_t col, const char *lab) {
            if (t < 0) return;
            int x = gx + (int)((t - viewT0) / nsPerPx);
            if (x < gx || x >= gx + gw) return;
            for (int y = y0; y < ay; y += 3) canvas.drawPixel(x, y, col);
            ui::textAt(x + 2, y0 - 10, lab, col, 1);
        };
        drawCur(curA, WARN, "A");
        drawCur(curB, INFO, "B");
        int by = ay + 18;
        ui::kv(4, by, 150, "span", ui::fmtSI(span / 1e9, "s"));
        ui::kv(166, by, 150, "trig", trigCh < 0 ? String("any") : chName[trigCh] + (trigEdge == 1 ? " rise" : trigEdge == 2 ? " fall" : " any"));
        if (curA >= 0 && curB >= 0) {
            double d = fabs(curB - curA) / 1e9;
            ui::kv(4, by + 11, 150, "B-A", ui::fmtSI(d, "s"), WARN);
            ui::kv(166, by + 11, 150, "1/dt", d > 0 ? ui::fmtSI(1 / d, "Hz") : String("-"), WARN);
        }
        ui::kv(4, by + 22, 150, "window", ui::fmtSI(WINS[win] / 1e6f, "s", 0));
        hal::flush();
        Key k = hal::waitKey();
        double step = span / 8;
        if (ui::isBack(k)) break;
        else if (k.code == K_ENTER || k.is('r')) doCapture();
        else if (k.is('+') || k.is('=')) { double c = viewT0 + span / 2; span = std::max(200.0, span / 2); viewT0 = c - span / 2; }
        else if (k.is('-')) { double c = viewT0 + span / 2; span *= 2; viewT0 = c - span / 2; }
        else if (k.code == K_RIGHT) viewT0 += k.fn ? span : step;
        else if (k.code == K_LEFT) viewT0 -= k.fn ? span : step;
        else if (k.code == K_HOME) viewT0 = 0;
        else if (k.is('0') && have) { viewT0 = 0; span = std::max<double>(1000, cap::buf[cap::count - 1].t); }
        else if (k.is('a')) curA = viewT0 + span / 2;
        else if (k.is('b')) curB = viewT0 + span / 2;
        else if (k.is('n') && have) { // jump to next edge after view center
            double c = viewT0 + span / 2;
            for (size_t i = 1; i < cap::count; i++) if (cap::buf[i].t > c + 1) { viewT0 = cap::buf[i].t - span / 2; break; }
        }
        else if (k.is('w')) win = (win + 1) % 6;
        else if (k.is('t')) { trigCh++; if (trigCh >= (int)used.size()) trigCh = -1; }
        else if (k.is('e')) trigEdge = (trigEdge + 1) % 3;
        else if (k.is('v') || k.is('x')) {
            String p = k.is('v') ? cap::exportVCD(chName) : cap::exportCSV(chName);
            ui::toast(p.isEmpty() ? String("nothing to export") : "saved " + p.substring(p.lastIndexOf('/') + 1), p.isEmpty() ? ERR : GOOD, 1500);
        }
        else if (k.is('d') && have) {
            int s = ui::listSelect("Decode as", A_SNIFF, {"I2C (CH0=SDA CH1=SCL)", "SPI mode 0 (SCK MOSI MISO CS)", "UART auto-baud on CH0", "1-Wire on CH0", "IR on CH0", "WS2812 on CH0"});
            std::vector<cap::Line> out;
            int c = (int)used.size();
            if (s == 0 && c >= 2) cap::decodeI2C(0, 1, out);
            if (s == 1 && c >= 2) cap::decodeSPI(0, 1, c > 2 ? 2 : -1, c > 3 ? 3 : -1, 0, false, out);
            if (s == 2) { uint32_t b = cap::guessBaud(0); out.push_back({"baud ~" + String((unsigned)b), MUTED}); cap::decodeUARTsw(0, b, false, out); }
            if (s == 3) cap::decodeOneWire(0, out);
            if (s == 4) cap::decodeIR(0, out);
            if (s == 5) cap::decodeWS2812(0, out);
            if (s >= 0) {
                std::vector<String> lines;
                for (auto &l : out) for (int i = 0; i < l.text.length(); i += 52) lines.push_back(l.text.substring(i, i + 52));
                if (lines.empty()) lines.push_back("nothing decoded");
                ui::message("Decoded", A_SNIFF, lines);
            }
        }
        else if (ui::isHelp(k))
            ui::help("Logic analyzer", A_SNIFF,
                     {"#Captures up to 8 header pins.", "Enter/r  capture again", "+ / -    zoom in / out, 0 = fit all", "l / r    pan (shift = page)",
                      "n        jump to next edge", "a / b    place cursor at centre", "w        window length", "t / e    trigger channel / edge",
                      "d        decode capture", "v / x    export VCD (PulseView) / CSV", "!Running as root enables the mmap sampler", "!(several MS/s instead of ~0.3 MS/s)."});
    }
}

// =====================================================================
void appI2cSniff() {
    static int p[2] = {0, 1};
    const char *n[] = {"SDA", "SCL"};
    if (!assignPins("I2C sniffer", A_SNIFF, n, p, 2)) return;
    SniffCfg c{"I2C sniffer", A_SNIFF, {p[0], p[1]}};
    c.windowUs = 1000000; c.idleUs = 2000; c.logName = "logs/i2c_sniff.txt";
    c.help = {"#Passive I2C decode", "S = start, Sr = repeated start, P = stop", "addr R/W, + = ACK, - = NACK",
              "!Up to ~400 kHz with the mmap sampler", "!(~50 kHz with the chardev fallback)."};
    c.decode = [](std::vector<cap::Line> &o) { cap::decodeI2C(0, 1, o); };
    sniffLoop(c);
}

void appSpiSniff() {
    static int p[4] = {0, 1, 2, 3};
    const char *n[] = {"SCK", "MOSI", "MISO", "CS"};
    if (!assignPins("SPI sniffer", A_SNIFF, n, p, 4, true)) return;
    if (p[0] < 0 || p[1] < 0) { ui::toast("SCK and MOSI are required", ERR); return; }
    int mode = ui::listSelect("SPI mode", A_SNIFF, {"Mode 0 (CPOL0 CPHA0)", "Mode 1 (CPOL0 CPHA1)", "Mode 2 (CPOL1 CPHA0)", "Mode 3 (CPOL1 CPHA1)"});
    if (mode < 0) return;
    std::vector<int> pp = {p[0], p[1]};
    int mi = -1, cs = -1;
    if (p[2] >= 0) { mi = pp.size(); pp.push_back(p[2]); }
    if (p[3] >= 0) { cs = pp.size(); pp.push_back(p[3]); }
    SniffCfg c{"SPI sniffer", A_SNIFF, pp};
    c.windowUs = 1000000; c.idleUs = 1000; c.logName = "logs/spi_sniff.txt";
    c.help = {"#Passive SPI decode", "Frames split on CS high, or on 50 us gaps", "without CS.", "!SCK up to ~1 MHz with the mmap sampler."};
    c.decode = [=](std::vector<cap::Line> &o) { cap::decodeSPI(0, 1, mi, cs, mode, false, o); };
    sniffLoop(c);
}

void appOneWireSniff() {
    static int p[1] = {0};
    const char *n[] = {"DQ"};
    if (!assignPins("1-Wire sniffer", A_SNIFF, n, p, 1)) return;
    SniffCfg c{"1-Wire sniffer", A_SNIFF, {p[0]}};
    c.windowUs = 1000000; c.idleUs = 5000; c.logName = "logs/onewire_sniff.txt";
    c.help = {"#Passive 1-Wire decode", "RST, PRES, bytes and ROM/function names"};
    c.decode = [](std::vector<cap::Line> &o) { cap::decodeOneWire(0, o); };
    sniffLoop(c);
}

void appWs2812Sniff() {
    static int p[1] = {0};
    const char *n[] = {"DIN"};
    if (!assignPins("WS2812 decoder", A_SNIFF, n, p, 1)) return;
    SniffCfg c{"WS2812 decoder", A_SNIFF, {p[0]}};
    c.windowUs = 100000; c.idleUs = 300; c.logName = "logs/ws2812.txt";
    c.help = {"#Decodes GRB pixel data", "!Needs the mmap sampler (root):", "!bits are 0.4 / 0.8 us wide."};
    c.decode = [](std::vector<cap::Line> &o) { cap::decodeWS2812(0, o); };
    sniffLoop(c);
}

// =====================================================================
static void irFromLirc(ui::LogView &log, int fd) {
    // LIRC mode2: 24-bit duration in us, top byte = type (0 space, 1 pulse, 3 timeout)
    uint32_t v[512];
    ssize_t r = read(fd, v, sizeof v);
    if (r <= 0) return;
    cap::count = 0;
    if (cap::buf.size() < 1024) cap::buf.resize(1024);
    uint64_t t = 0;
    cap::buf[cap::count++] = {1, 0};
    for (int i = 0; i < r / 4 && cap::count + 1 < cap::buf.size(); i++) {
        uint32_t type = v[i] >> 24, d = v[i] & 0xFFFFFF;
        if (type == 1) { cap::buf[cap::count++] = {0, t}; t += d * 1000ull; cap::buf[cap::count++] = {1, t}; }
        else t += d * 1000ull;
    }
    std::vector<cap::Line> out;
    cap::decodeIR(0, out);
    for (auto &l : out) log.add(l.text, l.color);
}
void appIrSniff() {
    int src = 0;
    bool lirc = hal::exists("/dev/lirc0");
    if (lirc) src = ui::listSelect("IR source", A_SNIFF, {"Kernel IR receiver /dev/lirc0", "TSOP receiver on a probe pin"});
    if (src < 0) return;
    if (src == 0 && lirc) {
        int fd = open("/dev/lirc0", O_RDONLY | O_NONBLOCK);
        if (fd < 0) { ui::toast("cannot open /dev/lirc0", ERR); return; }
        uint32_t mode = 2; // LIRC_MODE_MODE2
        ioctl(fd, _IOW('i', 0x00000012, uint32_t), &mode); // LIRC_SET_REC_MODE
        ui::LogView log;
        while (true) {
            ui::frame("IR sniffer", A_SNIFF, "c:clear  esc:back");
            ui::textAt(6, ui::BODY_Y, "Source /dev/lirc0. Point a remote at it.", MUTED, 1);
            log.draw(6, ui::BODY_Y + 13, ui::W - 12, ui::BODY_H - 14);
            hal::flush();
            Key k = hal::waitKey(60);
            if (ui::isBack(k)) break;
            if (k.is('c')) log.clear();
            log.handleScroll(k);
            irFromLirc(log, fd);
        }
        close(fd);
        return;
    }
    static int p[1] = {0};
    const char *n[] = {"OUT"};
    if (!assignPins("IR sniffer", A_SNIFF, n, p, 1)) return;
    SniffCfg c{"IR sniffer", A_SNIFF, {p[0]}};
    c.windowUs = 200000; c.idleUs = 30000; c.logName = "logs/ir.txt";
    c.help = {"#Connect a 38 kHz receiver (TSOP38238)", "VS to 3V3, GND, OUT to the probe pin.", "Decodes NEC, RC5, Sony SIRC, else raw us."};
    c.decode = [](std::vector<cap::Line> &o) { cap::decodeIR(0, o); };
    sniffLoop(c);
}

// =====================================================================
void appPulse() {
    static int p[1] = {0};
    const char *n[] = {"IN"};
    if (!assignPins("Pulse / PWM", A_SNIFF, n, p, 1)) return;
    std::vector<float> hist;
    while (true) {
        cap::capture({p[0]}, 200000, 0, 0);
        auto s = cap::pulseStats(0);
        hist.push_back(s.freqHz);
        if (hist.size() > 120) hist.erase(hist.begin());
        ui::frame("Pulse / PWM", A_SNIFF, "esc:back");
        ui::bigValue(6, ui::BODY_Y + 2, 150, "Frequency", s.periods ? ui::fmtSI(s.freqHz, "Hz") : String("--"), A_SNIFF);
        ui::bigValue(164, ui::BODY_Y + 2, 150, "Duty", s.periods ? String(s.duty, 1) + "%" : String("--"), A_SNIFF);
        int y = ui::BODY_Y + 62;
        ui::card(6, y, ui::W - 12, 82);
        ui::kv(14, y + 8, ui::W - 28, "High (avg)", ui::fmtSI(s.highUs / 1e6f, "s"));
        ui::kv(14, y + 20, ui::W - 28, "Low (avg)", ui::fmtSI(s.lowUs / 1e6f, "s"));
        ui::kv(14, y + 32, ui::W - 28, "High min / max", ui::fmtSI(s.minHighUs / 1e6f, "s") + " / " + ui::fmtSI(s.maxHighUs / 1e6f, "s"));
        ui::kv(14, y + 44, ui::W - 28, "Edges in 200 ms", String((unsigned)s.edges));
        bool servo = s.freqHz > 40 && s.freqHz < 400 && s.highUs > 400 && s.highUs < 2600;
        ui::kv(14, y + 56, ui::W - 28, "Servo pulse", servo ? String(s.highUs, 0) + " us (" + String((s.highUs - 1000) / 10, 0) + "%)" : String("-"), servo ? GOOD : DIM);
        ui::kv(14, y + 68, ui::W - 28, "Sampler", cap::engineInfo().substring(0, 30), DIM);
        ui::graph(6, y + 90, ui::W - 12, 92, hist, 0, 0, A_SNIFF);
        hal::flush();
        Key k = hal::poll();
        if (ui::isBack(k)) break;
    }
}

// =====================================================================
// UART sniffer: two hardware/USB ports, or software decode on probe pins.
void appUartSniff() {
    int mode = ui::listSelect("UART sniffer", A_SNIFF, {"Serial ports (ttyS / USB adapters)", "Probe pins (software decode)"});
    if (mode < 0) return;
    if (mode == 1) {
        static int p[2] = {0, 1};
        const char *n[] = {"RX line A", "RX line B"};
        if (!assignPins("UART sniffer", A_SNIFF, n, p, 2, true)) return;
        static uint32_t baud = 115200;
        String dev;
        std::vector<String> b;
        b.push_back("auto");
        for (int i = 0; i < NUM_BAUDS; i++) b.push_back(String((unsigned)BAUDS[i]));
        int s = ui::listSelect("Baud", A_SNIFF, b);
        if (s < 0) return;
        bool autoB = s == 0;
        if (!autoB) baud = BAUDS[s - 1];
        std::vector<int> pp;
        for (int x : p) if (x >= 0) pp.push_back(x);
        SniffCfg c{"UART sniffer", A_SNIFF, pp};
        c.windowUs = 1000000; c.idleUs = 20000; c.logName = "logs/uart_sniff.txt";
        c.help = {"#Software UART decode on probe pins", "8N1, LSB first. ! after a byte = framing error."};
        c.decode = [=](std::vector<cap::Line> &o) {
            for (size_t ch = 0; ch < pp.size(); ch++) {
                uint32_t bb = autoB ? cap::guessBaud(ch) : baud;
                std::vector<cap::Line> t;
                cap::decodeUARTsw(ch, bb, false, t);
                for (auto &l : t) o.push_back({String(ch ? "B " : "A ") + l.text + (autoB ? " @" + String((unsigned)bb) : String("")), ch ? INFO : A_SNIFF});
            }
        };
        sniffLoop(c);
        return;
    }
    String a, b;
    uint32_t baud = 115200;
    if (!pickUart("Port A (RX tap)", A_SNIFF, a, baud)) return;
    auto ports = uart::ports();
    std::vector<String> opts = {"(none)"};
    for (auto &x : ports) if (x != a) opts.push_back(x);
    int sb = opts.size() > 1 ? ui::listSelect("Port B (other direction)", A_SNIFF, opts) : 0;
    if (sb < 0) return;
    if (sb > 0) b = opts[sb];
    uart::Port pa, pb;
    if (!pa.open(a, baud)) { ui::toast("cannot open " + a, ERR, 1500); return; }
    if (!b.isEmpty() && !pb.open(b, baud)) { ui::toast("cannot open " + b, ERR, 1500); return; }
    ui::LogView log;
    bool hex = false, logging = false;
    String la, lb;
    uint32_t na = 0, nb = 0;
    auto feed = [&](uart::Port &p, String &line, uint32_t &cnt, const char *tag, uint16_t col) {
        uint8_t buf[512];
        int n = p.read(buf, sizeof buf);
        for (int i = 0; i < n; i++) {
            cnt++;
            uint8_t c = buf[i];
            if (hex) { line += ui::hex2(c) + " "; if (line.length() >= 48) { log.add(String(tag) + line, col); line = ""; } continue; }
            if (c == '\n') { log.add(String(tag) + line, col); if (logging) hal::sdAppend("logs/uart_sniff.txt", timestamp() + " " + tag + line + "\n"); line = ""; }
            else if (c != '\r') line += (c >= 32 && c < 127) ? (char)c : '.';
            if (line.length() >= 50) { log.add(String(tag) + line, col); line = ""; }
        }
    };
    while (true) {
        feed(pa, la, na, "A ", A_SNIFF);
        if (pb.isOpen()) feed(pb, lb, nb, "B ", INFO);
        ui::frame("UART sniffer", A_SNIFF, "x:hex  l:log  c:clear  esc:back");
        ui::textAt(6, ui::BODY_Y, strf("A %s %u B", a.c_str(), na) + (b.isEmpty() ? String("") : strf("  B %s %u B", b.c_str(), nb)), MUTED, 1);
        ui::textAt(6, ui::BODY_Y + 10, strf("%u baud  %s", baud, hex ? "HEX" : "text"), DIM, 1);
        if (logging) ui::pill(ui::W - 44, ui::BODY_Y - 2, "LOG", ERR, TEXT);
        log.draw(6, ui::BODY_Y + 24, ui::W - 12, ui::BODY_H - 26);
        hal::flush();
        Key k = hal::waitKey(30);
        if (ui::isBack(k)) break;
        if (log.handleScroll(k)) continue;
        if (k.is('x')) hex = !hex;
        if (k.is('l')) logging = !logging;
        if (k.is('c')) log.clear();
    }
}

// =====================================================================
// CAN sniffer via SocketCAN (USB candleLight/gs_usb, MCP2515 on SPI, or RK3506 CAN on RM_IO).
void appCanSniff() {
    std::vector<String> ifs;
    for (auto &n : hal::listDir("/sys/class/net")) {
        String t = hal::readFile("/sys/class/net/" + n + "/type", 16);
        if (t.toInt() == 280) ifs.push_back(n); // ARPHRD_CAN
    }
    String ifn = pickString("CAN interface", A_SNIFF, ifs, "No SocketCAN interface (can0) found");
    if (ifn.isEmpty()) return;
    static const int RATES[] = {10000, 20000, 50000, 100000, 125000, 250000, 500000, 800000, 1000000};
    std::vector<String> rn = {"keep current settings"};
    for (int r : RATES) rn.push_back(ui::fmtSI(r, "bit/s", 0));
    int rs = ui::listSelect("Bitrate", A_SNIFF, rn, 7);
    if (rs < 0) return;
    int lo = ui::listSelect("Mode", A_SNIFF, {"Listen-only (no ACK, invisible)", "Normal (can send)"});
    if (lo < 0) return;
    if (rs > 0) {
        hal::run("ip link set " + ifn + " down");
        hal::run("ip link set " + ifn + " type can bitrate " + String(RATES[rs - 1]) + (lo == 0 ? " listen-only on" : " listen-only off"));
        String r = hal::run("ip link set " + ifn + " up");
        if (r.length()) ui::toast(r.substring(0, 46), WARN, 1500);
    }
    int s = socket(PF_CAN, SOCK_RAW, CAN_RAW);
    ifreq ifr{};
    strncpy(ifr.ifr_name, ifn.c_str(), IFNAMSIZ - 1);
    ioctl(s, SIOCGIFINDEX, &ifr);
    sockaddr_can addr{};
    addr.can_family = AF_CAN;
    addr.can_ifindex = ifr.ifr_ifindex;
    if (s < 0 || bind(s, (sockaddr *)&addr, sizeof addr)) { ui::toast("cannot bind " + ifn, ERR, 1500); if (s >= 0) close(s); return; }
    fcntl(s, F_SETFL, O_NONBLOCK);
    ui::LogView log;
    uint32_t frames = 0, errs = 0;
    bool logging = false;
    uint32_t t0 = millis();
    while (true) {
        can_frame f;
        while (read(s, &f, sizeof f) == sizeof f) {
            frames++;
            bool ext = f.can_id & CAN_EFF_FLAG, rtr = f.can_id & CAN_RTR_FLAG;
            if (f.can_id & CAN_ERR_FLAG) { errs++; continue; }
            uint32_t id = f.can_id & (ext ? CAN_EFF_MASK : CAN_SFF_MASK);
            String l = strf(ext ? "%08X" : "%03X", id) + strf(" [%d] ", f.can_dlc) + (rtr ? String("RTR") : ui::hexList(f.data, std::min<int>(8, f.can_dlc)));
            log.add(strf("%6.3f ", (millis() - t0) / 1000.0) + l, ext ? INFO : A_SNIFF);
            if (logging) hal::sdAppend("logs/can.txt", timestamp() + " " + l + "\n");
        }
        ui::frame("CAN sniffer", A_SNIFF, lo ? "s:send  l:log  c:clear  esc:back" : "l:log  c:clear  esc:back");
        ui::textAt(6, ui::BODY_Y, strf("%s  frames %u  err %u", ifn.c_str(), frames, errs), MUTED, 1);
        if (logging) ui::pill(ui::W - 44, ui::BODY_Y - 2, "LOG", ERR, TEXT);
        log.draw(6, ui::BODY_Y + 13, ui::W - 12, ui::BODY_H - 14);
        hal::flush();
        Key k = hal::waitKey(30);
        if (ui::isBack(k)) break;
        if (log.handleScroll(k)) continue;
        if (k.is('c')) { log.clear(); frames = errs = 0; }
        if (k.is('l')) logging = !logging;
        if (k.is('s') && lo) {
            String in = "123#DEADBEEF";
            if (!ui::textInput("Frame id#hexdata", in, 40, A_SNIFF)) continue;
            int h = in.indexOf('#');
            if (h < 1) continue;
            can_frame o{};
            String id = in.substring(0, h), data = in.substring(h + 1);
            o.can_id = strtoul(id.c_str(), nullptr, 16);
            if (id.length() > 3) o.can_id |= CAN_EFF_FLAG;
            for (int i = 0; i + 1 < data.length() && o.can_dlc < 8; i += 2) o.data[o.can_dlc++] = strtoul(data.substring(i, i + 2).c_str(), nullptr, 16);
            bool ok = write(s, &o, sizeof o) == sizeof o;
            log.add("TX " + in, ok ? WARN : ERR);
        }
    }
    close(s);
}

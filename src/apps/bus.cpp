#include "apps.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace theme;

static std::vector<uint8_t> parseHex(const String &s) {
    std::vector<uint8_t> v;
    String t = s;
    t.replace(",", " ");
    int i = 0;
    while (i < t.length()) {
        while (i < t.length() && t[i] == ' ') i++;
        int e = t.indexOf(' ', i);
        if (e < 0) e = t.length();
        String tok = t.substring(i, e);
        if (tok.length()) v.push_back((uint8_t)strtoul(tok.c_str(), nullptr, 16));
        i = e + 1;
    }
    return v;
}

// =====================================================================
void appUartTerm() {
    String dev;
    static uint32_t baud = 115200;
    if (!pickUart("UART terminal", A_BUS, dev, baud)) return;
    uart::Port p;
    if (!p.open(dev, baud)) { ui::toast("cannot open " + dev, ERR, 1500); return; }
    ui::LogView log;
    String line, input;
    static int eol = 1; // 0 none, 1 CRLF, 2 LF, 3 CR
    const char *EOLS[] = {"", "\r\n", "\n", "\r"};
    const char *EOLN[] = {"none", "CRLF", "LF", "CR"};
    bool hex = false, logging = false;
    while (true) {
        uint8_t b[512];
        int n = p.read(b, sizeof b);
        for (int i = 0; i < n; i++) {
            if (hex) { line += ui::hex2(b[i]) + " "; if (line.length() >= 48) { log.add(line, A_BUS); line = ""; } continue; }
            if (b[i] == '\n') { log.add(line, TEXT); if (logging) hal::sdAppend("logs/uart_term.txt", line + "\n"); line = ""; }
            else if (b[i] == '\b' && line.length()) line.remove(line.length() - 1);
            else if (b[i] != '\r') line += (b[i] >= 32 && b[i] < 127) ? (char)b[i] : '.';
        }
        ui::frame("UART terminal", A_BUS, "enter:send  tab:eol  F2:hex  F3:log  esc:back");
        ui::textAt(6, ui::BODY_Y, strf("%s %u  eol %s%s", dev.c_str(), baud, EOLN[eol], hex ? "  HEX" : ""), MUTED, 1);
        if (logging) ui::pill(ui::W - 44, ui::BODY_Y - 2, "LOG", ERR, TEXT);
        auto &L = log.lines;
        log.draw(6, ui::BODY_Y + 12, ui::W - 12, ui::BODY_H - 34);
        (void)L;
        ui::textAt(6, ui::BODY_Y + ui::BODY_H - 20, "> " + line.substring(std::max(0, line.length() - 50)), DIM, 1);
        canvas.fillRoundRect(4, ui::BODY_Y + ui::BODY_H - 9, ui::W - 8, 12, 3, SURFACE2);
        ui::textAt(8, ui::BODY_Y + ui::BODY_H - 7, "$ " + input.substring(std::max(0, input.length() - 48)), TEXT, 1);
        hal::flush();
        Key k = hal::waitKey(20);
        if (!k) continue;
        if (ui::isBack(k)) break;
        if (log.handleScroll(k)) continue;
        if (k.code == K_TAB) eol = (eol + 1) % 4;
        else if (k.code == K_F2) hex = !hex;
        else if (k.code == K_F3) logging = !logging;
        else if (k.code == K_DEL) { if (input.length()) input.remove(input.length() - 1); }
        else if (k.code == K_ENTER) {
            if (input.startsWith("\\x")) { auto v = parseHex(input.substring(2)); p.write(v.data(), v.size()); }
            else p.write(input + EOLS[eol]);
            log.add(">> " + input, WARN);
            input = "";
        } else if (k.ctrl && k.ch == 'c') { uint8_t c = 3; p.write(&c, 1); }
        else if (k.ch) input += k.ch;
    }
}

// =====================================================================
void appBaud() {
    int mode = ui::listSelect("Baud finder", A_BUS, {"Probe pin (measure bit width)", "Serial port (try rates, score text)"});
    if (mode < 0) return;
    if (mode == 0) {
        static int p[1] = {0};
        const char *n[] = {"RX"};
        if (!assignPins("Baud finder", A_BUS, n, p, 1)) return;
        uint32_t last = 0;
        while (true) {
            ui::frame("Baud finder", A_BUS, "esc:back");
            ui::centered(70, "Listening on " + pinName(p[0]), MUTED, 1);
            ui::bigValue(40, 100, 240, "Detected baud", last ? String((unsigned)last) : String("--"), A_BUS);
            ui::centered(170, cap::engineInfo(), DIM, 1);
            hal::flush();
            if (cap::capture({p[0]}, 500000, 20000, 200000) > 10) {
                last = cap::guessBaud(0);
                std::vector<cap::Line> o;
                cap::decodeUARTsw(0, last, false, o);
            }
            if (ui::isBack(hal::poll())) break;
        }
        return;
    }
    String dev;
    uint32_t b0 = 115200;
    if (!pickUart("Baud finder", A_BUS, dev, b0, false)) return;
    uart::Port p;
    if (!p.open(dev, 9600)) { ui::toast("cannot open", ERR); return; }
    int bestI = -1;
    float best = 0;
    std::vector<float> score(NUM_BAUDS, 0);
    for (int i = 0; i < NUM_BAUDS; i++) {
        p.setBaud(BAUDS[i]);
        uint8_t b[2048];
        p.read(b, sizeof b); // drop stale
        uint32_t t0 = millis();
        int tot = 0, good = 0;
        while (millis() - t0 < 600) {
            int n = p.read(b, sizeof b);
            for (int k = 0; k < n; k++) { tot++; if ((b[k] >= 32 && b[k] < 127) || b[k] == '\r' || b[k] == '\n') good++; }
            ui::frame("Baud finder", A_BUS, "esc:abort");
            ui::textAt(8, ui::BODY_Y + 4, "Trying " + String((unsigned)BAUDS[i]) + " on " + dev, TEXT, 1);
            for (int j = 0; j <= i; j++) {
                ui::textAt(8, ui::BODY_Y + 22 + j * 14, String((unsigned)BAUDS[j]), MUTED, 1);
                ui::bar(80, ui::BODY_Y + 23 + j * 14, 200, 8, j == i ? (tot ? (float)good / tot : 0) : score[j], j == bestI ? GOOD : A_BUS);
            }
            hal::flush();
            if (ui::isBack(hal::poll())) return;
            delay(20);
        }
        score[i] = tot > 8 ? (float)good / tot : 0;
        if (score[i] > best) { best = score[i]; bestI = i; }
    }
    ui::message("Baud finder", A_BUS, {bestI >= 0 && best > 0.8f ? "Best match " + String((unsigned)BAUDS[bestI]) + " baud" : String("No clear match"),
                                       strf("printable ratio %.0f%%", best * 100), "Needs the target to be sending text."});
}

// =====================================================================
void appI2cScan() {
    if (!pickI2C(A_BUS)) return;
    while (true) {
        std::vector<uint8_t> found;
        ui::frame("I2C scanner", A_BUS, "enter:rescan  esc:back");
        ui::textAt(6, ui::BODY_Y, i2c::busName().substring(0, 52), MUTED, 1);
        int gx = 30, gy = ui::BODY_Y + 24, cw = 17, chh = 14;
        for (int c = 0; c < 16; c++) ui::textAt(gx + c * cw + 3, gy - 12, strf("%X", c), DIM, 1);
        for (int a = 0; a < 128; a++) {
            int r = a / 16, c = a % 16;
            if (c == 0) ui::textAt(6, gy + r * chh + 3, strf("%02X", a), DIM, 1);
            bool ok = a >= 0x03 && a <= 0x77 && i2c::probe(a);
            if (ok) found.push_back(a);
            canvas.fillRoundRect(gx + c * cw, gy + r * chh, cw - 2, chh - 2, 2, ok ? A_BUS : SURFACE);
            if (ok) ui::textAt(gx + c * cw + 1, gy + r * chh + 3, ui::hex2(a), BG, 1);
        }
        int y = gy + 8 * chh + 8;
        ui::textAt(6, y, String((int)found.size()) + " device(s)", TEXT, 1);
        for (size_t i = 0; i < found.size() && i < 12; i++)
            ui::textAt(6, y + 12 + i * 10, "0x" + ui::hex2(found[i]) + "  " + i2c::guess(found[i]), MUTED, 1);
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) break;
    }
    i2c::close();
}

// Register explorer: 256-byte hex dump, edit, watch for changes.
void appI2cExplorer() {
    if (!pickI2C(A_BUS)) return;
    float a = ui::numInput("Device address (hex ok: 0x68)", 0x68, A_BUS);
    uint8_t addr = (uint8_t)a;
    uint8_t regs[256], prev[256];
    bool okRow[16];
    memset(prev, 0, sizeof prev);
    int cur = 0;
    bool live = false;
    auto readAll = [&]() {
        memcpy(prev, regs, 256);
        for (int r = 0; r < 16; r++) okRow[r] = i2c::readReg(addr, r * 16, regs + r * 16, 16);
    };
    readAll();
    memcpy(prev, regs, 256);
    while (true) {
        ui::frame("I2C registers", A_BUS, "arrows:move  w:write  r:read  space:live  esc:back");
        ui::textAt(6, ui::BODY_Y, strf("dev 0x%02X  %s", addr, i2c::guess(addr)), MUTED, 1);
        int gx = 26, gy = ui::BODY_Y + 24;
        for (int c = 0; c < 16; c++) ui::textAt(gx + c * 18 + 3, gy - 12, strf("%X", c), DIM, 1);
        for (int r = 0; r < 16; r++) {
            ui::textAt(4, gy + r * 13, strf("%X0", r), DIM, 1);
            for (int c = 0; c < 16; c++) {
                int i = r * 16 + c;
                bool s = i == cur;
                if (s) canvas.fillRoundRect(gx + c * 18 - 1, gy + r * 13 - 2, 16, 12, 2, A_BUS);
                uint16_t col = !okRow[r] ? DIM : regs[i] != prev[i] ? WARN : regs[i] ? TEXT : MUTED;
                ui::textAt(gx + c * 18, gy + r * 13, okRow[r] ? ui::hex2(regs[i]) : String("--"), s ? BG : col, 1);
            }
        }
        int y = gy + 16 * 13 + 4;
        uint8_t v = regs[cur];
        String bits;
        for (int b = 7; b >= 0; b--) bits += ((v >> b) & 1) ? '1' : '0';
        ui::textAt(6, y, strf("reg 0x%02X = 0x%02X  %3u  %+4d  b", cur, v, v, (int8_t)v) + bits, TEXT, 1);
        if (live) ui::pill(ui::W - 50, ui::BODY_Y - 2, "LIVE", GOOD);
        hal::flush();
        Key k = hal::waitKey(live ? 200 : 0);
        if (live) readAll();
        if (!k) continue;
        if (ui::isBack(k)) break;
        if (k.code == K_LEFT) cur = (cur + 255) % 256;
        else if (k.code == K_RIGHT) cur = (cur + 1) % 256;
        else if (k.code == K_UP) cur = (cur + 240) % 256;
        else if (k.code == K_DOWN) cur = (cur + 16) % 256;
        else if (k.is('r')) readAll();
        else if (k.is(' ')) live = !live;
        else if (k.is('w')) {
            String s = ui::hex2(regs[cur]);
            if (!ui::textInput(strf("Write reg 0x%02X (hex)", cur).c_str(), s, 4, A_BUS)) continue;
            bool ok = i2c::writeReg(addr, cur, (uint8_t)strtoul(s.c_str(), nullptr, 16));
            ui::toast(ok ? "written" : "NACK", ok ? GOOD : ERR, 600);
            readAll();
        } else if (k.is('s')) {
            String out = strf("# I2C dump dev 0x%02X %s\n", addr, timestamp().c_str());
            for (int r = 0; r < 16; r++) out += strf("%02X: ", r * 16) + ui::hexList(regs + r * 16, 16) + "\n";
            String name = strf("logs/i2c_%02X_dump.txt", addr);
            hal::sdWrite(name.c_str(), out);
            ui::toast("saved " + name, GOOD, 1000);
        }
    }
    i2c::close();
}

// =====================================================================
// SPI flash reader: JEDEC ID, SFDP size, dump to file.
void appSpiFlash() {
    String dev = pickString("SPI flash", A_BUS, spi::devices(), "No /dev/spidev* (enable spidev in the device tree)");
    if (dev.isEmpty()) return;
    if (!spi::open(dev, 4000000, 0)) { ui::toast("cannot open " + dev, ERR); return; }
    uint8_t tx[4] = {0x9F, 0, 0, 0}, rx[4] = {0};
    spi::transfer(tx, rx, 4);
    uint8_t mf = rx[1], ty = rx[2], cap = rx[3];
    uint32_t size = (cap >= 0x10 && cap <= 0x20) ? (1u << cap) : 0;
    const char *vendor = mf == 0xEF ? "Winbond" : mf == 0xC8 ? "GigaDevice" : mf == 0xC2 ? "Macronix" : mf == 0x20 ? "Micron/XMC" :
                         mf == 0x1F ? "Adesto" : mf == 0x9D ? "ISSI" : mf == 0xBF ? "SST" : mf == 0x01 ? "Spansion" : "unknown";
    std::vector<String> info = {strf("JEDEC %02X %02X %02X", mf, ty, cap), String("Vendor ") + vendor,
                                size ? "Size " + ui::fmtSI(size, "B", 0) : String("Size unknown"), "", "d: dump whole chip to file", "esc: back"};
    while (true) {
        ui::frame("SPI flash", A_BUS, "d:dump  esc:back");
        for (size_t i = 0; i < info.size(); i++) ui::textAt(10, ui::BODY_Y + 8 + i * 12, info[i], i ? MUTED : TEXT, 1);
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) break;
        if (k.is('d') && size && ui::confirm("Dump whole chip to file?")) {
            String name = strf("logs/spiflash_%02X%02X%02X.bin", mf, ty, cap);
            hal::sdWrite(name.c_str(), "");
            FILE *f = fopen(hal::path(name).c_str(), "wb");
            std::vector<uint8_t> t(4 + 2048), r(4 + 2048); // spidev bufsiz is 4096
            for (uint32_t a = 0; f && a < size; a += 2048) {
                t[0] = 0x03; t[1] = a >> 16; t[2] = a >> 8; t[3] = a;
                spi::transfer(t.data(), r.data(), t.size());
                fwrite(r.data() + 4, 1, 2048, f);
                if ((a & 0xFFFF) == 0) {
                    ui::frame("SPI flash", A_BUS, "esc:abort");
                    ui::centered(140, "Reading " + ui::fmtSI(a, "B", 0), TEXT, 1);
                    ui::bar(40, 160, 240, 10, (float)a / size, A_BUS);
                    hal::flush();
                    if (ui::isBack(hal::poll())) break;
                }
            }
            if (f) fclose(f);
            ui::toast("saved " + name, GOOD, 1500);
        }
    }
    spi::close();
}

// =====================================================================
// 1-Wire via the kernel w1 subsystem (w1-gpio overlay).
void appOneWireScan() {
    String root = "/sys/bus/w1/devices/";
    if (!hal::exists(root)) { noHardware("1-Wire scanner", A_BUS, {"No w1 subsystem.", "Load w1-gpio with a device-tree overlay,", "e.g. on GP28 (gpio1 9) with 4k7 pull-up."}); return; }
    while (true) {
        auto devs = hal::listDir(root);
        ui::frame("1-Wire scanner", A_BUS, "esc:back  (refresh 1 s)");
        int y = ui::BODY_Y + 4, n = 0;
        for (auto &d : devs) {
            if (d.startsWith("w1_bus_master")) continue;
            n++;
            String fam = d.substring(0, 2);
            String what = fam == "28" ? "DS18B20" : fam == "10" ? "DS18S20" : fam == "22" ? "DS1822" : fam == "3b" ? "MAX31850" : fam == "01" ? "DS2401 ID" : "";
            String temp;
            String t = hal::readFile(root + d + "/temperature", 32);
            if (!t.isEmpty()) temp = String(t.toFloat() / 1000.0f, 2) + " C";
            ui::card(6, y, ui::W - 12, 28);
            ui::textAt(14, y + 5, d, TEXT, 1);
            ui::textAt(14, y + 16, what, MUTED, 1);
            if (temp.length()) ui::textAt(ui::W - 20 - temp.length() * 12, y + 7, temp, A_BUS, 2);
            y += 32;
        }
        if (!n) ui::centered(140, "No devices on the bus", MUTED, 1);
        hal::flush();
        if (ui::isBack(hal::waitKey(1000))) break;
    }
}

// =====================================================================
// Network <-> UART bridge (ser2net-style raw TCP). Lets a PC talk to the target over the USB network link.
void appNetBridge() {
    String dev;
    static uint32_t baud = 115200;
    if (!pickUart("Net-UART bridge", A_BUS, dev, baud)) return;
    uart::Port p;
    if (!p.open(dev, baud)) { ui::toast("cannot open " + dev, ERR); return; }
    int port = (int)ui::numInput("TCP port", 2323, A_BUS);
    int ls = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (bind(ls, (sockaddr *)&a, sizeof a) || listen(ls, 1)) { ui::toast("cannot listen on " + String(port), ERR); close(ls); return; }
    fcntl(ls, F_SETFL, O_NONBLOCK);
    int cs = -1;
    uint64_t up = 0, down = 0;
    String peer;
    while (true) {
        if (cs < 0) {
            sockaddr_in pa{};
            socklen_t pl = sizeof pa;
            cs = accept(ls, (sockaddr *)&pa, &pl);
            if (cs >= 0) {
                fcntl(cs, F_SETFL, O_NONBLOCK);
                setsockopt(cs, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                peer = inet_ntoa(pa.sin_addr);
            }
        }
        uint8_t b[2048];
        int n = p.read(b, sizeof b);
        if (n > 0 && cs >= 0) { if (send(cs, b, n, MSG_NOSIGNAL) < 0) { close(cs); cs = -1; } down += n; }
        if (cs >= 0) {
            int r = recv(cs, b, sizeof b, 0);
            if (r == 0) { close(cs); cs = -1; peer = ""; }
            else if (r > 0) { p.write(b, r); up += r; }
        }
        ui::frame("Net-UART bridge", A_BUS, "esc:stop");
        ui::card(6, ui::BODY_Y + 4, ui::W - 12, 120);
        int y = ui::BODY_Y + 12;
        ui::kv(14, y, ui::W - 28, "Serial", dev + " @" + String((unsigned)baud)); y += 14;
        ui::kv(14, y, ui::W - 28, "Listen", hal::ipAddress() + ":" + String(port), A_BUS); y += 14;
        ui::kv(14, y, ui::W - 28, "Client", cs >= 0 ? peer : String("waiting"), cs >= 0 ? GOOD : MUTED); y += 14;
        ui::kv(14, y, ui::W - 28, "PC -> target", ui::fmtSI(up, "B", 0)); y += 14;
        ui::kv(14, y, ui::W - 28, "target -> PC", ui::fmtSI(down, "B", 0)); y += 20;
        ui::textAt(14, y, "PC: nc " + hal::ipAddress() + " " + String(port), DIM, 1);
        ui::textAt(14, y + 12, "or: socat - TCP:<ip>:" + String(port), DIM, 1);
        hal::flush();
        if (ui::isBack(hal::waitKey(10))) break;
    }
    if (cs >= 0) close(cs);
    close(ls);
}

// =====================================================================
void appGps() {
    String dev;
    static uint32_t baud = 9600;
    if (!pickUart("GPS / NMEA", A_BUS, dev, baud)) return;
    uart::Port p;
    if (!p.open(dev, baud)) { ui::toast("cannot open", ERR); return; }
    String line, lat = "-", lon = "-", fix = "no fix", tm = "-", alt = "-", spd = "-", sats = "0", hdop = "-";
    ui::LogView raw;
    bool showRaw = false;
    auto field = [](const String &s, int n) {
        int st = 0;
        for (int i = 0; i < n; i++) { st = s.indexOf(',', st) + 1; if (st <= 0) return String(""); }
        int e = s.indexOf(',', st);
        return s.substring(st, e < 0 ? s.length() : e);
    };
    auto deg = [](const String &v, const String &h) {
        if (v.length() < 4) return String("-");
        float f = v.toFloat();
        int d = (int)(f / 100);
        float m = f - d * 100;
        return String(d + m / 60, 6) + " " + h;
    };
    while (true) {
        uint8_t b[512];
        int n = p.read(b, sizeof b);
        for (int i = 0; i < n; i++) {
            if (b[i] == '\n') {
                line.trim();
                if (line.startsWith("$")) {
                    raw.add(line, line.indexOf("GGA") > 0 ? A_BUS : MUTED);
                    String t = line.substring(3, 6);
                    if (t == "GGA") {
                        tm = field(line, 1); lat = deg(field(line, 2), field(line, 3)); lon = deg(field(line, 4), field(line, 5));
                        int q = field(line, 6).toInt();
                        fix = q == 0 ? "no fix" : q == 1 ? "GPS" : q == 2 ? "DGPS" : q == 4 ? "RTK" : q == 5 ? "RTK float" : "fix " + String(q);
                        sats = field(line, 7); hdop = field(line, 8); alt = field(line, 9) + " m";
                    } else if (t == "RMC") spd = String(field(line, 7).toFloat() * 1.852f, 1) + " km/h";
                }
                line = "";
            } else if (b[i] != '\r' && line.length() < 120) line += (char)b[i];
        }
        ui::frame("GPS / NMEA", A_BUS, "r:raw  esc:back");
        if (showRaw) raw.draw(6, ui::BODY_Y + 2, ui::W - 12, ui::BODY_H - 4);
        else {
            ui::bigValue(6, ui::BODY_Y + 2, 150, "Fix", fix, fix == "no fix" ? WARN : GOOD);
            ui::bigValue(164, ui::BODY_Y + 2, 150, "Satellites", sats, A_BUS);
            ui::card(6, ui::BODY_Y + 62, ui::W - 12, 100);
            int y = ui::BODY_Y + 70;
            ui::kv(14, y, ui::W - 28, "Latitude", lat); y += 14;
            ui::kv(14, y, ui::W - 28, "Longitude", lon); y += 14;
            ui::kv(14, y, ui::W - 28, "Altitude", alt); y += 14;
            ui::kv(14, y, ui::W - 28, "Speed", spd); y += 14;
            ui::kv(14, y, ui::W - 28, "UTC", tm.length() >= 6 ? tm.substring(0, 2) + ":" + tm.substring(2, 4) + ":" + tm.substring(4, 6) : tm); y += 14;
            ui::kv(14, y, ui::W - 28, "HDOP", hdop);
        }
        hal::flush();
        Key k = hal::waitKey(50);
        if (ui::isBack(k)) break;
        if (k.is('r')) showRaw = !showRaw;
        raw.handleScroll(k);
    }
}

// =====================================================================
void app595() {
    static int p[3] = {0, 1, 2};
    const char *n[] = {"DATA (SER)", "CLOCK (SRCLK)", "LATCH (RCLK)"};
    if (!assignPins("74HC595 tester", A_BUS, n, p, 3)) return;
    for (int i = 0; i < 3; i++) gpio::setMode(p[i], gpio::OUT, 0);
    static int chips = 1;
    uint32_t val = 0;
    int cur = 0, mode = 0; // 0 manual, 1 walk, 2 count
    uint32_t t = millis();
    auto shift = [&]() {
        for (int b = chips * 8 - 1; b >= 0; b--) {
            gpio::write(p[0], (val >> b) & 1);
            gpio::write(p[1], 1); gpio::write(p[1], 0);
        }
        gpio::write(p[2], 1); gpio::write(p[2], 0);
    };
    shift();
    while (true) {
        if (mode && millis() - t > 150) {
            t = millis();
            uint32_t mask = chips == 4 ? 0xFFFFFFFF : (1u << (chips * 8)) - 1;
            val = mode == 1 ? ((val << 1) & mask ? (val << 1) & mask : 1) : (val + 1) & mask;
            shift();
        }
        ui::frame("74HC595 tester", A_BUS, "l/r:bit  spc:toggle  w:walk  c:count  n:chips  esc:back");
        ui::textAt(8, ui::BODY_Y + 4, strf("%d chip(s)  value 0x%0*X", chips, chips * 2, val), TEXT, 1);
        for (int b = 0; b < chips * 8; b++) {
            int row = b / 8, col = 7 - b % 8;
            int x = 20 + col * 36, y = ui::BODY_Y + 30 + row * 44;
            bool on = (val >> b) & 1;
            canvas.fillCircle(x + 12, y + 12, 12, on ? ERR : SURFACE2);
            if (b == cur && !mode) canvas.drawCircle(x + 12, y + 12, 15, A_BUS);
            ui::textAt(x + 4, y + 28, "Q" + String(b), MUTED, 1);
        }
        hal::flush();
        Key k = hal::waitKey(40);
        if (ui::isBack(k)) break;
        if (k.code == K_LEFT) cur = (cur + 1) % (chips * 8);
        if (k.code == K_RIGHT) cur = (cur + chips * 8 - 1) % (chips * 8);
        if (k.is(' ')) { mode = 0; val ^= 1u << cur; shift(); }
        if (k.is('w')) mode = mode == 1 ? 0 : 1;
        if (k.is('c')) mode = mode == 2 ? 0 : 2;
        if (k.is('n')) { chips = chips % 4 + 1; val = 0; cur = 0; shift(); }
        if (k.is('0')) { val = 0; shift(); }
    }
}

// =====================================================================
// USB device list from sysfs (adapters plugged into the Lyra's host port).
void appUsbDevices() {
    while (true) {
        std::vector<String> items;
        String root = "/sys/bus/usb/devices/";
        for (auto &d : hal::listDir(root)) {
            if (d.indexOf(':') >= 0) continue;
            String b = root + d + "/";
            String vid = hal::readFile(b + "idVendor", 8), pid = hal::readFile(b + "idProduct", 8);
            if (vid.isEmpty()) continue;
            vid.trim(); pid.trim();
            String prod = hal::readFile(b + "product", 64), man = hal::readFile(b + "manufacturer", 64), spd = hal::readFile(b + "speed", 16);
            prod.trim(); man.trim(); spd.trim();
            String drv;
            for (auto &i : hal::listDir(root, (d + ":").c_str())) {
                char l[256] = {0};
                if (readlink((root + i + "/driver").c_str(), l, sizeof l - 1) > 0) { String s = l; drv = s.substring(s.lastIndexOf('/') + 1); break; }
            }
            items.push_back(vid + ":" + pid + " " + (prod.isEmpty() ? man : prod).substring(0, 22) + " " + spd + "M" + (drv.isEmpty() ? String("") : " [" + drv + "]"));
        }
        if (items.empty()) items.push_back("No USB devices");
        int s = ui::listSelect("USB devices", A_BUS, items);
        if (s < 0) return;
    }
}

// =====================================================================
// Protocol hub: line-based command console for UART / I2C / SPI with presets.
void appProtoHub() {
    int bus = ui::listSelect("Protocol hub", A_BUS, {"I2C master", "SPI master", "UART"});
    if (bus < 0) return;
    uart::Port up;
    String target;
    if (bus == 0) { if (!pickI2C(A_BUS)) return; target = i2c::busName(); }
    if (bus == 1) {
        String d = pickString("SPI device", A_BUS, spi::devices(), "No /dev/spidev*");
        if (d.isEmpty()) return;
        int m = ui::listSelect("SPI mode", A_BUS, {"Mode 0", "Mode 1", "Mode 2", "Mode 3"});
        if (m < 0 || !spi::open(d, 1000000, m)) return;
        target = d + " mode " + String(m);
    }
    if (bus == 2) {
        String d;
        static uint32_t baud = 115200;
        if (!pickUart("UART", A_BUS, d, baud) || !up.open(d, baud)) return;
        target = d + " @" + String((unsigned)baud);
    }
    std::vector<String> presets;
    String custom = hal::sdRead("hub_commands.txt");
    const char *pre = bus == 0 ? "i2c:" : bus == 1 ? "spi:" : "uart:";
    for (int i = 0; i < custom.length();) {
        int e = custom.indexOf('\n', i);
        if (e < 0) e = custom.length();
        String l = custom.substring(i, e);
        l.trim();
        if (l.startsWith(pre)) presets.push_back(l.substring(strlen(pre)));
        i = e + 1;
    }
    if (bus == 0) for (const char *s : {"scan", "rr 68 75 1", "rr 76 D0 1", "w 3C 00 AF", "r 50 16"}) presets.push_back(s);
    if (bus == 1) for (const char *s : {"x 9F 00 00 00", "x 90 00 00 00 00 00", "x 05 00"}) presets.push_back(s);
    if (bus == 2) for (const char *s : {"AT", "AT+GMR", "help", "\\x55 AA"}) presets.push_back(s);
    ui::LogView log;
    log.add("Target " + target, MUTED);
    log.add(bus == 0 ? "cmds: scan | w AA d0 d1.. | r AA n | rr AA REG n" : bus == 1 ? "cmds: x d0 d1 .. (full duplex)" : "text, or \\x hex bytes", DIM);
    String input;
    bool logging = false;
    auto exec = [&](String cmd) {
        cmd.trim();
        if (cmd.isEmpty()) return;
        log.add("> " + cmd, WARN);
        if (logging) hal::sdAppend("logs/hub.txt", timestamp() + " > " + cmd + "\n");
        String res;
        if (bus == 0) {
            auto a = parseHex(cmd.substring(cmd.indexOf(' ') + 1));
            if (cmd.startsWith("scan")) {
                for (int x = 3; x < 0x78; x++) if (i2c::probe(x)) res += ui::hex2(x) + " ";
                if (res.isEmpty()) res = "none";
            } else if (cmd.startsWith("rr") && a.size() >= 3) {
                std::vector<uint8_t> r(a[2]);
                res = i2c::readReg(a[0], a[1], r.data(), r.size()) ? ui::hexList(r.data(), r.size()) : String("NACK");
            } else if (cmd.startsWith("r") && a.size() >= 2) {
                std::vector<uint8_t> r(a[1]);
                res = i2c::read(a[0], r.data(), r.size()) ? ui::hexList(r.data(), r.size()) : String("NACK");
            } else if (cmd.startsWith("w") && a.size() >= 1) {
                res = i2c::write(a[0], a.data() + 1, a.size() - 1) ? "ACK" : "NACK";
            } else res = "?";
        } else if (bus == 1) {
            auto a = parseHex(cmd.substring(cmd.indexOf(' ') + 1));
            std::vector<uint8_t> r(a.size());
            res = spi::transfer(a.data(), r.data(), a.size()) ? ui::hexList(r.data(), r.size()) : String("error");
        } else {
            if (cmd.startsWith("\\x")) { auto v = parseHex(cmd.substring(2)); up.write(v.data(), v.size()); }
            else up.write(cmd + "\r\n");
            delay(150);
            uint8_t b[1024];
            int n = up.read(b, sizeof b);
            for (int i = 0; i < n; i++) res += (b[i] >= 32 && b[i] < 127) ? (char)b[i] : b[i] == '\n' ? '|' : '.';
            if (res.isEmpty()) res = "(no reply)";
        }
        log.add(res, TEXT);
        if (logging) hal::sdAppend("logs/hub.txt", res + "\n");
    };
    while (true) {
        if (bus == 2) {
            uint8_t b[512];
            int n = up.read(b, sizeof b);
            if (n > 0) { String s; for (int i = 0; i < n; i++) s += (b[i] >= 32 && b[i] < 127) ? (char)b[i] : b[i] == '\n' ? '|' : '.'; log.add(s, MUTED); }
        }
        ui::frame("Protocol hub", A_BUS, "enter:run  tab:presets  F3:log  esc:back");
        if (logging) ui::pill(ui::W - 44, ui::BODY_Y - 2, "LOG", ERR, TEXT);
        log.draw(6, ui::BODY_Y + 2, ui::W - 12, ui::BODY_H - 18);
        canvas.fillRoundRect(4, ui::BODY_Y + ui::BODY_H - 13, ui::W - 8, 13, 3, SURFACE2);
        ui::textAt(8, ui::BODY_Y + ui::BODY_H - 10, "$ " + input.substring(std::max(0, input.length() - 48)), TEXT, 1);
        hal::flush();
        Key k = hal::waitKey(40);
        if (!k) continue;
        if (ui::isBack(k)) break;
        if (log.handleScroll(k)) continue;
        if (k.code == K_ENTER) { exec(input); input = ""; }
        else if (k.code == K_TAB) { int s = ui::listSelect("Presets", A_BUS, presets); if (s >= 0) exec(presets[s]); }
        else if (k.code == K_F3) logging = !logging;
        else if (k.code == K_DEL) { if (input.length()) input.remove(input.length() - 1); }
        else if (k.ch) input += k.ch;
    }
    i2c::close();
    spi::close();
}

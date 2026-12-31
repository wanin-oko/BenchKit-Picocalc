#include "apps.h"
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>

using namespace theme;

// =====================================================================
static const char *COLN[] = {"black", "brown", "red", "orange", "yellow", "green", "blue", "violet", "grey", "white"};
static const uint16_t COLC[] = {rgb(20, 20, 20), rgb(120, 70, 30), rgb(220, 40, 40), rgb(255, 140, 0), rgb(250, 220, 0),
                                rgb(40, 170, 60), rgb(40, 90, 230), rgb(150, 60, 200), rgb(130, 130, 130), rgb(240, 240, 240)};

void appCalc() {
    String title = "pick a calculation", r1, r2, r3;
    int bands[4] = {-1, -1, -1, -1};
    int sel = 0;
    const char *items[] = {"LED series resistor", "Voltage divider", "RC filter cutoff", "555 astable", "Resistor colour bands",
                           "Ohm's law / power", "E-series nearest value", "LC resonance", "Battery runtime", "dB / ratio"};
    const int NI = 10;
    while (true) {
        ui::frame("Bench calculator", A_UTIL, "enter:compute  up/dn:pick  0-9:jump  esc:back");
        for (int i = 0; i < NI; i++) {
            int y = ui::BODY_Y + 2 + i * 14;
            if (i == sel) canvas.fillRoundRect(3, y - 2, ui::W - 6, 13, 3, SURFACE2);
            ui::textAt(8, y, String((i + 1) % 10) + "  " + items[i], i == sel ? TEXT : MUTED, 1);
        }
        int cy = ui::BODY_Y + 148;
        ui::card(4, cy, ui::W - 8, ui::BODY_H - 150, A_UTIL);
        ui::textAt(12, cy + 8, title, A_UTIL, 1);
        ui::textAt(12, cy + 24, r1, TEXT, 2);
        ui::textAt(12, cy + 48, r2, MUTED, 1);
        ui::textAt(12, cy + 60, r3, MUTED, 1);
        if (bands[0] >= 0) {
            int bx = 160, by = cy + 70;
            canvas.fillRoundRect(bx, by, 140, 30, 10, rgb(210, 180, 140));
            for (int b = 0; b < 4; b++) canvas.fillRect(bx + 20 + b * 24 + (b == 3 ? 16 : 0), by, 10, 30, b == 3 ? rgb(212, 175, 55) : COLC[bands[b]]);
        }
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) break;
        if (k.code == K_UP) { sel = (sel + NI - 1) % NI; continue; }
        if (k.code == K_DOWN) { sel = (sel + 1) % NI; continue; }
        int c = -1;
        if (k.code == K_ENTER) c = sel;
        if (k.ch >= '0' && k.ch <= '9') c = sel = (k.ch - '0' + 9) % 10;
        if (c < 0) continue;
        bands[0] = -1;
        r1 = r2 = r3 = "";
        title = items[c];
        float a, b, d;
        switch (c) {
            case 0:
                a = ui::numInput("Supply volts", 5, A_UTIL); b = ui::numInput("LED forward volts", 2, A_UTIL); d = ui::numInput("LED current mA", 10, A_UTIL);
                if (a > b && d > 0) { r1 = String((a - b) / d * 1000, 0) + " ohm"; r2 = String((a - b) * d, 1) + " mW in R"; }
                else r1 = "bad values";
                break;
            case 1:
                a = ui::numInput("Input volts", 5, A_UTIL); b = ui::numInput("R top (ohm)", 10000, A_UTIL); d = ui::numInput("R bottom (ohm)", 10000, A_UTIL);
                r1 = String(a * d / (b + d), 3) + " V"; r2 = String(a / (b + d) * 1000, 3) + " mA, ratio x" + String((b + d) / d, 3);
                break;
            case 2:
                a = ui::numInput("R (ohm)", 10000, A_UTIL); b = ui::numInput("C (F, e.g. 100n)", 100e-9f, A_UTIL);
                r1 = ui::fmtSI(1 / (2 * PI * a * b), "Hz", 1); r2 = "tau " + ui::fmtSI(a * b, "s");
                break;
            case 3:
                a = ui::numInput("R1 (ohm)", 1000, A_UTIL); b = ui::numInput("R2 (ohm)", 10000, A_UTIL); d = ui::numInput("C (F, e.g. 10u)", 10e-6f, A_UTIL);
                r1 = ui::fmtSI(1.44f / ((a + 2 * b) * d), "Hz", 2); r2 = "duty " + String((a + b) / (a + 2 * b) * 100, 1) + "%";
                break;
            case 4: {
                long v = lroundf(ui::numInput("Resistance (ohm, 4k7 ok)", 4700, A_UTIL));
                if (v < 10) { r1 = ">= 10 ohm"; break; }
                int m = 0;
                while (v >= 100) { v = lroundf(v / 10.0f); m++; }
                if (m > 9) { r1 = "too large"; break; }
                bands[0] = v / 10; bands[1] = v % 10; bands[2] = m; bands[3] = 0;
                r1 = COLN[bands[0]];
                r2 = String(COLN[bands[1]]) + ", " + COLN[bands[2]] + ", gold";
                break;
            }
            case 5:
                a = ui::numInput("Volts (0 = unknown)", 0, A_UTIL); b = ui::numInput("Amps (0 = unknown)", 0, A_UTIL);
                if (a > 0 && b > 0) { r1 = ui::fmtSI(a / b, "ohm"); r2 = ui::fmtSI(a * b, "W"); }
                else {
                    d = ui::numInput("Ohms", 1000, A_UTIL);
                    if (a > 0) { r1 = ui::fmtSI(a / d, "A"); r2 = ui::fmtSI(a * a / d, "W"); }
                    else if (b > 0) { r1 = ui::fmtSI(b * d, "V"); r2 = ui::fmtSI(b * b * d, "W"); }
                    else r1 = "need V or I";
                }
                break;
            case 6: {
                static const float E12[] = {1.0, 1.2, 1.5, 1.8, 2.2, 2.7, 3.3, 3.9, 4.7, 5.6, 6.8, 8.2};
                static const float E24[] = {1.0, 1.1, 1.2, 1.3, 1.5, 1.6, 1.8, 2.0, 2.2, 2.4, 2.7, 3.0, 3.3, 3.6, 3.9, 4.3, 4.7, 5.1, 5.6, 6.2, 6.8, 7.5, 8.2, 9.1};
                static const float E96[] = {1.00, 1.02, 1.05, 1.07, 1.10, 1.13, 1.15, 1.18, 1.21, 1.24, 1.27, 1.30, 1.33, 1.37, 1.40, 1.43, 1.47, 1.50, 1.54, 1.58, 1.62, 1.65, 1.69, 1.74,
                                            1.78, 1.82, 1.87, 1.91, 1.96, 2.00, 2.05, 2.10, 2.15, 2.21, 2.26, 2.32, 2.37, 2.43, 2.49, 2.55, 2.61, 2.67, 2.74, 2.80, 2.87, 2.94, 3.01, 3.09,
                                            3.16, 3.24, 3.32, 3.40, 3.48, 3.57, 3.65, 3.74, 3.83, 3.92, 4.02, 4.12, 4.22, 4.32, 4.42, 4.53, 4.64, 4.75, 4.87, 4.99, 5.11, 5.23, 5.36, 5.49,
                                            5.62, 5.76, 5.90, 6.04, 6.19, 6.34, 6.49, 6.65, 6.81, 6.98, 7.15, 7.32, 7.50, 7.68, 7.87, 8.06, 8.25, 8.45, 8.66, 8.87, 9.09, 9.31, 9.53, 9.76};
                a = ui::numInput("Target value", 4500, A_UTIL);
                float dec = powf(10, floorf(log10f(a)));
                auto best = [&](const float *e, int n) {
                    float bv = 0;
                    for (int i = 0; i < n; i++) for (float m : {dec, dec * 10}) if (!bv || fabsf(e[i] * m - a) < fabsf(bv - a)) bv = e[i] * m;
                    return bv;
                };
                float b96 = best(E96, 96), b24 = best(E24, 24), b12 = best(E12, 12);
                r1 = "E96 " + ui::fmtSI(b96, "", 3);
                r2 = "E24 " + ui::fmtSI(b24, "", 2) + strf("  (%+.1f%%)", (b24 - a) / a * 100);
                r3 = "E12 " + ui::fmtSI(b12, "", 2) + strf("  (%+.1f%%)", (b12 - a) / a * 100);
                break;
            }
            case 7:
                a = ui::numInput("L (H, e.g. 10u)", 10e-6f, A_UTIL); b = ui::numInput("C (F, e.g. 100p)", 100e-12f, A_UTIL);
                r1 = ui::fmtSI(1 / (2 * PI * sqrtf(a * b)), "Hz", 3); r2 = "Z0 " + ui::fmtSI(sqrtf(a / b), "ohm");
                break;
            case 8:
                a = ui::numInput("Capacity mAh", 3000, A_UTIL); b = ui::numInput("Load mA", 150, A_UTIL);
                r1 = String(a / b * 0.85f, 1) + " h"; r2 = "at 85% usable capacity";
                break;
            case 9:
                a = ui::numInput("Ratio (e.g. 2, 0.5)", 2, A_UTIL);
                r1 = String(20 * log10f(a), 2) + " dB (voltage)"; r2 = String(10 * log10f(a), 2) + " dB (power)";
                break;
        }
    }
}

// =====================================================================
// File browser for the data dir: logs, captures, screenshots, configs.
static void viewText(const String &full) {
    String data = hal::readFile(full, 4 << 20);
    std::vector<String> lines;
    for (int i = 0; i < data.length();) {
        int e = data.indexOf('\n', i);
        if (e < 0) e = data.length();
        String l = data.substring(i, e);
        l.replace("\r", "");
        for (int j = 0; j < l.length() || j == 0; j += 52) { lines.push_back(l.substring(j, j + 52)); if (!l.length()) break; }
        i = e + 1;
    }
    int top = std::max(0, (int)lines.size() - 27);
    const int rows = 27;
    while (true) {
        ui::frame(full.substring(full.lastIndexOf('/') + 1).c_str(), A_UTIL, "up/dn  pgup/pgdn  home/end  esc:back");
        for (int r = 0; r < rows && top + r < (int)lines.size(); r++) ui::textAt(4, ui::BODY_Y + r * 10, lines[top + r], TEXT, 1);
        ui::textAt(ui::W - 80, ui::BODY_Y + ui::BODY_H - 9, strf("%d/%d", top + 1, (int)lines.size()), DIM, 1);
        hal::flush();
        Key k = hal::waitKey();
        int mx = std::max(0, (int)lines.size() - rows);
        if (ui::isBack(k)) return;
        if (k.code == K_DOWN) top = std::min(mx, top + 1);
        if (k.code == K_UP) top = std::max(0, top - 1);
        if (k.code == K_PGDN) top = std::min(mx, top + rows);
        if (k.code == K_PGUP) top = std::max(0, top - rows);
        if (k.code == K_HOME) top = 0;
        if (k.code == K_END) top = mx;
    }
}
static void viewBmp(const String &full) {
    String d = hal::readFile(full, 1 << 20);
    const uint8_t *b = (const uint8_t *)d.c_str();
    if (d.length() < 54 || b[0] != 'B') { ui::toast("not a BMP", ERR); return; }
    int off = b[10] | b[11] << 8, w = b[18] | b[19] << 8;
    int h = (int32_t)(b[22] | b[23] << 8 | b[24] << 16 | b[25] << 24);
    bool flip = h > 0;
    h = abs(h);
    int row = w * 3;
    canvas.fillSprite(theme::BG);
    for (int y = 0; y < h && y < 320; y++)
        for (int x = 0; x < w && x < 320; x++) {
            int sy = flip ? h - 1 - y : y;
            size_t o = off + sy * row + x * 3;
            if (o + 2 >= (size_t)d.length()) continue;
            canvas.drawPixel(x, y, rgb(b[o + 2], b[o + 1], b[o]));
        }
    hal::flush();
    hal::waitKey();
}
void appFiles() {
    String dir = hal::dataDir();
    while (true) {
        auto names = hal::listDir(dir);
        std::vector<String> items;
        if (dir != hal::dataDir()) items.push_back("../");
        for (auto &n : names) {
            struct stat st;
            String p = dir + "/" + n;
            if (stat(p.c_str(), &st)) continue;
            if (S_ISDIR(st.st_mode)) items.push_back(n + "/");
            else items.push_back(n + "  " + ui::fmtSI(st.st_size, "B", st.st_size < 1000 ? 0 : 1));
        }
        if (items.empty()) items.push_back("(empty)");
        String rel = dir.substring(hal::dataDir().length());
        int s = ui::listSelect(("Files " + rel).c_str(), A_UTIL, items);
        if (s < 0) { if (dir == hal::dataDir()) return; dir = dir.substring(0, dir.lastIndexOf('/')); continue; }
        String it = items[s];
        if (it == "../") { dir = dir.substring(0, dir.lastIndexOf('/')); continue; }
        if (it == "(empty)") continue;
        if (it.endsWith("/")) { dir += "/" + it.substring(0, it.length() - 1); continue; }
        String name = it.substring(0, it.indexOf("  "));
        String full = dir + "/" + name;
        int a = ui::listSelect(name.c_str(), A_UTIL, {"View", "Delete", "Cancel"});
        if (a == 0) { if (name.endsWith(".bmp")) viewBmp(full); else viewText(full); }
        if (a == 1 && ui::confirm("Delete this file?")) unlink(full.c_str());
    }
}

// =====================================================================
void appPinout() {
    int page = 0;
    while (true) {
        ui::frame("Pinout", A_UTIL, "l/r:page  esc:back");
        if (page == 0) {
            ui::textAt(6, ui::BODY_Y + 2, "PicoCalc side header J703 (Luckfox Lyra)", A_UTIL, 1);
            struct R { const char *pin, *lab, *soc, *note; uint16_t c; };
            R rows[] = {{"1", "3V3", "", "3.3 V out", ERR}, {"2", "GP2", "gpio0 12", "RM_IO12  boot strap", GOOD}, {"3", "GP3", "gpio0 13", "RM_IO13  boot strap", GOOD},
                        {"4", "GP4", "gpio0 0", "RM_IO0  audio mod", GOOD}, {"5", "GP5", "gpio0 1", "RM_IO1", GOOD}, {"6", "GP21", "gpio1 11", "RM_IO26 GPIO1_B3", GOOD},
                        {"7", "GP28", "gpio1 9", "RM_IO24 GPIO1_B1", GOOD}, {"8", "GND", "", "ground", MUTED}};
            int y = ui::BODY_Y + 18;
            for (auto &r : rows) {
                canvas.fillRoundRect(6, y, 22, 18, 4, SURFACE2);
                ui::textAt(14, y + 5, r.pin, TEXT, 1);
                ui::textAt(36, y + 1, r.lab, r.c, 2);
                ui::textAt(100, y + 5, r.soc, TEXT, 1);
                ui::textAt(170, y + 5, r.note, DIM, 1);
                y += 22;
            }
            ui::textAt(6, y + 4, "3.3 V logic only. GP2/GP3 must float at power-on.", WARN, 1);
            ui::textAt(6, y + 16, "Edit pins.conf to change or add pins.", MUTED, 1);
        } else {
            ui::textAt(6, ui::BODY_Y + 2, "Inside the PicoCalc", A_UTIL, 1);
            const char *T[] = {"Display  ST7365P/ILI9488 320x320, SPI0 + DC on GPIO0",
                               "Keyboard STM32 MCU on I2C, addr 0x1F (also battery,", "         backlights, power-off)",
                               "SD slot  front slot on SPI1 (mmc-spi), Lyra slot = SDMMC",
                               "Audio    PWM nets on Pico pins 31/32 = Lyra SARADC IN2/3", "         (1.8 V) - needs the audio bodge for sound",
                               "USB      Lyra USB-C = OTG, 3.3 V host pads for dongles", "Debug    GP0/GP1 = UART0 (RM_IO22/23) via USB-C bridge",
                               "", "RK3506G2: 3x Cortex-A7 1.2 GHz + Cortex-M0, 128 MB", "Any RM_IO pin can carry UART/I2C/SPI/PWM/CAN via the",
                               "device tree (pin matrix), see the README."};
            for (int i = 0; i < 12; i++) ui::textAt(6, ui::BODY_Y + 18 + i * 12, T[i], TEXT, 1);
        }
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) break;
        if (k.code == K_LEFT || k.code == K_RIGHT) page ^= 1;
    }
}

// =====================================================================
// Run a shell command and show its output (history kept).
static void runAndShow(const String &cmd, const char *title) {
    ui::LogView log;
    log.add("$ " + cmd, WARN);
    String full = "cd '" + hal::dataDir() + "' && (" + cmd + ") 2>&1";
    FILE *p = popen(full.c_str(), "r");
    if (!p) { log.add("popen failed", ERR); }
    int fd = p ? fileno(p) : -1;
    if (fd >= 0) fcntl(fd, F_SETFL, O_NONBLOCK);
    String line;
    bool done = !p;
    while (true) {
        if (!done) {
            char b[512];
            ssize_t n = read(fd, b, sizeof b);
            if (n == 0) { done = true; if (line.length()) log.add(line); int rc = pclose(p); p = nullptr; log.add(strf("[exit %d]", WEXITSTATUS(rc)), DIM); }
            for (ssize_t i = 0; i < n; i++) {
                if (b[i] == '\n') { log.add(line); line = ""; }
                else if (b[i] == '\t') line += "  ";
                else if (b[i] >= 32 || b[i] < 0) line += b[i];
            }
        }
        ui::frame(title, A_UTIL, done ? "esc:back  shift+up/dn:scroll" : "running...  esc:leave");
        log.draw(4, ui::BODY_Y, ui::W - 8, ui::BODY_H);
        hal::flush();
        Key k = hal::waitKey(30);
        if (log.handleScroll(k)) continue;
        if (ui::isBack(k)) break;
    }
    if (p) pclose(p);
}
void appShell() {
    std::vector<String> hist;
    String h = hal::sdRead("shell_history.txt");
    for (int i = 0; i < h.length();) { int e = h.indexOf('\n', i); if (e < 0) e = h.length(); if (e > i) hist.push_back(h.substring(i, e)); i = e + 1; }
    for (const char *s : {"dmesg | tail -40", "ip -brief addr", "lsusb", "i2cdetect -l", "gpioinfo", "cat /sys/kernel/debug/pinctrl/*/pinmux-pins | head -60", "free -h", "df -h"})
        if (std::find(hist.begin(), hist.end(), String(s)) == hist.end()) hist.push_back(s);
    while (true) {
        std::vector<String> items = {"> type a new command"};
        for (int i = hist.size() - 1; i >= 0; i--) items.push_back(hist[i]);
        int s = ui::listSelect("Shell", A_UTIL, items);
        if (s < 0) return;
        String cmd = s == 0 ? String("") : items[s];
        if (s == 0 && !ui::textInput("Command", cmd, 200, A_UTIL)) continue;
        if (cmd.isEmpty()) continue;
        hist.erase(std::remove(hist.begin(), hist.end(), cmd), hist.end());
        hist.push_back(cmd);
        if (hist.size() > 40) hist.erase(hist.begin());
        String out;
        for (auto &x : hist) out += x + "\n";
        hal::sdWrite("shell_history.txt", out);
        runAndShow(cmd, "Shell");
    }
}

// Scripts: anything executable in <data>/scripts (sh, python, ...).
void appScripts() {
    String dir = hal::path("scripts");
    mkdir(dir.c_str(), 0755);
    if (!hal::exists(dir + "/example.sh")) {
        hal::sdWrite("scripts/example.sh",
                     "#!/bin/sh\n# BenchKit script example: output is shown on screen.\necho \"Uptime: $(uptime)\"\n"
                     "echo; echo I2C buses:; ls /dev/i2c-* 2>/dev/null\necho; echo GPIO chips:; ls /dev/gpiochip* 2>/dev/null\n");
        chmod((dir + "/example.sh").c_str(), 0755);
    }
    while (true) {
        auto files = hal::listDir(dir);
        if (files.empty()) { noHardware("Scripts", A_UTIL, {"Put scripts in " + dir}); return; }
        int s = ui::listSelect("Scripts", A_UTIL, files);
        if (s < 0) return;
        String f = dir + "/" + files[s];
        String cmd = access(f.c_str(), X_OK) == 0 ? "'" + f + "'" : files[s].endsWith(".py") ? "python3 '" + f + "'" : "sh '" + f + "'";
        runAndShow(cmd, files[s].c_str());
    }
}

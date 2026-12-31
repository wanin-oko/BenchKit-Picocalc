// BenchKit Lyra - hardware debugging suite for the ClockworkPi PicoCalc with a
// Luckfox Lyra (RK3506G2). Home screen: category tiles -> tool list -> tool.
#include "apps/apps.h"
#include "pinviz.h"
#include <unistd.h>

using namespace theme;

struct Tool { const char *name; const char *desc; void (*run)(); };
struct Category { const char *name; uint16_t color; char icon; const Tool *tools; int n; };

static const Tool SNIFF[] = {
    {"Logic analyzer", "8-ch, MS/s sampler, triggers, VCD for PulseView", appLogic},
    {"UART sniffer", "Two ports or software decode on pins", appUartSniff},
    {"I2C sniffer", "Passive SDA/SCL decode", appI2cSniff},
    {"SPI sniffer", "Passive MOSI/MISO decode, modes 0-3", appSpiSniff},
    {"1-Wire sniffer", "Reset/presence/bytes + commands", appOneWireSniff},
    {"CAN sniffer", "SocketCAN, listen-only or send", appCanSniff},
    {"IR sniffer", "NEC / RC5 / Sony from LIRC or a TSOP", appIrSniff},
    {"WS2812 decoder", "Addressable LED data stream", appWs2812Sniff},
    {"Pulse / PWM", "Frequency, duty, servo width, trend", appPulse},
};
static const Tool BUS[] = {
    {"Protocol hub", "UART / I2C / SPI master, presets, log", appProtoHub},
    {"UART terminal", "Interactive console, any baud", appUartTerm},
    {"Baud finder", "From bit width or by trying rates", appBaud},
    {"I2C scanner", "Kernel buses + bit-banged header bus", appI2cScan},
    {"I2C registers", "Hex dump, edit, live change highlight", appI2cExplorer},
    {"SPI flash", "JEDEC ID and full chip dump", appSpiFlash},
    {"1-Wire scanner", "w1 devices + DS18B20 temps", appOneWireScan},
    {"Net-UART bridge", "Raw TCP <-> serial over Wi-Fi", appNetBridge},
    {"GPS / NMEA", "Fix, satellites, raw sentences", appGps},
    {"74HC595 tester", "Drive shift register outputs", app595},
    {"USB devices", "Adapters on the Lyra USB host", appUsbDevices},
};
static const Tool MEAS[] = {
    {"Voltmeter", "IIO ADC or ADS1115, ratio, min/max, trend", appVolt},
    {"Ohmmeter", "Divider against a known resistor", appOhm},
    {"Capacitance", "RC charge time, kernel timestamps", appCap},
    {"Continuity", "Beep on contact, contact counter", appCont},
    {"Frequency counter", "Gate 0.1-1 s, up to MHz with mmap", appFreq},
    {"Power meter", "INA219/INA226: V, I, P, mWh, mAh", appPower},
    {"Data logger", "Many sources to CSV with live chart", appLogger},
};
static const Tool SCOPE[] = {
    {"Oscilloscope", "4-lane logic scope, analog ADC scope", appScope},
    {"Header pins", "Modes, pull-ups, outputs, soft PWM", appHeader},
    {"Pin matrix", "Find shorts and jumpers between pins", appPinMatrix},
    {"Pin monitor", "Live levels and kernel edge counts", appPinMon},
    {"GPIO explorer", "Every gpiochip line, owner, add to map", appGpioExplorer},
};
static const Tool SIG[] = {
    {"Signal generator", "HW PWM or soft PWM, freq and duty", appSigGen},
    {"Servo tester", "Pulse width, center, sweep", appServo},
    {"DC motor", "H-bridge speed / direction / brake", appMotor},
    {"Stepper", "STEP/DIR/EN, run, goto, jog", appStepper},
    {"IR transmitter", "NEC codes through LIRC", appIrTx},
};
static const Tool NET[] = {
    {"Wi-Fi scanner", "Networks, channels, security", appWifiScan},
    {"Wi-Fi link", "Signal and throughput graphs", appWifiMon},
    {"BLE scanner", "Advertisements, RSSI, names, data", appBle},
    {"LAN scanner", "Hosts, MACs and open ports", appLanScan},
    {"Ping", "Latency graph and packet loss", appPing},
    {"Web remote", "Mirror screen + keys in a browser", appWebRemote},
};
static const Tool UTIL[] = {
    {"Bench calculator", "LED, divider, RC, 555, E96, LC, dB", appCalc},
    {"Files", "Logs, captures, screenshots", appFiles},
    {"Pinout", "PicoCalc header with Lyra GPIOs", appPinout},
    {"Shell", "Run commands, see output", appShell},
    {"Scripts", "Run your own scripts from the SD", appScripts},
};
// ---- power: menu on the power button, home Esc and System > Power
static void shutdownScreen(const char *what) {
    canvas.fillSprite(BG);
    ui::centered(118, what, TEXT, 2);
    ui::centered(148, "Saving and stopping services...", MUTED, 1);
    ui::centered(176, "If this screen stays for more than", DIM, 1);
    ui::centered(188, "~30 s, hold the power button to cut power.", DIM, 1);
    hal::flush();
}
static void appPowerMenu() {
    static bool busy = false;
    if (busy) return;
    busy = true;
    int s = ui::listSelect("Power", A_SYS, {"Power off", "Reboot", "Screen off  (any key wakes)", "Exit to console", "Cancel"}, 0);
    busy = false;
    if (s == 0 || s == 1) {
        if (!ui::confirm(s == 0 ? "Power off the PicoCalc?" : "Reboot the PicoCalc?", ERR)) return;
        shutdownScreen(s == 0 ? "Powering off" : "Rebooting");
        hal::releasePins();
#ifndef _WIN32
        sync(); // flush the SD card before systemd takes over
#endif
        hal::run(s == 0 ? "systemctl poweroff 2>&1" : "systemctl reboot 2>&1", 512);
        // systemd now stops this service with SIGTERM; keep the message up until then
        uint32_t t0 = millis();
        while (!hal::stopSignalled() && millis() - t0 < 20000) delay(100);
        if (!hal::stopSignalled()) ui::toast("shutdown request failed", ERR, 1500);
    } else if (s == 2) {
        uint8_t b = hal::brightness();
        hal::setBrightness(0);
        while (!hal::waitKey(0)) {}
        hal::setBrightness(b ? b : 60);
    } else if (s == 3) {
        if (ui::confirm("Exit BenchKit to the console?")) hal::requestQuit();
    }
}
static const Tool SYS[] = {
    {"Settings", "Brightness, keyboard light, sound", appSettings},
    {"System info", "SoC, memory, storage, battery, net", appSysInfo},
    {"CPU monitor", "Per-core load and top processes", appTop},
    {"Power", "Power off, reboot, screen off, exit", appPowerMenu},
};

#define CAT(n, c, i, t) {n, c, i, t, (int)(sizeof(t) / sizeof(Tool))}
static const Category CATS[] = {
    CAT("Sniffers", A_SNIFF, 'S', SNIFF), CAT("Bus tools", A_BUS, 'B', BUS),
    CAT("Measure", A_MEAS, 'M', MEAS),    CAT("Scope/IO", A_SCOPE, 'O', SCOPE),
    CAT("Signals", A_SIG, 'G', SIG),      CAT("Network", A_WIRE, 'W', NET),
    CAT("Utilities", A_UTIL, 'U', UTIL),  CAT("System", A_SYS, 'Y', SYS),
};
static const int NCAT = sizeof(CATS) / sizeof(Category);

static void icon(char id, int cx, int cy, uint16_t c, uint16_t bg) {
    switch (id) {
        case 'S':
            canvas.drawLine(cx - 14, cy + 3, cx - 9, cy + 3, c); canvas.drawLine(cx - 9, cy + 3, cx - 9, cy - 7, c);
            canvas.drawLine(cx - 9, cy - 7, cx - 3, cy - 7, c); canvas.drawLine(cx - 3, cy - 7, cx - 3, cy + 3, c);
            canvas.drawLine(cx - 3, cy + 3, cx + 2, cy + 3, c);
            canvas.drawCircle(cx + 7, cy - 1, 6, c); canvas.drawLine(cx + 11, cy + 4, cx + 15, cy + 9, c);
            break;
        case 'B':
            for (int i = -1; i <= 1; i++) {
                canvas.drawFastHLine(cx - 14, cy + i * 7, 28, c);
                canvas.fillCircle(cx - 14, cy + i * 7, 2, c); canvas.fillCircle(cx + 14, cy + i * 7, 2, c);
            }
            canvas.drawFastVLine(cx, cy - 10, 20, c);
            break;
        case 'M':
            canvas.drawCircle(cx, cy + 5, 13, c); canvas.fillRect(cx - 14, cy + 6, 29, 14, bg);
            canvas.drawLine(cx, cy + 5, cx + 7, cy - 5, c); canvas.fillCircle(cx, cy + 5, 2, c);
            break;
        case 'O':
            canvas.drawRoundRect(cx - 15, cy - 10, 30, 21, 3, c);
            for (int x = -12; x < 12; x++) canvas.drawPixel(cx + x, cy - (int)(6 * sinf(x * 0.28f)), c);
            break;
        case 'G':
            for (int i = 0; i < 4; i++) {
                int x = cx - 14 + i * 7;
                int y1 = (i & 1) ? cy - 6 : cy + 6, y2 = (i & 1) ? cy + 6 : cy - 6;
                canvas.drawFastHLine(x, y1, 7, c);
                canvas.drawFastVLine(x + 7, std::min(y1, y2), 13, c);
            }
            break;
        case 'W':
            for (int r = 6; r <= 15; r += 4) canvas.drawCircle(cx, cy + 7, r, c);
            canvas.fillRect(cx - 16, cy + 8, 33, 10, bg);
            canvas.fillTriangle(cx - 17, cy + 7, cx - 17, cy - 12, cx - 2, cy + 7, bg);
            canvas.fillTriangle(cx + 17, cy + 7, cx + 17, cy - 12, cx + 2, cy + 7, bg);
            canvas.fillCircle(cx, cy + 7, 2, c);
            break;
        case 'U':
            canvas.drawRoundRect(cx - 9, cy - 11, 18, 22, 2, c); canvas.drawRect(cx - 6, cy - 8, 12, 5, c);
            for (int r = 0; r < 2; r++) for (int q = 0; q < 3; q++) canvas.fillRect(cx - 6 + q * 5, cy + r * 5, 2, 2, c);
            break;
        case 'Y':
            canvas.drawCircle(cx, cy, 8, c); canvas.drawCircle(cx, cy, 3, c);
            for (int a = 0; a < 8; a++) { float t = a * PI / 4; canvas.fillCircle(cx + (int)(11 * cosf(t)), cy + (int)(11 * sinf(t)), 2, c); }
            break;
    }
}

static void splash() {
    canvas.fillSprite(BG);
    for (int i = 0; i < 8; i++) canvas.fillRoundRect(64 + i * 24, 110, 18, 7, 3, CATS[i].color);
    ui::centered(130, "BenchKit", TEXT, 3);
    ui::centered(162, "Hardware debugger  v" BENCHKIT_VERSION, MUTED, 1);
    ui::centered(176, "PicoCalc + Luckfox Lyra", MUTED, 1);
    hal::flush();
    delay(700);
}

static void runTool(const Tool &t) {
    hal::releasePins();
    t.run();
    hal::releasePins();
    i2c::close();
    spi::close();
}

static void categoryMenu(const Category &c) {
    static int lastSel[NCAT] = {0};
    int ci = &c - CATS;
    int sel = lastSel[ci], top = 0;
    const int rowH = 30, rows = (ui::BODY_H - 30) / rowH;
    while (true) {
        if (sel < top) top = sel;
        if (sel >= top + rows) top = sel - rows + 1;
        ui::frame(c.name, c.color, "enter:open  up/dn:move  1-9:jump  esc:home");
        for (int i = 0; i < rows && top + i < c.n; i++) {
            const Tool &t = c.tools[top + i];
            int y = ui::BODY_Y + i * rowH;
            bool s = top + i == sel;
            if (s) {
                canvas.fillRoundRect(4, y, ui::W - 8, rowH - 3, 6, SURFACE2);
                canvas.fillRoundRect(4, y + 7, 3, rowH - 17, 1, c.color);
            }
            ui::textAt(14, y + 6, t.name, s ? TEXT : MUTED, 2);
            ui::textAt(ui::W - 26, y + 9, top + i < 9 ? String(top + i + 1) : String(""), DIM, 1);
        }
        int dy = ui::BODY_Y + ui::BODY_H - 24;
        canvas.fillRect(0, dy, ui::W, 1, BORDER);
        ui::textAt(8, dy + 8, c.tools[sel].desc, c.color, 1);
        ui::textAt(ui::W - 40, dy + 8, String(sel + 1) + "/" + String(c.n), DIM, 1);
        hal::flush();
        Key k = hal::waitKey();
        if (k.code == K_UP) sel = (sel + c.n - 1) % c.n;
        else if (k.code == K_DOWN) sel = (sel + 1) % c.n;
        else if (k.code == K_ENTER || k.code == K_RIGHT) { lastSel[ci] = sel; runTool(c.tools[sel]); }
        else if (k.ch >= '1' && k.ch <= '9' && k.ch - '1' < c.n) { sel = k.ch - '1'; lastSel[ci] = sel; runTool(c.tools[sel]); }
        else if (ui::isBack(k) || k.code == K_LEFT) { lastSel[ci] = sel; return; }
        if (hal::quitRequested()) return;
    }
}

// Home-screen pin sampler: holds every probe pin as a plain input while the
// home screen is up (no pulls, no driving), released before any tool opens.
static pinviz::History homeHist;
static std::vector<pinviz::Kind> homeKinds;
static std::vector<bool> homeLv;
static bool homePinsHeld = false;
static void homePinsOpen() {
    int n = std::min(pins::count(), 32);
    homeKinds.assign(n, pinviz::OFF);
    homeLv.assign(n, false);
    for (int i = 0; i < n; i++) homeKinds[i] = gpio::setMode(i, gpio::IN) ? pinviz::IN : pinviz::OFF;
    homePinsHeld = true;
}
static void homePinsClose() {
    if (!homePinsHeld) return;
    gpio::releaseAll();
    homePinsHeld = false;
}
static void homePinsSample() {
    uint32_t m = 0;
    for (size_t i = 0; i < homeKinds.size(); i++) {
        bool v = homeKinds[i] != pinviz::OFF && gpio::read(i);
        homeLv[i] = v;
        if (v) m |= 1u << i;
    }
    homeHist.push(m);
}

static void homeScreen() {
    int sel = 0;
    uint32_t lastStatus = 0;
    String ip;
    homePinsOpen();
    while (!hal::quitRequested()) {
        const int cols = 3, tw = 72, th = 66, gx = 4, gy = ui::BODY_Y + 2, side = gx + cols * (tw + 3) + 1;
        homePinsSample();
        if (!lastStatus || millis() - lastStatus > 2000) { ip = hal::ipAddress(); lastStatus = millis(); }
        ui::frame("BenchKit", CATS[sel].color, "enter:open  arrows:move  1-8:jump  esc:power");
        for (int i = 0; i < NCAT; i++) {
            int x = gx + (i % cols) * (tw + 3), y = gy + (i / cols) * (th + 3);
            bool s = i == sel;
            canvas.fillRoundRect(x, y, tw, th, 8, SURFACE);
            canvas.drawRoundRect(x, y, tw, th, 8, s ? CATS[i].color : BORDER);
            if (s) canvas.drawRoundRect(x + 1, y + 1, tw - 2, th - 2, 7, CATS[i].color);
            icon(CATS[i].icon, x + tw / 2, y + 20, s ? CATS[i].color : MUTED, SURFACE);
            setFontN(1);
            canvas.setTextDatum(TC_DATUM);
            canvas.setTextColor(s ? TEXT : MUTED);
            canvas.drawString(CATS[i].name, x + tw / 2, y + 43);
            canvas.setTextColor(DIM);
            canvas.drawString(String(CATS[i].n) + " tools", x + tw / 2, y + 54);
            canvas.setTextDatum(TL_DATUM);
        }
        // status card under the tiles
        int py = gy + 3 * (th + 3);
        int pw = side - 4 - gx;
        ui::card(gx, py, pw, ui::BODY_Y + ui::BODY_H - py, BORDER);
        int y = py + 7;
        int bp = hal::batteryPercent();
        ui::kv(gx + 7, y, 100, "IP", ip.isEmpty() ? String("offline") : ip, ip.isEmpty() ? DIM : A_WIRE);
        ui::kv(gx + 116, y, 98, "Bat", bp < 0 ? String("?") : String(bp) + "%" + (hal::charging() ? "+" : ""));
        y += 13;
        float t = hal::cpuTempC();
        ui::kv(gx + 7, y, 100, "SoC", std::isnan(t) ? String("-") : String(t, 0) + " C");
        ui::kv(gx + 116, y, 98, "Pins", String(pins::count()));
        y += 13;
        ui::kv(gx + 7, y, pw - 14, "Sampler", gpio::fastAvailable() ? String("mmap fast") : String("chardev"), gpio::fastAvailable() ? GOOD : WARN);
        y += 13;
        ui::kv(gx + 7, y, pw - 14, "Web", web::running() ? ip + ":" + String(web::port()) : String("off"), web::running() ? GOOD : DIM);
        // live pin panel on the right
        pinviz::sidePanel(side, gy, ui::W - side - 4, ui::BODY_Y + ui::BODY_H - gy, homeHist, homeKinds, homeLv);
        hal::flush();
        Key k = hal::waitKey(60);
        if (!k) continue;
        auto open = [&](int c) { homePinsClose(); categoryMenu(CATS[c]); homeHist.clear(); homePinsOpen(); };
        if (k.code == K_RIGHT) sel = (sel + 1) % NCAT;
        else if (k.code == K_LEFT) sel = (sel + NCAT - 1) % NCAT;
        else if (k.code == K_DOWN) sel = sel + cols < NCAT ? sel + cols : sel % cols;
        else if (k.code == K_UP) sel = sel - cols >= 0 ? sel - cols : (sel + 2 * cols < NCAT ? sel + 2 * cols : sel + cols);
        else if (k.ch >= '1' && k.ch <= '8') { sel = k.ch - '1'; open(sel); }
        else if (k.code == K_ENTER) open(sel);
        else if (ui::isBack(k)) appPowerMenu();
    }
    homePinsClose();
}
static void usage() {
    printf("BenchKit Lyra %s - hardware debugger for PicoCalc + Luckfox Lyra\n\n"
           "  benchkit [--fb /dev/fbN] [--tty] [--no-vt] [--web]\n"
           "  benchkit --list-pins     show the pin map and how each pin resolved\n"
           "  benchkit --version\n\n"
           "  --tty    read keys from the terminal (for SSH sessions)\n"
           "  --no-vt  do not switch the console to graphics mode\n"
           "  --web    start the web remote on port 8080\n"
           "Data folder: $BENCHKIT_DIR or ~/benchkit\n",
           BENCHKIT_VERSION);
}

int main(int argc, char **argv) {
    bool startWeb = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(); return 0; }
        if (!strcmp(argv[i], "--version")) { printf("%s\n", BENCHKIT_VERSION); return 0; }
        if (!strcmp(argv[i], "--web")) startWeb = true;
        if (!strcmp(argv[i], "--list-pins")) {
            hal::initDataDir();
            pins::load();
            for (auto &p : pins::all())
                printf("%-6s %-9s line %-3d -> %s  %s\n", p.label.c_str(), p.bank.c_str(), p.line,
                       p.chip >= 0 ? ("/dev/gpiochip" + String(p.chip)).c_str() : "UNRESOLVED", p.note.c_str());
            printf("fast sampler: %s\n", gpio::fastInfo().c_str());
            return 0;
        }
    }
    if (!hal::begin(argc, argv)) {
        fprintf(stderr, "benchkit: cannot open the framebuffer (try --fb /dev/fb1, or run as root)\n");
        hal::end();
        return 1;
    }
    pins::load();
    hal::setPowerHandler(appPowerMenu);
    if (startWeb || hal::setting("web", "0") == "1") web::start(8080);
    splash();
    homeScreen();
    if (hal::stopSignalled()) shutdownScreen("Shutting down"); // systemd is stopping us: never leave a stale UI
    web::stop();
    hal::end();
    return 0;
}

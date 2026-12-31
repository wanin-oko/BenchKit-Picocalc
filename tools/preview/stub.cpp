// Desktop preview harness: renders BenchKit screens to BMP files without the
// PicoCalc. Only the UI layers are real; hardware calls are stubbed. Each
// hal::flush() writes preview/NN.bmp; keys come from a scripted list.
#include "../../src/apps/apps.h"
#include <deque>
#include <vector>

static std::deque<Key> script;
static int frameNo = 0;
static String outDir = "preview_out";

namespace hal {
static String dd = "preview_out";
void initDataDir() {}
bool begin(int, char **) { canvas.create(320, 320); return true; }
void end() {}
static bool savedFinal = false;
void flush();
std::vector<uint8_t> frameBMP();
Key poll() { if (script.empty()) { if (!savedFinal) { savedFinal = true; auto b = frameBMP(); FILE *f = fopen("preview_out/final.bmp", "wb"); if (f) { fwrite(b.data(), 1, b.size(), f); fclose(f); } } Key k; k.code = K_BACK; return k; } Key k = script.front(); script.pop_front(); return k; }
Key waitKey(uint32_t) { return poll(); }
bool quitRequested() { return script.empty(); }
std::vector<uint8_t> frameBMP() {
    int W = 320, H = 320, row = W * 3;
    uint32_t size = 54 + row * H;
    std::vector<uint8_t> b(size, 0);
    auto le32 = [&](int o, uint32_t v) { for (int i = 0; i < 4; i++) b[o + i] = v >> (8 * i); };
    b[0] = 'B'; b[1] = 'M'; le32(2, size); le32(10, 54); le32(14, 40); le32(18, W); le32(22, (uint32_t)-H);
    b[26] = 1; b[28] = 24;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint16_t c = canvas.px[y * W + x];
            uint8_t *p = &b[54 + y * row + x * 3];
            p[0] = (c & 31) << 3; p[1] = ((c >> 5) & 63) << 2; p[2] = (c >> 11) << 3;
        }
    return b;
}
void flush() {
    auto b = frameBMP();
    char n[64];
    snprintf(n, sizeof n, "%s/%02d.bmp", outDir.c_str(), frameNo++);
    FILE *f = fopen(n, "wb");
    if (f) { fwrite(b.data(), 1, b.size(), f); fclose(f); }
}
void setBrightness(uint8_t) {}
uint8_t brightness() { return 80; }
void setKbdBacklight(uint8_t) {}
uint8_t kbdBacklight() { return 50; }
int batteryPercent() { return 72; }
float batteryVolts() { return 3.98f; }
bool charging() { return false; }
float cpuTempC() { return 47.5f; }
void beep(uint16_t, uint16_t) {}
void setSound(bool) {}
bool sound() { return true; }
void setVolume(int) {}
uint8_t volume() { return 60; }
const String &dataDir() { return dd; }
String path(const String &r) { return dd + "/" + r; }
bool sdReady() { return true; }
bool sdAppend(const char *, const String &) { return true; }
bool sdWrite(const char *, const String &) { return true; }
String sdRead(const char *, size_t) { return ""; }
bool sdRemove(const char *) { return true; }
String readFile(const String &, size_t) { return ""; }
bool writeFile(const String &, const String &) { return true; }
std::vector<String> listDir(const String &, const char *) { return {}; }
bool exists(const String &) { return false; }
String run(const String &, size_t) { return ""; }
String setting(const char *, const String &d) { return d; }
void setSetting(const char *, const String &) {}
String screenshot() { return ""; }
String ipAddress() { return "192.168.7.2"; } // Calculinux USB gadget address
void injectKey(const Key &) {}
void releasePins() {}
void requestQuit() {}
bool stopSignalled() { return false; }
void setPowerHandler(void (*)()) {}
} // namespace hal

namespace pins {
static std::vector<PinDef> P = {{"GP2", "gpio0", 12, "J703-2 RM_IO12, keep floating at power-on", 0}, {"GP3", "gpio0", 13, "J703-3", 0},
                                {"GP4", "gpio0", 0, "J703-4", 0}, {"GP5", "gpio0", 1, "J703-5", 0}, {"GP21", "gpio1", 11, "J703-6", 1}, {"GP28", "gpio1", 9, "J703-7", 1}};
void load() {}
const std::vector<PinDef> &all() { return P; }
int count() { return P.size(); }
const PinDef &at(int i) { return P[i]; }
String name(int i) { return i < 0 || i >= count() ? String("--") : P[i].label; }
int next(int c, int d, bool, const std::vector<int> &) { return (c + d + count()) % count(); }
} // namespace pins
namespace gpio {
bool fastAvailable() { return true; }
String fastInfo() { return "mmap GPIO @FF940000 ext+70"; }
static int modes[32], outv[32];
bool setMode(int p, Mode m, int init) { modes[p] = m; outv[p] = init; return true; }
Mode mode(int p) { return (Mode)modes[p]; }
void write(int p, bool v) { outv[p] = v; }
void release(int) {}
void releaseAll() {}
bool read(int p) {
    // no hardware on the desktop: inputs read LOW, outputs read back what was driven
    if (modes[p] == OUT || modes[p] == OUT_OD) return outv[p];
    return false;
}
}
namespace pwm { bool softStart(int, double, double) { return true; } void softUpdate(double, double) {} void softStop() {} }
void noHardware(const char *, uint16_t, const std::vector<String> &) {}
bool assignPins(const char *, uint16_t, const char *const *, int *p, int n, bool) {
#ifdef PREVIEW_ONE_LANE
    for (int i = 1; i < n; i++) p[i] = -1;
#endif
    return true;
}
namespace cap {
std::vector<Ev> buf; size_t count = 0; bool overflow = false, aborted = false; double sampleRate = 0; std::vector<int> chPins;
size_t capture(const std::vector<int> &, const Opts &) { return 0; } // no hardware: nothing captured
size_t capture(const std::vector<int> &, uint32_t, uint32_t, uint32_t) { return 0; }
String engineInfo() { return "no hardware (desktop preview)"; }
String exportVCD(const std::vector<String> &) { return ""; }
PulseStats pulseStats(int) { return PulseStats(); }
}
namespace adc { std::vector<Chan> channels() { return {}; } String label(const Chan &) { return ""; } double sampleBlock(const Chan &, std::vector<float> &o, size_t n, uint32_t) { o.assign(n, 0); return 0; } }
namespace i2c { void close() {} }
namespace spi { void close() {} }
namespace web { bool start(int) { return true; } void stop() {} bool running() { return false; } int port() { return 8080; } }

// sample tool screen used for every stubbed app: exercises the widgets
static void demo() {
    using namespace theme;
    std::vector<float> h;
    for (int i = 0; i < 150; i++) h.push_back(1.65f + 1.2f * sinf(i * 0.12f) + 0.1f * sinf(i * 1.3f));
    ui::frame("Voltmeter", A_MEAS, "r:ratio  z:reset  spc:hold  esc:back");
    ui::textAt(6, ui::BODY_Y, "ADS1115 0x48 A0  x2.000", MUTED, 1);
    ui::bigValue(6, ui::BODY_Y + 14, ui::W - 12, "Voltage", "3.3021 V", A_MEAS);
    int y = ui::BODY_Y + 74;
    ui::card(6, y, ui::W - 12, 42);
    ui::kv(14, y + 8, 140, "min", "0.4521"); ui::kv(166, y + 8, 140, "max", "2.8542");
    ui::kv(14, y + 22, 140, "avg", "1.6502"); ui::kv(166, y + 22, 140, "p-p", "2.4021");
    ui::graph(6, y + 50, ui::W - 12, ui::BODY_H - 126, h, 0, 0, A_MEAS);
    hal::flush();
    ui::LogView log;
    const char *L[] = {"S 68W+ 75+ Sr 68R+ 71- P", "S 3CW+ 00+ AF+ P", "S 76W+ D0+ Sr 76R+ 60- P", "S 50W- P"};
    for (int i = 0; i < 24; i++) log.add(L[i % 4], i % 4 == 3 ? WARN : A_SNIFF);
    ui::frame("I2C sniffer", A_SNIFF, "spc:pause  l:log  c:clear  v:vcd  F1:help  esc:back");
    ui::textAt(6, ui::BODY_Y, "burst 24  mmap, 4.8 MS/s, 412 edges", MUTED, 1);
    ui::pill(ui::W - 44, ui::BODY_Y - 2, "LOG", ERR, TEXT);
    log.draw(6, ui::BODY_Y + 13, ui::W - 12, ui::BODY_H - 14);
    hal::flush();
    ui::toast("saved capture-20261230-231500.vcd", GOOD, 0);
    ui::confirm("Dump whole chip to file?");
}
#define STUB(n) void n() { demo(); }
STUB(appLogic) STUB(appUartSniff) STUB(appI2cSniff) STUB(appSpiSniff) STUB(appOneWireSniff) STUB(appCanSniff) STUB(appIrSniff) STUB(appWs2812Sniff) STUB(appPulse)
STUB(appProtoHub) STUB(appUartTerm) STUB(appBaud) STUB(appI2cScan) STUB(appI2cExplorer) STUB(appSpiFlash) STUB(appOneWireScan) STUB(appNetBridge) STUB(appGps) STUB(app595) STUB(appUsbDevices)
STUB(appVolt) STUB(appOhm) STUB(appCap) STUB(appCont) STUB(appFreq) STUB(appPower) STUB(appLogger)
STUB(appPinMon) STUB(appGpioExplorer)
STUB(appSigGen) STUB(appServo) STUB(appMotor) STUB(appStepper) STUB(appIrTx)
STUB(appLanScan) STUB(appPing) STUB(appWebRemote)
STUB(appCalc) STUB(appFiles) STUB(appPinout) STUB(appShell) STUB(appScripts) STUB(appSettings) STUB(appSysInfo) STUB(appTop)

static Key K(uint8_t c, char ch = 0) { Key k; k.code = c; k.ch = ch; return k; }
int benchkit_main(int argc, char **argv);
int main(int argc, char **argv) {
    // home, move right, open Bus tools, move down twice, open tool, back to home
    script.clear();
#include "script.inc"

    return benchkit_main(argc, argv);
}

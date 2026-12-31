#pragma once
// Hardware layer for the Luckfox Lyra (RK3506G2) inside a ClockworkPi PicoCalc.
// Everything goes through standard Linux interfaces so the same binary runs on
// Calculinux, LyraCalc OS, the Luckfox Buildroot image and the Ubuntu images:
//   display   /dev/fb0 (ili9488 DRM fbdev emulation or fbtft), 320x320
//   keyboard  /dev/input/event* (picocalc_mfd_kbd / picocalc_kbd), grabbed
//   battery   /sys/class/power_supply/*   backlight /sys/class/backlight/*
//   sound     ALSA via aplay (only when the audio mod/driver is present)
#include "core/gfx.h"
#include <vector>

// ---- Keys ----
enum : uint8_t {
    K_NONE = 0,
    K_UP = 0x80, K_DOWN, K_LEFT, K_RIGHT,
    K_ENTER, K_BACK, K_DEL, K_TAB,
    K_HOME, K_END, K_PGUP, K_PGDN,
    K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10,
    K_POWER, // PicoCalc power button (reported by the keyboard MCU)
};
struct Key {
    uint8_t code = K_NONE; // K_* nav code, or the printable char
    char ch = 0;           // printable char (respects shift), 0 if none
    bool fn = false;       // shift held (used for "fast"/scroll variants)
    bool ctrl = false, alt = false;
    explicit operator bool() const { return code != K_NONE; }
    bool is(char c) const { return ch == c; }
};

namespace hal {
bool begin(int argc, char **argv); // false if the display could not be opened
void end();                        // restore console
Key poll();                        // non-blocking
Key waitKey(uint32_t timeoutMs = 0);
void flush(); // push canvas to the panel (only changed rows are written)
bool quitRequested();
void requestQuit();             // leave BenchKit cleanly
bool stopSignalled();           // SIGTERM/SIGINT received (e.g. system shutdown)
void setPowerHandler(void (*fn)()); // called when the power button is pressed

void setBrightness(uint8_t pct);
uint8_t brightness();
void setKbdBacklight(uint8_t pct);
uint8_t kbdBacklight();
int batteryPercent();  // -1 unknown
float batteryVolts();  // 0 unknown
bool charging();
float cpuTempC();      // NAN unknown

void beep(uint16_t freq, uint16_t ms);
void setSound(bool on);
bool sound();
void setVolume(int pct);
uint8_t volume();

// storage: everything lives under dataDir() (default ~/benchkit)
void initDataDir(); // done by begin(); call alone for CLI helpers
const String &dataDir();
String path(const String &rel);
bool sdReady(); // data dir writable
bool sdAppend(const char *rel, const String &text);
bool sdWrite(const char *rel, const String &text);
String sdRead(const char *rel, size_t max = 65536);
bool sdRemove(const char *rel);
String readFile(const String &abs, size_t max = 4096); // raw sysfs helper
bool writeFile(const String &abs, const String &v);
std::vector<String> listDir(const String &abs, const char *prefix = nullptr);
bool exists(const String &abs);
String run(const String &cmd, size_t max = 65536); // popen, stdout+stderr

// settings (key=value file in dataDir)
String setting(const char *k, const String &def = "");
void setSetting(const char *k, const String &v);

String screenshot(); // saves BMP, returns path or ""
String ipAddress();  // first non-loopback IPv4
String wifiInfo();   // "ssid -54dBm" or ""

// remote frame/keys for the web dashboard
void injectKey(const Key &k);
std::vector<uint8_t> frameBMP();
void releasePins(); // all header GPIO back to input
} // namespace hal

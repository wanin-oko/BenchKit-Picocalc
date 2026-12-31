#include "hal.h"
#include <atomic>
#include <csignal>
#include <deque>
#include <dirent.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <map>
#include <mutex>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <termios.h>
#include <thread>
#include <unistd.h>

namespace hal {

// ------------------------------------------------------------------ files
String readFile(const String &p, size_t max) {
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return "";
    std::string s(max, '\0');
    size_t n = fread(&s[0], 1, max, f);
    fclose(f);
    s.resize(n);
    return String(s);
}
bool writeFile(const String &p, const String &v) {
    int fd = open(p.c_str(), O_WRONLY);
    if (fd < 0) return false;
    bool ok = write(fd, v.c_str(), v.length()) == (ssize_t)v.length();
    close(fd);
    return ok;
}
bool exists(const String &p) { return access(p.c_str(), F_OK) == 0; }
std::vector<String> listDir(const String &p, const char *prefix) {
    std::vector<String> out;
    DIR *d = opendir(p.c_str());
    if (!d) return out;
    while (dirent *e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        if (prefix && strncmp(e->d_name, prefix, strlen(prefix))) continue;
        out.push_back(e->d_name);
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const String &a, const String &b) {
        // natural-ish sort: shorter first so event2 < event10
        if (a.length() != b.length()) return a.length() < b.length();
        return a < b;
    });
    return out;
}
String run(const String &cmd, size_t max) {
    String c = cmd + " 2>&1";
    FILE *p = popen(c.c_str(), "r");
    if (!p) return "";
    std::string s;
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, p)) > 0 && s.size() < max) s.append(buf, n);
    pclose(p);
    return String(s);
}

static String gData;
const String &dataDir() { return gData; }
String path(const String &rel) {
    if (rel.startsWith("/")) return rel;
    return gData + "/" + rel;
}
static void mkdirs(const String &p) {
    std::string s = p.str();
    for (size_t i = 1; i <= s.size(); i++)
        if (i == s.size() || s[i] == '/') mkdir(s.substr(0, i).c_str(), 0755);
}
bool sdReady() { return access(gData.c_str(), W_OK) == 0; }
bool sdAppend(const char *rel, const String &t) {
    String p = path(rel);
    mkdirs(p.substring(0, p.lastIndexOf('/')));
    FILE *f = fopen(p.c_str(), "ab");
    if (!f) return false;
    fwrite(t.c_str(), 1, t.length(), f);
    fclose(f);
    return true;
}
bool sdWrite(const char *rel, const String &t) {
    String p = path(rel);
    mkdirs(p.substring(0, p.lastIndexOf('/')));
    FILE *f = fopen(p.c_str(), "wb");
    if (!f) return false;
    fwrite(t.c_str(), 1, t.length(), f);
    fclose(f);
    return true;
}
String sdRead(const char *rel, size_t max) { return readFile(path(rel), max); }
bool sdRemove(const char *rel) { return unlink(path(rel).c_str()) == 0; }

// ------------------------------------------------------------------ settings
static std::map<std::string, std::string> gSet;
static void loadSettings() {
    String s = sdRead("settings.conf");
    int i = 0;
    while (i < s.length()) {
        int e = s.indexOf('\n', i);
        if (e < 0) e = s.length();
        String l = s.substring(i, e);
        int q = l.indexOf('=');
        if (q > 0) gSet[l.substring(0, q).str()] = l.substring(q + 1).str();
        i = e + 1;
    }
}
String setting(const char *k, const String &def) {
    auto it = gSet.find(k);
    return it == gSet.end() ? def : String(it->second);
}
void setSetting(const char *k, const String &v) {
    gSet[k] = v.str();
    String out;
    for (auto &kv : gSet) out += String(kv.first) + "=" + String(kv.second) + "\n";
    sdWrite("settings.conf", out);
}

// ------------------------------------------------------------------ display
static int fbFd = -1, ttyFd = -1;
static uint8_t *fbMem = nullptr;
static size_t fbLen = 0;
static fb_var_screeninfo vinfo;
static fb_fix_screeninfo finfo;
static std::vector<uint16_t> shadow;
static int offX = 0, offY = 0;
static std::mutex frameMx;
static std::vector<uint16_t> lastFrame; // copy for the web dashboard

static bool openFb(const char *dev) {
    fbFd = open(dev, O_RDWR);
    if (fbFd < 0) return false;
    if (ioctl(fbFd, FBIOGET_VSCREENINFO, &vinfo) || ioctl(fbFd, FBIOGET_FSCREENINFO, &finfo)) return false;
    fbLen = (size_t)finfo.line_length * vinfo.yres;
    fbMem = (uint8_t *)mmap(nullptr, fbLen, PROT_READ | PROT_WRITE, MAP_SHARED, fbFd, 0);
    if (fbMem == MAP_FAILED) { fbMem = nullptr; return false; }
    offX = std::max(0, ((int)vinfo.xres - canvas.w) / 2);
    offY = std::max(0, ((int)vinfo.yres - canvas.h) / 2);
    return true;
}

void flush() {
    {
        std::lock_guard<std::mutex> l(frameMx);
        lastFrame = canvas.px;
    }
    if (!fbMem) return;
    int W = std::min<int>(canvas.w, vinfo.xres), H = std::min<int>(canvas.h, vinfo.yres);
    for (int y = 0; y < H; y++) {
        const uint16_t *src = &canvas.px[(size_t)y * canvas.w];
        uint16_t *sh = &shadow[(size_t)y * canvas.w];
        if (!memcmp(src, sh, W * 2)) continue; // row unchanged: skip, saves SPI bandwidth
        memcpy(sh, src, W * 2);
        uint8_t *dst = fbMem + (size_t)(y + offY) * finfo.line_length + offX * (vinfo.bits_per_pixel / 8);
        if (vinfo.bits_per_pixel == 16) memcpy(dst, src, W * 2);
        else if (vinfo.bits_per_pixel == 32) {
            uint32_t *d = (uint32_t *)dst;
            for (int x = 0; x < W; x++) {
                uint16_t c = src[x];
                uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
                d[x] = 0xFF000000u | ((r << 3 | r >> 2) << vinfo.red.offset) | ((g << 2 | g >> 4) << vinfo.green.offset) |
                       ((b << 3 | b >> 2) << vinfo.blue.offset);
            }
        } else if (vinfo.bits_per_pixel == 24) {
            for (int x = 0; x < W; x++) {
                uint16_t c = src[x];
                dst[x * 3 + 0] = (c & 31) << 3; dst[x * 3 + 1] = ((c >> 5) & 63) << 2; dst[x * 3 + 2] = (c >> 11) << 3;
            }
        }
    }
}

std::vector<uint8_t> frameBMP() {
    std::vector<uint16_t> f;
    {
        std::lock_guard<std::mutex> l(frameMx);
        f = lastFrame.empty() ? canvas.px : lastFrame;
    }
    int W = canvas.w, H = canvas.h, row = W * 3;
    uint32_t size = 54 + row * H;
    std::vector<uint8_t> b(size, 0);
    auto le32 = [&](int o, uint32_t v) { for (int i = 0; i < 4; i++) b[o + i] = v >> (8 * i); };
    b[0] = 'B'; b[1] = 'M'; le32(2, size); le32(10, 54); le32(14, 40); le32(18, W); le32(22, (uint32_t)-H);
    b[26] = 1; b[28] = 24; le32(34, row * H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint16_t c = f[(size_t)y * W + x];
            uint8_t *p = &b[54 + y * row + x * 3];
            p[0] = (c & 31) << 3; p[1] = ((c >> 5) & 63) << 2; p[2] = (c >> 11) << 3;
        }
    return b;
}
String screenshot() {
    auto b = frameBMP();
    time_t t = time(nullptr);
    char name[64];
    strftime(name, sizeof name, "screenshots/bk-%Y%m%d-%H%M%S.bmp", localtime(&t));
    String p = path(name);
    mkdirs(p.substring(0, p.lastIndexOf('/')));
    FILE *f = fopen(p.c_str(), "wb");
    if (!f) return "";
    fwrite(b.data(), 1, b.size(), f);
    fclose(f);
    return p;
}

// ------------------------------------------------------------------ input
struct InDev { int fd; String name; };
static std::vector<InDev> inDevs;
static bool shiftL = false, shiftR = false, ctrl = false, alt = false, caps = false;
static uint32_t lastScan = 0;
static bool useTty = false;
static termios ttyOld;
static bool ttyRaw = false;
static std::mutex injMx;
static std::deque<Key> injected;
static std::atomic<bool> quitFlag{false};
bool quitRequested() { return quitFlag; }
void injectKey(const Key &k) { std::lock_guard<std::mutex> l(injMx); injected.push_back(k); }

static void scanInput() {
    lastScan = millis();
    for (auto &n : listDir("/dev/input", "event")) {
        String p = "/dev/input/" + n;
        bool have = false;
        for (auto &d : inDevs) if (d.name == p) have = true;
        if (have) continue;
        int fd = open(p.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        uint8_t bits[KEY_MAX / 8 + 1] = {0};
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits);
        auto has = [&](int k) { return bits[k / 8] & (1 << (k % 8)); };
        // keyboards, plus a standalone power-key device if the board has one: while BenchKit
        // owns the screen it handles the power button itself (power menu, clean shutdown)
        if (!(has(KEY_ENTER) && has(KEY_A)) && !has(KEY_POWER)) { close(fd); continue; }
        ioctl(fd, EVIOCGRAB, 1); // keep keys away from the console underneath
        inDevs.push_back({fd, p});
    }
}

static const char *LOWER = "\0\0" "1234567890-=\0\0" "qwertyuiop[]\0\0" "asdfghjkl;'`\0\\" "zxcvbnm,./";
static const char *UPPER = "\0\0" "!@#$%^&*()_+\0\0" "QWERTYUIOP{}\0\0" "ASDFGHJKL:\"~\0|" "ZXCVBNM<>?";

static Key translate(int code) {
    Key k;
    bool sh = shiftL || shiftR;
    k.fn = sh; k.ctrl = ctrl; k.alt = alt;
    switch (code) {
        case KEY_UP: k.code = K_UP; return k;
        case KEY_DOWN: k.code = K_DOWN; return k;
        case KEY_LEFT: k.code = K_LEFT; return k;
        case KEY_RIGHT: k.code = K_RIGHT; return k;
        case KEY_ENTER: case KEY_KPENTER: k.code = K_ENTER; return k;
        case KEY_ESC: k.code = K_BACK; return k;
        case KEY_POWER: k.code = K_POWER; return k;
        case KEY_BACKSPACE: case KEY_DELETE: k.code = K_DEL; return k;
        case KEY_TAB: k.code = K_TAB; return k;
        case KEY_HOME: k.code = K_HOME; return k;
        case KEY_END: k.code = K_END; return k;
        case KEY_PAGEUP: k.code = K_PGUP; return k;
        case KEY_PAGEDOWN: k.code = K_PGDN; return k;
        case KEY_SPACE: k.code = k.ch = ' '; return k;
    }
    if (code >= KEY_F1 && code <= KEY_F10) { k.code = K_F1 + (code - KEY_F1); return k; }
    if (code > 0 && code <= KEY_SLASH) {
        char c = (sh ? UPPER : LOWER)[code];
        if (c && caps && isalpha((unsigned char)c)) c = sh ? tolower(c) : toupper(c);
        if (c) { k.code = (uint8_t)c; k.ch = c; }
    }
    return k;
}

static Key readTty() {
    unsigned char c;
    if (read(0, &c, 1) != 1) return Key();
    Key k;
    if (c == 27) {
        unsigned char s[4] = {0};
        usleep(2000);
        if (read(0, s, 1) != 1) { k.code = K_BACK; return k; }
        if (s[0] == '[' || s[0] == 'O') {
            read(0, s + 1, 1);
            switch (s[1]) {
                case 'A': k.code = K_UP; return k;
                case 'B': k.code = K_DOWN; return k;
                case 'C': k.code = K_RIGHT; return k;
                case 'D': k.code = K_LEFT; return k;
                case 'H': k.code = K_HOME; return k;
                case 'F': k.code = K_END; return k;
                case 'P': k.code = K_F1; return k;
                case '5': read(0, s + 2, 1); k.code = K_PGUP; return k;
                case '6': read(0, s + 2, 1); k.code = K_PGDN; return k;
                case '3': read(0, s + 2, 1); k.code = K_DEL; return k;
            }
        }
        return Key();
    }
    if (c == '\r' || c == '\n') k.code = K_ENTER;
    else if (c == 127 || c == 8) k.code = K_DEL;
    else if (c == '\t') k.code = K_TAB;
    else if (c < 32) { k.ctrl = true; k.code = k.ch = 'a' + c - 1; }
    else { k.code = c; k.ch = (char)c; }
    return k;
}

static Key globalKeys(Key k);

Key poll() {
    if (quitFlag) { Key k; k.code = K_BACK; return k; }
    {
        std::lock_guard<std::mutex> l(injMx);
        if (!injected.empty()) { Key k = injected.front(); injected.pop_front(); return globalKeys(k); }
    }
    if (useTty) return globalKeys(readTty());
    if (millis() - lastScan > 3000) scanInput(); // hot-plugged USB/BT keyboards
    for (size_t i = 0; i < inDevs.size(); i++) {
        input_event ev;
        while (true) {
            ssize_t n = read(inDevs[i].fd, &ev, sizeof ev);
            if (n != sizeof ev) {
                if (n < 0 && errno != EAGAIN) { close(inDevs[i].fd); inDevs.erase(inDevs.begin() + i); i--; }
                break;
            }
            if (ev.type != EV_KEY) continue;
            bool down = ev.value != 0;
            switch (ev.code) {
                case KEY_LEFTSHIFT: shiftL = down; continue;
                case KEY_RIGHTSHIFT: shiftR = down; continue;
                case KEY_LEFTCTRL: case KEY_RIGHTCTRL: ctrl = down; continue;
                case KEY_LEFTALT: case KEY_RIGHTALT: alt = down; continue;
                case KEY_CAPSLOCK: if (ev.value == 1) caps = !caps; continue;
            }
            if (ev.code == KEY_POWER && ev.value == 2) continue; // holding power: one event only
            if (!down) continue; // press (1) and auto-repeat (2)
            Key k = translate(ev.code);
            if (k) return globalKeys(k);
        }
    }
    return Key();
}

Key waitKey(uint32_t timeoutMs) {
    uint32_t t0 = millis();
    while (true) {
        Key k = poll();
        if (k) return k;
        if (timeoutMs && millis() - t0 >= timeoutMs) return Key();
        usleep(8000);
    }
}

// ------------------------------------------------------------------ power, backlight
static String batDir, blDir, kbdDir;
static void findPower() {
    for (auto &n : listDir("/sys/class/power_supply")) {
        String d = "/sys/class/power_supply/" + n;
        String t = readFile(d + "/type", 64);
        if (t.startsWith("Battery")) { batDir = d; break; }
    }
    auto bl = listDir("/sys/class/backlight");
    for (auto &n : bl) {
        String l = n; l.toLowerCase();
        if (l.indexOf("kbd") >= 0 || l.indexOf("key") >= 0) { if (kbdDir.isEmpty()) kbdDir = "/sys/class/backlight/" + n; }
        else if (blDir.isEmpty()) blDir = "/sys/class/backlight/" + n;
    }
    if (kbdDir.isEmpty())
        for (auto &n : listDir("/sys/class/leds")) {
            String l = n; l.toLowerCase();
            if (l.indexOf("kbd") >= 0 || l.indexOf("keyboard") >= 0) { kbdDir = "/sys/class/leds/" + n; break; }
        }
}
// On the PicoCalc the battery gauge sits behind the keyboard MCU's I2C link, so every
// sysfs read competes with keypresses. Poll it in the background and serve cached values.
static std::atomic<int> cBatPct{-1};
static std::atomic<float> cBatV{0.0f}, cTemp{NAN};
static std::atomic<bool> cCharging{false}, powerThread{false};
static void powerPoll() {
    uint32_t n = 0;
    while (true) {
        if (!batDir.isEmpty() && n % 5 == 0) {
            String s = readFile(batDir + "/capacity", 16);
            cBatPct = s.isEmpty() ? -1 : constrain((int)s.toInt(), 0, 100);
            s = readFile(batDir + "/voltage_now", 32);
            cBatV = s.isEmpty() ? 0.0f : s.toFloat() / 1e6f;
            cCharging = readFile(batDir + "/status", 32).startsWith("Charging");
        }
        String t = readFile("/sys/class/thermal/thermal_zone0/temp", 32);
        cTemp = t.isEmpty() ? NAN : t.toFloat() / 1000.0f;
        n++;
        sleep(1);
    }
}
static void startPowerPoll() {
    if (powerThread.exchange(true)) return;
    std::thread(powerPoll).detach();
}
int batteryPercent() { return cBatPct; }
float batteryVolts() { return cBatV; }
bool charging() { return cCharging; }
float cpuTempC() { return cTemp; }
static uint8_t gBright = 80, gKbd = 50, gVol = 60;
static bool gSound = true;
static void applyLevel(const String &dir, uint8_t pct) {
    if (dir.isEmpty()) return;
    String mx = readFile(dir + "/max_brightness", 32);
    int m = mx.isEmpty() ? 255 : (int)mx.toInt();
    writeFile(dir + "/brightness", String((int)lroundf(m * pct / 100.0f)));
}
void setBrightness(uint8_t p) { gBright = constrain((int)p, 5, 100); applyLevel(blDir, gBright); setSetting("brightness", String((int)gBright)); }
uint8_t brightness() { return gBright; }
void setKbdBacklight(uint8_t p) { gKbd = constrain((int)p, 0, 100); applyLevel(kbdDir, gKbd); setSetting("kbd_backlight", String((int)gKbd)); }
uint8_t kbdBacklight() { return gKbd; }

// ------------------------------------------------------------------ sound
static bool haveAplay = false;
void setSound(bool on) { gSound = on; setSetting("sound", on ? "1" : "0"); }
bool sound() { return gSound; }
void setVolume(int p) { gVol = constrain(p, 0, 100); setSetting("volume", String((int)gVol)); }
uint8_t volume() { return gVol; }
void beep(uint16_t freq, uint16_t ms) {
    static std::atomic<bool> busy{false};
    if (!gSound || !gVol || !haveAplay) return;
    if (busy.exchange(true)) return; // one beep at a time; drop clicks during key repeat
    std::thread([freq, ms]() {
        struct Done { ~Done() { busy = false; } } done;
        const int rate = 16000, n = rate * ms / 1000;
        std::vector<int16_t> s(n);
        float amp = 9000.0f * gVol / 100.0f;
        for (int i = 0; i < n; i++) {
            float env = std::min(1.0f, std::min(i, n - i) / 80.0f); // tiny fade, no clicks
            s[i] = (int16_t)(amp * env * sinf(2 * PI * freq * i / rate));
        }
        FILE *p = popen("aplay -q -t raw -f S16_LE -r 16000 -c 1 - 2>/dev/null", "w");
        if (!p) return;
        fwrite(s.data(), 2, n, p);
        pclose(p);
    }).detach();
}

// ------------------------------------------------------------------ network
String ipAddress() {
    ifaddrs *ifa = nullptr;
    String r;
    if (getifaddrs(&ifa)) return r;
    for (ifaddrs *i = ifa; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
        if (!strcmp(i->ifa_name, "lo")) continue;
        char b[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &((sockaddr_in *)i->ifa_addr)->sin_addr, b, sizeof b);
        r = b;
        break;
    }
    freeifaddrs(ifa);
    return r;
}
String wifiInfo() {
    static uint32_t t = 0;
    static String cache;
    if (t && millis() - t < 5000) return cache;
    t = millis();
    cache = "";
    String w = readFile("/proc/net/wireless", 2048);
    int l = w.indexOf('\n', w.indexOf('\n') + 1);
    if (l < 0 || l + 1 >= w.length()) return cache;
    String line = w.substring(l + 1);
    line.trim();
    int c = line.indexOf(':');
    if (c < 0) return cache;
    String ifn = line.substring(0, c);
    // fields: status link level noise
    String rest = line.substring(c + 1);
    rest.trim();
    float f[3] = {0};
    sscanf(rest.c_str(), "%*s %f %f %f", &f[0], &f[1], &f[2]);
    cache = ifn + " " + String((int)f[1]) + "dBm";
    return cache;
}

// ------------------------------------------------------------------ global hotkeys
static void (*powerHandler)() = nullptr;
static bool inPower = false;
void setPowerHandler(void (*fn)()) { powerHandler = fn; }
static Key globalKeys(Key k) {
    if (!k) return k;
    if (k.code == K_POWER && powerHandler && !inPower) {
        inPower = true;
        powerHandler();
        inPower = false;
        return Key();
    }
    if (k.code == K_F5) { // screenshot from any screen
        String p = screenshot();
        beep(p.isEmpty() ? 400 : 2200, 40);
        return Key();
    }
    if (k.ctrl && (k.ch == '-' || k.ch == '=' || k.ch == '_' || k.ch == '+')) {
        setVolume(volume() + ((k.ch == '-' || k.ch == '_') ? -10 : 10));
        beep(1500, 40);
        return Key();
    }
    if (k.ctrl && (k.ch == '[' || k.ch == ']' || k.ch == '{' || k.ch == '}')) {
        setBrightness(brightness() + ((k.ch == '[' || k.ch == '{') ? -10 : 10));
        return Key();
    }
    return k;
}

// ------------------------------------------------------------------ lifecycle
static volatile bool sigStop = false;
static void onSig(int) { quitFlag = true; sigStop = true; }
void requestQuit() { quitFlag = true; }
bool stopSignalled() { return sigStop; }
void end() {
    if (ttyFd >= 0) { ioctl(ttyFd, KDSETMODE, KD_TEXT); close(ttyFd); ttyFd = -1; }
    if (ttyRaw) { tcsetattr(0, TCSANOW, &ttyOld); ttyRaw = false; }
    for (auto &d : inDevs) { ioctl(d.fd, EVIOCGRAB, 0); close(d.fd); }
    inDevs.clear();
    releasePins();
    if (fbMem) {
        memset(fbMem, 0, fbLen);
        munmap(fbMem, fbLen);
        fbMem = nullptr;
    }
}

void initDataDir() {
    const char *bd = getenv("BENCHKIT_DIR");
    const char *home = getenv("HOME");
    gData = bd ? bd : String(home && *home ? home : "/root") + "/benchkit";
    mkdirs(gData);
    mkdirs(gData + "/logs");
    loadSettings();
}

bool begin(int argc, char **argv) {
    const char *fbDev = "/dev/fb0";
    bool noVt = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--fb") && i + 1 < argc) fbDev = argv[++i];
        else if (!strcmp(argv[i], "--tty")) useTty = true;
        else if (!strcmp(argv[i], "--no-vt")) noVt = true;
    }
    initDataDir();

    canvas.create(320, 320);
    shadow.assign(canvas.px.size(), 0x0821); // force first full write
    bool fbOk = openFb(fbDev);
    if (!noVt && fbOk) {
        ttyFd = open("/dev/tty0", O_RDWR);
        if (ttyFd < 0) ttyFd = open("/dev/tty", O_RDWR);
        if (ttyFd >= 0) ioctl(ttyFd, KDSETMODE, KD_GRAPHICS); // stop fbcon drawing over us
    }
    signal(SIGINT, onSig);
    signal(SIGTERM, onSig);
    signal(SIGPIPE, SIG_IGN);

    if (!useTty) scanInput();
    if (useTty || inDevs.empty()) {
        if (isatty(0)) {
            useTty = true;
            tcgetattr(0, &ttyOld);
            termios r = ttyOld;
            cfmakeraw(&r);
            r.c_oflag |= OPOST;
            tcsetattr(0, TCSANOW, &r);
            fcntl(0, F_SETFL, fcntl(0, F_GETFL) | O_NONBLOCK);
            ttyRaw = true;
        }
    }
    findPower();
    startPowerPoll();
    haveAplay = !run("command -v aplay").isEmpty() && exists("/dev/snd");
    gBright = setting("brightness", "80").toInt();
    gKbd = setting("kbd_backlight", "50").toInt();
    gVol = setting("volume", "60").toInt();
    gSound = setting("sound", "1") == "1";
    applyLevel(blDir, gBright);
    return fbOk;
}

} // namespace hal

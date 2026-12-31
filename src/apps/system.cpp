#include "apps.h"
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <map>

using namespace theme;

void appSettings() {
    int sel = 0;
    const int N = 7;
    while (true) {
        ui::frame("Settings", A_SYS, "l/r:change  up/dn:move  esc:back");
        const char *names[N] = {"Brightness", "Keyboard light", "Sound", "Volume", "Test beep", "Web remote at boot", "Reload pins.conf"};
        String vals[N] = {String((int)hal::brightness()) + " %", String((int)hal::kbdBacklight()) + " %", hal::sound() ? "on" : "off",
                          hal::volume() ? String((int)hal::volume()) + " %" : String("mute"), "enter", hal::setting("web", "0") == "1" ? "on" : "off", "enter"};
        for (int i = 0; i < N; i++) {
            int y = ui::BODY_Y + 4 + i * 26;
            canvas.fillRoundRect(4, y, ui::W - 8, 24, 6, i == sel ? SURFACE2 : SURFACE);
            if (i == sel) canvas.fillRoundRect(4, y + 6, 3, 12, 1, A_SYS);
            if (i == 0 || i == 1 || i == 3) ui::bar(170, y + 9, 70, 6, (i == 0 ? hal::brightness() : i == 1 ? hal::kbdBacklight() : hal::volume()) / 100.0f, A_SYS);
            ui::textAt(14, y + 4, names[i], i == sel ? TEXT : MUTED, 2);
            ui::textAt(250, y + 8, vals[i], TEXT, 1);
        }
        int y = ui::BODY_Y + 4 + N * 26 + 6;
        ui::textAt(8, y, "Hotkeys anywhere: F5 screenshot, ctrl -/= volume,", DIM, 1);
        ui::textAt(8, y + 11, "ctrl [/] brightness. Data: " + hal::dataDir().substring(0, 30), DIM, 1);
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) break;
        if (k.code == K_UP) sel = (sel + N - 1) % N;
        if (k.code == K_DOWN) sel = (sel + 1) % N;
        int d = k.code == K_RIGHT ? 1 : k.code == K_LEFT ? -1 : k.code == K_ENTER ? 1 : 0;
        if (!d) continue;
        if (sel == 0) hal::setBrightness(constrain(hal::brightness() + d * 10, 5, 100));
        if (sel == 1) hal::setKbdBacklight(constrain(hal::kbdBacklight() + d * 10, 0, 100));
        if (sel == 2) hal::setSound(!hal::sound());
        if (sel == 3) { hal::setVolume(hal::volume() + d * 10); hal::beep(1500, 60); }
        if (sel == 4) hal::beep(1500, 120);
        if (sel == 5) hal::setSetting("web", hal::setting("web", "0") == "1" ? "0" : "1");
        if (sel == 6) { pins::load(); ui::toast(String(pins::count()) + " pins loaded", GOOD); }
    }
}

static String fmtUptime() {
    float up = hal::readFile("/proc/uptime", 64).toFloat();
    int d = up / 86400, h = (int)up % 86400 / 3600, m = (int)up % 3600 / 60;
    return d ? strf("%dd %dh %dm", d, h, m) : strf("%dh %dm", h, m);
}

void appSysInfo() {
    utsname u{};
    uname(&u);
    String model = hal::readFile("/proc/device-tree/model", 128);
    String os;
    String rel = hal::readFile("/etc/os-release", 4096);
    int p = rel.indexOf("PRETTY_NAME=");
    if (p >= 0) { int e = rel.indexOf('\n', p); os = rel.substring(p + 12, e < 0 ? rel.length() : e); os.replace("\"", ""); }
    while (true) {
        String mem = hal::readFile("/proc/meminfo", 4096);
        auto memv = [&](const char *k) { int i = mem.indexOf(k); return i < 0 ? 0L : String(mem.substring(i + strlen(k))).toInt(); };
        long tot = memv("MemTotal:"), av = memv("MemAvailable:");
        struct statvfs sv{};
        statvfs(hal::dataDir().c_str(), &sv);
        double dfree = (double)sv.f_bavail * sv.f_frsize, dtot = (double)sv.f_blocks * sv.f_frsize;
        String cpuf = hal::readFile("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", 32);
        ui::frame("System info", A_SYS, "esc:back");
        ui::card(4, ui::BODY_Y, ui::W - 8, ui::BODY_H);
        int y = ui::BODY_Y + 8;
        auto row = [&](const char *k, const String &v, uint16_t c = TEXT) { ui::kv(12, y, ui::W - 24, k, v.substring(0, 36), c); y += 13; };
        row("Firmware", "BenchKit Lyra " BENCHKIT_VERSION, A_SYS);
        row("Board", model.isEmpty() ? String("Luckfox Lyra") : model);
        row("OS", os.isEmpty() ? String(u.sysname) : os);
        row("Kernel", String(u.release));
        row("CPU", strf("%ld x %s", sysconf(_SC_NPROCESSORS_ONLN), u.machine) + (cpuf.isEmpty() ? String("") : "  " + String((int)(cpuf.toInt() / 1000)) + " MHz"));
        float t = hal::cpuTempC();
        row("SoC temp", std::isnan(t) ? String("-") : String(t, 1) + " C");
        row("Memory", strf("%ld / %ld MB free", av / 1024, tot / 1024));
        ui::bar(12, y, ui::W - 24, 5, tot ? 1 - (float)av / tot : 0, A_SYS); y += 10;
        row("Storage", ui::fmtSI(dfree, "B", 1) + " free of " + ui::fmtSI(dtot, "B", 1));
        int bp = hal::batteryPercent();
        row("Battery", bp < 0 ? String("unknown") : String(bp) + " %" + (hal::batteryVolts() > 0 ? "  " + String(hal::batteryVolts(), 2) + " V" : String("")) + (hal::charging() ? " charging" : ""));
        row("Uptime", fmtUptime());
        row("IP", hal::ipAddress().isEmpty() ? String("offline") : hal::ipAddress());
        { String ip = hal::ipAddress(); row("Network", ip.isEmpty() ? String("no link (USB)") : ip); }
        row("Sampler", gpio::fastInfo());
        row("Probe pins", String(pins::count()) + " from pins.conf");
        row("Web remote", web::running() ? "port " + String(web::port()) : String("off"));
        row("User", getuid() == 0 ? String("root (all features)") : String("uid ") + String((int)getuid()) + " (some tools need root)", getuid() ? WARN : GOOD);
        hal::flush();
        if (ui::isBack(hal::waitKey(1000))) break;
    }
}

// =====================================================================
// CPU / process monitor (top-like), useful while benchmarking the board itself.
void appTop() {
    struct Cpu { uint64_t idle = 0, total = 0; };
    std::vector<Cpu> last;
    std::map<int, uint64_t> lastProc;
    uint64_t lastTotal = 0;
    std::vector<std::vector<float>> hist;
    while (true) {
        String st = hal::readFile("/proc/stat", 16384);
        std::vector<Cpu> cur;
        std::vector<float> use;
        for (int i = 0; i < st.length();) {
            int e = st.indexOf('\n', i);
            if (e < 0) e = st.length();
            String l = st.substring(i, e);
            i = e + 1;
            if (!l.startsWith("cpu")) break;
            unsigned long long v[8] = {0};
            sscanf(l.c_str(), "%*s %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
            Cpu c;
            c.idle = v[3] + v[4];
            for (auto x : v) c.total += x;
            cur.push_back(c);
        }
        if (last.size() == cur.size())
            for (size_t i = 0; i < cur.size(); i++) {
                double dt = cur[i].total - last[i].total, di = cur[i].idle - last[i].idle;
                use.push_back(dt > 0 ? 100 * (1 - di / dt) : 0);
            }
        uint64_t totalNow = cur.empty() ? 0 : cur[0].total;
        hist.resize(cur.size());
        for (size_t i = 0; i < use.size(); i++) { hist[i].push_back(use[i]); if (hist[i].size() > 60) hist[i].erase(hist[i].begin()); }
        struct P { int pid; String name; float cpu; long rssKb; };
        std::vector<P> procs;
        std::map<int, uint64_t> nowProc;
        for (auto &d : hal::listDir("/proc")) {
            if (!isdigit((unsigned char)d[0])) continue;
            String s = hal::readFile("/proc/" + d + "/stat", 1024);
            int a = s.indexOf('('), b = s.lastIndexOf(')');
            if (a < 0 || b < 0) continue;
            unsigned long ut = 0, stt = 0;
            long rss = 0;
            sscanf(s.c_str() + b + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu %*d %*d %*d %*d %*d %*d %*u %*u %ld", &ut, &stt, &rss);
            int pid = d.toInt();
            nowProc[pid] = ut + stt;
            float cpu = 0;
            if (lastTotal && lastProc.count(pid) && totalNow > lastTotal) cpu = 100.0f * (ut + stt - lastProc[pid]) / ((totalNow - lastTotal) / std::max<size_t>(1, cur.size() - 1));
            procs.push_back({pid, s.substring(a + 1, b), cpu, rss * (sysconf(_SC_PAGESIZE) / 1024)});
        }
        lastProc = nowProc;
        lastTotal = totalNow;
        last = cur;
        std::sort(procs.begin(), procs.end(), [](const P &a, const P &b) { return a.cpu != b.cpu ? a.cpu > b.cpu : a.rssKb > b.rssKb; });
        ui::frame("CPU monitor", A_SYS, "esc:back");
        int y = ui::BODY_Y + 2;
        for (size_t i = 1; i < hist.size() && i < 5; i++) {
            float u = hist[i].empty() ? 0 : hist[i].back();
            ui::textAt(6, y + 2, strf("cpu%u %3.0f%%", (unsigned)i - 1, u), TEXT, 1);
            ui::graph(80, y, ui::W - 86, 24, hist[i], 0, 100, u > 80 ? ERR : A_SYS, false);
            y += 28;
        }
        String la = hal::readFile("/proc/loadavg", 64);
        ui::textAt(6, y, "load " + la.substring(0, 15) + "  temp " + String(hal::cpuTempC(), 1) + " C", MUTED, 1);
        y += 14;
        ui::textAt(6, y, "  PID  CPU%   RSS  NAME", DIM, 1);
        y += 11;
        for (size_t i = 0; i < procs.size() && y < ui::BODY_Y + ui::BODY_H - 10; i++, y += 10)
            ui::textAt(6, y, strf("%5d %5.1f %5ldk  ", procs[i].pid, procs[i].cpu, procs[i].rssKb) + procs[i].name.substring(0, 24), procs[i].cpu > 20 ? WARN : TEXT, 1);
        hal::flush();
        if (ui::isBack(hal::waitKey(1000))) break;
    }
}

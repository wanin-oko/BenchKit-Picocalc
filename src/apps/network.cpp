#include "apps.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <map>
#include <netinet/in.h>
#include <netinet/ip_icmp.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace theme;

static String wlanIf() {
    for (auto &n : hal::listDir("/sys/class/net"))
        if (hal::exists("/sys/class/net/" + n + "/wireless") || hal::exists("/sys/class/net/" + n + "/phy80211")) return n;
    return "";
}

// =====================================================================
void appWifiScan() {
    String ifn = wlanIf();
    if (ifn.isEmpty()) { noHardware("Wi-Fi scanner", A_WIRE, {"No wireless interface.", "Plug a 3.3 V USB Wi-Fi dongle into the Lyra", "(RTL8188EU / RTL8192CU tested by others)."}); return; }
    struct Net { String ssid, bssid, sec; int ch = 0; float sig = -100; };
    std::vector<Net> nets;
    int sortMode = 0;
    auto scan = [&]() {
        ui::frame("Wi-Fi scanner", A_WIRE, nullptr);
        ui::centered(150, "Scanning on " + ifn + "...", MUTED, 1);
        hal::flush();
        hal::run("ip link set " + ifn + " up");
        String out = hal::run("iw dev " + ifn + " scan 2>&1", 200000);
        nets.clear();
        Net cur;
        bool have = false;
        int i = 0;
        while (i < out.length()) {
            int e = out.indexOf('\n', i);
            if (e < 0) e = out.length();
            String l = out.substring(i, e);
            i = e + 1;
            if (l.startsWith("BSS ")) {
                if (have) nets.push_back(cur);
                cur = Net();
                cur.bssid = l.substring(4, 21);
                cur.sec = "open";
                have = true;
                continue;
            }
            l.trim();
            if (l.startsWith("SSID: ")) cur.ssid = l.substring(6);
            else if (l.startsWith("signal: ")) cur.sig = l.substring(8).toFloat();
            else if (l.startsWith("DS Parameter set: channel")) cur.ch = l.substring(26).toInt();
            else if (l.startsWith("* primary channel:")) cur.ch = l.substring(19).toInt();
            else if (l.startsWith("RSN:")) cur.sec = "WPA2";
            else if (l.startsWith("WPA:") && cur.sec == "open") cur.sec = "WPA";
            else if (l.indexOf("SAE") >= 0 && l.indexOf("Authentication suites") >= 0) cur.sec = "WPA3";
        }
        if (have) nets.push_back(cur);
        if (nets.empty() && out.indexOf("Operation not permitted") >= 0) nets.push_back({"(needs root: iw scan)", "", "", 0, 0});
    };
    scan();
    int sel = 0, top = 0;
    while (true) {
        std::vector<Net> v = nets;
        if (sortMode == 0) std::sort(v.begin(), v.end(), [](const Net &a, const Net &b) { return a.sig > b.sig; });
        else std::sort(v.begin(), v.end(), [](const Net &a, const Net &b) { return a.ch < b.ch; });
        int chCount[15] = {0};
        for (auto &n : v) if (n.ch > 0 && n.ch < 15) chCount[n.ch]++;
        ui::frame("Wi-Fi scanner", A_WIRE, "enter:rescan  s:sort  up/dn:move  esc:back");
        ui::textAt(6, ui::BODY_Y, strf("%u networks on %s  sort: %s", (unsigned)v.size(), ifn.c_str(), sortMode ? "channel" : "signal"), MUTED, 1);
        const int rows = 16;
        sel = constrain(sel, 0, std::max(0, (int)v.size() - 1));
        if (sel < top) top = sel;
        if (sel >= top + rows) top = sel - rows + 1;
        for (int r = 0; r < rows && top + r < (int)v.size(); r++) {
            auto &n = v[top + r];
            int y = ui::BODY_Y + 12 + r * 12;
            if (top + r == sel) canvas.fillRect(2, y - 1, ui::W - 4, 11, SURFACE2);
            uint16_t c = n.sig > -60 ? GOOD : n.sig > -75 ? WARN : ERR;
            ui::bar(4, y + 2, 26, 5, (n.sig + 95) / 60.0f, c);
            ui::textAt(34, y, String(n.ssid.isEmpty() ? "(hidden)" : n.ssid).substring(0, 22), TEXT, 1);
            ui::textAt(172, y, strf("%3d %4.0f", n.ch, n.sig), MUTED, 1);
            ui::textAt(232, y, n.sec, n.sec == "open" ? WARN : DIM, 1);
        }
        // 2.4 GHz channel occupancy
        int gy = ui::BODY_Y + ui::BODY_H - 50;
        ui::textAt(6, gy - 2, "2.4 GHz channel use", DIM, 1);
        for (int ch = 1; ch <= 13; ch++) {
            int x = 10 + (ch - 1) * 23, h = std::min(30, chCount[ch] * 6);
            canvas.fillRect(x, gy + 40 - h, 16, h, A_WIRE);
            ui::textAt(x + (ch < 10 ? 5 : 2), gy + 42, String(ch), DIM, 1);
        }
        if (sel < (int)v.size()) ui::textAt(150, gy - 2, v[sel].bssid, DIM, 1);
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) break;
        if (k.code == K_UP) sel--;
        if (k.code == K_DOWN) sel++;
        if (k.is('s')) sortMode ^= 1;
        if (k.code == K_ENTER) scan();
    }
}

// =====================================================================
void appWifiMon() {
    String ifn = wlanIf();
    if (ifn.isEmpty()) { noHardware("Wi-Fi link", A_WIRE, {"No wireless interface"}); return; }
    std::vector<float> sig, rx, tx;
    uint64_t lrx = 0, ltx = 0;
    uint32_t lt = 0;
    String link;
    uint32_t lastLink = 0;
    while (true) {
        if (!lastLink || millis() - lastLink > 3000) { link = hal::run("iw dev " + ifn + " link"); lastLink = millis(); }
        String w = hal::readFile("/proc/net/wireless", 2048);
        float s = NAN;
        int p = w.indexOf(ifn + ":");
        if (p >= 0) { float a, b, c; if (sscanf(w.c_str() + p + ifn.length() + 1, "%*s %f %f %f", &a, &b, &c) >= 2) s = b; }
        uint64_t r = hal::readFile("/sys/class/net/" + ifn + "/statistics/rx_bytes", 32).toFloat();
        uint64_t t = hal::readFile("/sys/class/net/" + ifn + "/statistics/tx_bytes", 32).toFloat();
        uint32_t now = millis();
        if (lt) {
            float dt = (now - lt) / 1000.0f;
            rx.push_back((r - lrx) / dt / 1024); tx.push_back((t - ltx) / dt / 1024);
            if (rx.size() > 120) { rx.erase(rx.begin()); tx.erase(tx.begin()); }
        }
        lrx = r; ltx = t; lt = now;
        sig.push_back(s);
        if (sig.size() > 120) sig.erase(sig.begin());
        auto grab = [&](const char *key) {
            int i = link.indexOf(key);
            if (i < 0) return String("-");
            int e = link.indexOf('\n', i);
            String v = link.substring(i + strlen(key), e < 0 ? link.length() : e);
            v.trim();
            return v;
        };
        ui::frame("Wi-Fi link", A_WIRE, "esc:back");
        ui::kv(6, ui::BODY_Y, ui::W - 12, "SSID", grab("SSID:"), A_WIRE);
        ui::kv(6, ui::BODY_Y + 11, ui::W - 12, "Freq / rate", grab("freq:") + " MHz  " + grab("tx bitrate:").substring(0, 18));
        ui::kv(6, ui::BODY_Y + 22, ui::W - 12, "IP", hal::ipAddress());
        ui::textAt(6, ui::BODY_Y + 38, "Signal dBm  " + (std::isnan(s) ? String("-") : String(s, 0)), TEXT, 1);
        ui::graph(6, ui::BODY_Y + 50, ui::W - 12, 90, sig, -95, -25, A_WIRE);
        ui::textAt(6, ui::BODY_Y + 148, strf("RX %.1f kB/s   TX %.1f kB/s", rx.empty() ? 0 : rx.back(), tx.empty() ? 0 : tx.back()), TEXT, 1);
        ui::graph(6, ui::BODY_Y + 160, ui::W - 12, ui::BODY_H - 164, rx, 0, 0, GOOD);
        hal::flush();
        if (ui::isBack(hal::waitKey(500))) break;
    }
}

// =====================================================================
// BLE advertisement scanner over a raw HCI socket (USB Bluetooth dongle).
namespace {
constexpr int AF_BT = 31, BTPROTO_HCI_ = 1, SOL_HCI_ = 0, HCI_FILTER_ = 2;
struct sockaddr_hci_ { sa_family_t family; unsigned short dev; unsigned short channel; };
struct hci_filter_ { uint32_t type_mask; uint32_t event_mask[2]; uint16_t opcode; };
bool hciCmd(int s, uint16_t op, const std::vector<uint8_t> &p) {
    std::vector<uint8_t> b = {0x01, (uint8_t)op, (uint8_t)(op >> 8), (uint8_t)p.size()};
    b.insert(b.end(), p.begin(), p.end());
    return write(s, b.data(), b.size()) == (ssize_t)b.size();
}
} // namespace

void appBle() {
    auto devs = hal::listDir("/sys/class/bluetooth", "hci");
    if (devs.empty()) { noHardware("BLE scanner", A_WIRE, {"No Bluetooth controller (hci0).", "Plug in a USB Bluetooth dongle."}); return; }
    int dev = devs[0].substring(3).toInt();
    int s = socket(AF_BT, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI_);
    if (s < 0) { ui::toast("HCI socket failed (root?)", ERR, 1500); return; }
    ioctl(s, _IOW('H', 201, int), dev); // HCIDEVUP, ignore EALREADY
    sockaddr_hci_ a{AF_BT, (unsigned short)dev, 0};
    if (bind(s, (sockaddr *)&a, sizeof a)) { ui::toast("bind hci failed", ERR, 1500); close(s); return; }
    hci_filter_ f{};
    f.type_mask = 1u << 4;              // HCI_EVENT_PKT
    f.event_mask[1] = 1u << (0x3E - 32); // LE meta
    f.event_mask[0] = 1u << 0x0E;        // command complete
    setsockopt(s, SOL_HCI_, HCI_FILTER_, &f, sizeof f);
    hciCmd(s, 0x200C, {0x00, 0x00});
    hciCmd(s, 0x200B, {0x01, 0x10, 0x00, 0x10, 0x00, 0x00, 0x00}); // active scan, 10 ms
    hciCmd(s, 0x200C, {0x01, 0x00});
    fcntl(s, F_SETFL, O_NONBLOCK);
    struct Dev { String addr, name, info; int rssi; uint32_t seen; uint32_t count; std::vector<uint8_t> raw; };
    std::map<std::string, Dev> seen;
    int sel = 0, top = 0;
    bool detail = false;
    while (true) {
        uint8_t b[300];
        ssize_t n;
        while ((n = read(s, b, sizeof b)) > 0) {
            if (n < 5 || b[0] != 0x04 || b[1] != 0x3E || b[3] != 0x02) continue;
            int num = b[4], o = 5;
            for (int r = 0; r < num && o + 9 < n; r++) {
                uint8_t at = b[o + 1];
                const uint8_t *ad = b + o + 2;
                int dl = b[o + 8];
                if (o + 9 + dl >= n) break;
                const uint8_t *d = b + o + 9;
                int8_t rssi = (int8_t)b[o + 9 + dl];
                String addr = strf("%02X:%02X:%02X:%02X:%02X:%02X", ad[5], ad[4], ad[3], ad[2], ad[1], ad[0]);
                Dev &dv = seen[addr.str()];
                dv.addr = addr + (at ? " r" : "");
                dv.rssi = rssi;
                dv.seen = millis();
                dv.count++;
                dv.raw.assign(d, d + dl);
                for (int i = 0; i + 1 < dl;) {
                    int len = d[i], t = d[i + 1];
                    if (!len || i + len >= dl + 1) break;
                    if (t == 0x08 || t == 0x09) dv.name = String(std::string((const char *)d + i + 2, len - 1));
                    if (t == 0xFF && len >= 3) {
                        uint16_t cid = d[i + 2] | d[i + 3] << 8;
                        dv.info = cid == 0x004C ? "Apple" : cid == 0x0006 ? "Microsoft" : cid == 0x0075 ? "Samsung" : cid == 0x00E0 ? "Google" : strf("mfr %04X", cid);
                    }
                    if (t == 0x16 && len >= 3) {
                        uint16_t uu = d[i + 2] | d[i + 3] << 8;
                        if (uu == 0xFEAA) dv.info = "Eddystone";
                        else if (uu == 0x181A) dv.info = "Env sensor";
                        else if (dv.info.isEmpty()) dv.info = strf("svc %04X", uu);
                    }
                    i += len + 1;
                }
                o += 10 + dl;
            }
        }
        std::vector<Dev *> v;
        for (auto &kv : seen) v.push_back(&kv.second);
        std::sort(v.begin(), v.end(), [](Dev *a, Dev *b) { return a->rssi > b->rssi; });
        ui::frame("BLE scanner", A_WIRE, "up/dn:move  enter:detail  c:clear  esc:back");
        ui::textAt(6, ui::BODY_Y, strf("hci%d  %u devices", dev, (unsigned)v.size()), MUTED, 1);
        sel = constrain(sel, 0, std::max(0, (int)v.size() - 1));
        if (detail && sel < (int)v.size()) {
            Dev *d = v[sel];
            ui::card(6, ui::BODY_Y + 14, ui::W - 12, 200);
            int y = ui::BODY_Y + 22;
            ui::kv(14, y, ui::W - 28, "Address", d->addr); y += 12;
            ui::kv(14, y, ui::W - 28, "Name", d->name.isEmpty() ? String("-") : d->name); y += 12;
            ui::kv(14, y, ui::W - 28, "RSSI", String(d->rssi) + " dBm"); y += 12;
            ui::kv(14, y, ui::W - 28, "Packets", String((unsigned)d->count)); y += 12;
            ui::kv(14, y, ui::W - 28, "Info", d->info); y += 16;
            String hex = ui::hexList(d->raw.data(), d->raw.size());
            for (int i = 0; i < hex.length() && y < ui::BODY_Y + 205; i += 48, y += 10) ui::textAt(14, y, hex.substring(i, i + 48), DIM, 1);
        } else {
            const int rows = 22;
            if (sel < top) top = sel;
            if (sel >= top + rows) top = sel - rows + 1;
            for (int r = 0; r < rows && top + r < (int)v.size(); r++) {
                Dev *d = v[top + r];
                int y = ui::BODY_Y + 12 + r * 11;
                if (top + r == sel) canvas.fillRect(2, y - 1, ui::W - 4, 11, SURFACE2);
                bool stale = millis() - d->seen > 10000;
                ui::bar(4, y + 2, 24, 5, (d->rssi + 100) / 60.0f, stale ? DIM : d->rssi > -65 ? GOOD : WARN);
                ui::textAt(32, y, d->name.isEmpty() ? d->addr.substring(0, 17) : d->name.substring(0, 17), stale ? DIM : TEXT, 1);
                ui::textAt(140, y, strf("%4d", d->rssi), MUTED, 1);
                ui::textAt(170, y, d->info.substring(0, 24), DIM, 1);
            }
        }
        hal::flush();
        Key k = hal::waitKey(100);
        if (ui::isBack(k)) { if (detail) { detail = false; continue; } break; }
        if (k.code == K_UP) sel--;
        if (k.code == K_DOWN) sel++;
        if (k.code == K_ENTER) detail = !detail;
        if (k.is('c')) seen.clear();
    }
    hciCmd(s, 0x200C, {0x00, 0x00});
    close(s);
}

// =====================================================================
// LAN scanner: TCP-connect sweep of the local /24, alive hosts read back from
// the ARP table (works even when every port is closed), then a port scan.
static const int PORTS[] = {21, 22, 23, 53, 80, 443, 445, 554, 1883, 3000, 3389, 5000, 5900, 8000, 8080, 8123, 8443, 9000, 32400};
static std::vector<int> tcpScan(uint32_t ip, const std::vector<int> &ports, int timeoutMs) {
    std::vector<int> open, fds;
    std::vector<pollfd> pf;
    for (int p : ports) {
        int s = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(p);
        a.sin_addr.s_addr = ip;
        connect(s, (sockaddr *)&a, sizeof a);
        fds.push_back(s);
        pf.push_back({s, POLLOUT, 0});
    }
    uint32_t t0 = millis();
    std::vector<bool> done(fds.size(), false);
    while (millis() - t0 < (uint32_t)timeoutMs) {
        if (poll(pf.data(), pf.size(), 20) > 0)
            for (size_t i = 0; i < pf.size(); i++)
                if (!done[i] && pf[i].revents) {
                    int err = 0;
                    socklen_t l = sizeof err;
                    getsockopt(fds[i], SOL_SOCKET, SO_ERROR, &err, &l);
                    if (!err) open.push_back(ports[i]);
                    done[i] = true;
                    pf[i].fd = -1;
                }
    }
    for (int s : fds) close(s);
    return open;
}

void appLanScan() {
    ifaddrs *ifa = nullptr;
    uint32_t myIp = 0, mask = 0;
    String ifn;
    getifaddrs(&ifa);
    for (ifaddrs *i = ifa; i; i = i->ifa_next)
        if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && strcmp(i->ifa_name, "lo")) {
            myIp = ((sockaddr_in *)i->ifa_addr)->sin_addr.s_addr;
            mask = ((sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr;
            ifn = i->ifa_name;
            break;
        }
    freeifaddrs(ifa);
    if (!myIp) { noHardware("LAN scanner", A_WIRE, {"Not connected to a network"}); return; }
    uint32_t hmask = ntohl(mask), hip = ntohl(myIp);
    if (hmask < 0xFFFFFF00) hmask = 0xFFFFFF00; // cap the sweep at a /24
    uint32_t net = hip & hmask, hosts = ~hmask;
    struct Host { uint32_t ip; String mac; std::vector<int> ports; };
    std::vector<Host> found;
    std::map<uint32_t, std::vector<int>> openMap;
    for (uint32_t h = 1; h < hosts; h += 16) {
        ui::frame("LAN scanner", A_WIRE, "esc:abort");
        ui::centered(130, "Sweeping " + String(inet_ntoa(in_addr{htonl(net)})) + "/24 on " + ifn, MUTED, 1);
        ui::bar(40, 150, 240, 10, (float)h / hosts, A_WIRE);
        hal::flush();
        if (ui::isBack(hal::poll())) return;
        // 16 hosts x 3 ports in parallel
        std::vector<std::pair<uint32_t, int>> targets;
        std::vector<int> fds;
        std::vector<pollfd> pf;
        for (uint32_t k = h; k < h + 16 && k < hosts; k++)
            for (int port : {80, 22, 443}) {
                uint32_t ip = htonl(net | k);
                int s = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
                sockaddr_in a{};
                a.sin_family = AF_INET;
                a.sin_port = htons(port);
                a.sin_addr.s_addr = ip;
                connect(s, (sockaddr *)&a, sizeof a);
                targets.push_back({ip, port});
                fds.push_back(s);
                pf.push_back({s, POLLOUT, 0});
            }
        uint32_t t0 = millis();
        while (millis() - t0 < 300) {
            if (poll(pf.data(), pf.size(), 30) <= 0) continue;
            for (size_t i = 0; i < pf.size(); i++)
                if (pf[i].fd >= 0 && pf[i].revents) {
                    int err = 0;
                    socklen_t l = sizeof err;
                    getsockopt(fds[i], SOL_SOCKET, SO_ERROR, &err, &l);
                    if (!err || err == ECONNREFUSED) openMap[targets[i].first]; // alive
                    if (!err) openMap[targets[i].first].push_back(targets[i].second);
                    pf[i].fd = -1;
                }
        }
        for (int s : fds) close(s);
    }
    // ARP table: hosts that answered ARP are alive even with every port filtered
    String arp = hal::readFile("/proc/net/arp", 65536);
    std::map<uint32_t, String> macs;
    for (int i = arp.indexOf('\n') + 1; i > 0 && i < arp.length();) {
        int e = arp.indexOf('\n', i);
        if (e < 0) e = arp.length();
        char ip[32], hw[32], flags[16];
        if (sscanf(arp.substring(i, e).c_str(), "%31s %*s %15s %31s", ip, flags, hw) == 3 && strtoul(flags, nullptr, 16) & 2)
            macs[inet_addr(ip)] = hw;
        i = e + 1;
    }
    for (auto &m : macs) openMap[m.first];
    openMap[myIp];
    for (auto &kv : openMap) found.push_back({kv.first, macs.count(kv.first) ? macs[kv.first] : String(kv.first == myIp ? "(this PicoCalc)" : ""), kv.second});
    std::sort(found.begin(), found.end(), [](const Host &a, const Host &b) { return ntohl(a.ip) < ntohl(b.ip); });
    while (true) {
        std::vector<String> items;
        for (auto &h : found) {
            String ps;
            for (int p : h.ports) ps += String(p) + " ";
            items.push_back(String(inet_ntoa(in_addr{h.ip})).substring(0, 15) + "  " + h.mac.substring(0, 17) + "  " + ps);
        }
        int s = ui::listSelect(("LAN: " + String((int)found.size()) + " hosts").c_str(), A_WIRE, items);
        if (s < 0) return;
        ui::frame("Port scan", A_WIRE, nullptr);
        ui::centered(150, "Scanning " + String(inet_ntoa(in_addr{found[s].ip})), MUTED, 1);
        hal::flush();
        auto open = tcpScan(found[s].ip, std::vector<int>(std::begin(PORTS), std::end(PORTS)), 800);
        std::vector<String> lines = {String(inet_ntoa(in_addr{found[s].ip})) + "  " + found[s].mac, ""};
        for (int p : open) {
            const char *svc = p == 22 ? "ssh" : p == 80 ? "http" : p == 443 ? "https" : p == 1883 ? "mqtt" : p == 554 ? "rtsp" : p == 445 ? "smb" :
                              p == 53 ? "dns" : p == 5900 ? "vnc" : p == 8123 ? "home assistant" : p == 32400 ? "plex" : p == 3389 ? "rdp" : "";
            lines.push_back(strf("  %5d open  %s", p, svc));
        }
        if (open.empty()) lines.push_back("  no common ports open");
        ui::message("Port scan", A_WIRE, lines);
    }
}

// =====================================================================
static uint16_t csum(const uint8_t *d, int n) {
    uint32_t s = 0;
    for (int i = 0; i + 1 < n; i += 2) s += d[i] << 8 | d[i + 1];
    if (n & 1) s += d[n - 1] << 8;
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return ~s;
}
void appPing() {
    String gw;
    String route = hal::readFile("/proc/net/route", 8192);
    for (int i = route.indexOf('\n') + 1; i > 0 && i < route.length();) {
        int e = route.indexOf('\n', i);
        if (e < 0) e = route.length();
        char ifn[32];
        unsigned dst, g;
        if (sscanf(route.substring(i, e).c_str(), "%31s %x %x", ifn, &dst, &g) == 3 && dst == 0) { gw = inet_ntoa(in_addr{g}); break; }
        i = e + 1;
    }
    String target = gw.isEmpty() ? String("1.1.1.1") : gw;
    if (!ui::textInput("Ping host (IP)", target, 40, A_WIRE)) return;
    in_addr dst{};
    if (!inet_aton(target.c_str(), &dst)) {
        String r = hal::run("getent hosts " + target);
        if (!inet_aton(r.c_str(), &dst)) { ui::toast("cannot resolve " + target, ERR, 1500); return; }
    }
    bool raw = false;
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_ICMP);
    if (s < 0) { s = socket(AF_INET, SOCK_RAW | SOCK_CLOEXEC, IPPROTO_ICMP); raw = true; }
    if (s < 0) { ui::toast("ICMP socket not allowed", ERR, 1500); return; }
    std::vector<float> rtt;
    uint32_t sent = 0, rcvd = 0;
    float mn = 1e9, mx = 0, sum = 0;
    uint16_t seq = 0;
    while (true) {
        uint8_t pkt[64] = {8, 0};
        pkt[6] = seq >> 8; pkt[7] = seq;
        uint16_t c = csum(pkt, sizeof pkt);
        pkt[2] = c >> 8; pkt[3] = c;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr = dst;
        uint64_t t0 = micros();
        sendto(s, pkt, sizeof pkt, 0, (sockaddr *)&a, sizeof a);
        sent++;
        float got = NAN;
        pollfd pf{s, POLLIN, 0};
        while (micros() - t0 < 1000000) {
            if (poll(&pf, 1, 50) <= 0) { if (ui::isBack(hal::poll())) goto done; continue; }
            uint8_t r[256];
            ssize_t n = recv(s, r, sizeof r, 0);
            int off = raw ? (r[0] & 0x0F) * 4 : 0;
            if (n > off + 7 && r[off] == 0 && ((r[off + 6] << 8) | r[off + 7]) == seq) { got = (micros() - t0) / 1000.0f; break; }
        }
        seq++;
        if (!std::isnan(got)) { rcvd++; mn = std::min(mn, got); mx = std::max(mx, got); sum += got; }
        rtt.push_back(got);
        if (rtt.size() > 100) rtt.erase(rtt.begin());
        ui::frame("Ping", A_WIRE, "esc:stop");
        ui::bigValue(6, ui::BODY_Y + 4, 150, "Last RTT", std::isnan(got) ? String("timeout") : String(got, 1) + " ms", std::isnan(got) ? ERR : A_WIRE);
        ui::bigValue(164, ui::BODY_Y + 4, 150, "Loss", String(sent ? 100.0f * (sent - rcvd) / sent : 0, 1) + " %", sent == rcvd ? GOOD : WARN);
        ui::kv(10, ui::BODY_Y + 64, ui::W - 20, "Target", String(inet_ntoa(dst)));
        ui::kv(10, ui::BODY_Y + 76, ui::W - 20, "min / avg / max", rcvd ? strf("%.1f / %.1f / %.1f ms", mn, sum / rcvd, mx) : String("-"));
        ui::kv(10, ui::BODY_Y + 88, ui::W - 20, "sent / received", strf("%u / %u", sent, rcvd));
        ui::graph(6, ui::BODY_Y + 104, ui::W - 12, ui::BODY_H - 108, rtt, 0, 0, A_WIRE);
        hal::flush();
        uint32_t w = millis();
        while (millis() - w < 600) if (ui::isBack(hal::waitKey(50))) goto done;
    }
done:
    close(s);
}

// =====================================================================
void appWebRemote() {
    while (true) {
        bool on = web::running();
        ui::frame("Web remote", A_WIRE, "enter:start/stop  esc:back");
        ui::card(6, ui::BODY_Y + 4, ui::W - 12, 150, on ? GOOD : BORDER);
        int y = ui::BODY_Y + 14;
        ui::textAt(16, y, on ? "Running" : "Stopped", on ? GOOD : MUTED, 2);
        y += 26;
        String url = "http://" + (hal::ipAddress().isEmpty() ? String("<no ip>") : hal::ipAddress()) + ":" + String(on ? web::port() : 8080) + "/";
        ui::textAt(16, y, url, A_WIRE, 1); y += 18;
        const char *L[] = {"Open the URL in a browser on the same network:", "- live mirror of this screen", "- type on your PC keyboard to control BenchKit",
                           "- download logs, captures (VCD) and screenshots", "!No password: only use on networks you trust."};
        for (auto l : L) { ui::textAt(16, y, l[0] == '!' ? l + 1 : l, l[0] == '!' ? WARN : MUTED, 1); y += 12; }
        hal::flush();
        Key k = hal::waitKey(1000);
        if (ui::isBack(k)) break;
        if (k.code == K_ENTER) {
            if (on) web::stop();
            else if (!web::start(8080)) ui::toast("cannot listen on 8080", ERR);
            hal::setSetting("web", web::running() ? "1" : "0");
        }
    }
}

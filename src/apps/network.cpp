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

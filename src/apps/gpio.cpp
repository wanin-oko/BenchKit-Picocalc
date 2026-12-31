#include "apps.h"
#include "../pinviz.h"
#include <fcntl.h>
#include <linux/gpio.h>
#include <sys/ioctl.h>
#include <unistd.h>

using namespace theme;

// =====================================================================
// Pin monitor: live level of every probe pin with kernel-counted edges.
void appPinMon() {
    int n = pins::count();
    if (!n) return;
    std::vector<int> all;
    for (int i = 0; i < n; i++) all.push_back(i);
    std::vector<int> level(n, 0);
    for (int i = 0; i < n; i++) level[i] = gpio::read(i); // initial state, edges track it afterwards
    if (!gpio::watchEdges(all)) { ui::toast("edge request failed", ERR); return; }
    std::vector<uint32_t> edges(n, 0);
    pinviz::History hist;
    std::vector<uint64_t> lastEdge(n, 0);
    uint32_t t0 = millis();
    while (true) {
        std::vector<gpio::Edge> ev;
        gpio::readEdges(ev, 20);
        for (auto &e : ev) if (e.pin >= 0) { edges[e.pin]++; level[e.pin] = e.rising; lastEdge[e.pin] = e.tNs; }
        { uint32_t mk = 0; for (int i = 0; i < n && i < 32; i++) if (level[i]) mk |= 1u << i; hist.push(mk); }
        ui::frame("Pin monitor", A_SCOPE, "z:reset counts  esc:back");
        float secs = (millis() - t0) / 1000.0f;
        for (int i = 0; i < n && i < 10; i++) {
            int y = ui::BODY_Y + 2 + i * 27;
            ui::textAt(6, y + 4, pins::at(i).label, A_SCOPE, 1);
            pinviz::led(50, y + 8, 4, level[i], GOOD);
            ui::textAt(58, y + 4, level[i] ? "HI" : "LO", level[i] ? GOOD : DIM, 1);
            ui::textAt(80, y + 4, strf("%u edges  %.0f/s", edges[i], secs > 0 ? edges[i] / secs : 0), MUTED, 1);
            pinviz::trace(80, y + 14, ui::W - 86, 10, hist, i, level[i] ? GOOD : A_SCOPE);
        }
        ui::textAt(6, ui::BODY_Y + ui::BODY_H - 10, "Edges are counted by the kernel with ns timestamps", DIM, 1);
        hal::flush();
        Key k = hal::poll();
        if (ui::isBack(k)) break;
        if (k.is('z')) { std::fill(edges.begin(), edges.end(), 0); t0 = millis(); }
    }
    gpio::stopEdges();
}

// =====================================================================
// GPIO explorer: every gpiochip line with name and consumer, read/toggle.
void appGpioExplorer() {
    struct L { int chip; int line; String label, name, consumer; bool used, out; };
    std::vector<L> lines;
    for (auto &n : hal::listDir("/dev", "gpiochip")) {
        int fd = open(("/dev/" + n).c_str(), O_RDONLY);
        if (fd < 0) continue;
        gpiochip_info ci{};
        ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &ci);
        for (uint32_t i = 0; i < ci.lines; i++) {
            gpio_v2_line_info li{};
            li.offset = i;
            if (ioctl(fd, GPIO_V2_GET_LINEINFO_IOCTL, &li)) continue;
            lines.push_back({(int)n.substring(8).toInt(), (int)i, ci.label, li.name, li.consumer, (li.flags & GPIO_V2_LINE_FLAG_USED) != 0,
                             (li.flags & GPIO_V2_LINE_FLAG_OUTPUT) != 0});
        }
        close(fd);
    }
    if (lines.empty()) { noHardware("GPIO explorer", A_SCOPE, {"No /dev/gpiochip* found"}); return; }
    bool onlyFree = false;
    int sel = 0, top = 0;
    while (true) {
        std::vector<int> vis;
        for (size_t i = 0; i < lines.size(); i++) if (!onlyFree || !lines[i].used) vis.push_back(i);
        if (vis.empty()) { onlyFree = false; continue; }
        sel = constrain(sel, 0, (int)vis.size() - 1);
        const int rows = (ui::BODY_H - 14) / 10;
        if (sel < top) top = sel;
        if (sel >= top + rows) top = sel - rows + 1;
        ui::frame("GPIO explorer", A_SCOPE, "f:free only  enter:read  a:add to pins.conf  esc:back");
        ui::textAt(6, ui::BODY_Y, strf("%u lines  bank:line  name  consumer", (unsigned)vis.size()), MUTED, 1);
        for (int r = 0; r < rows && top + r < (int)vis.size(); r++) {
            L &l = lines[vis[top + r]];
            int y = ui::BODY_Y + 12 + r * 10;
            bool s = top + r == sel;
            if (s) canvas.fillRect(2, y - 1, ui::W - 4, 10, SURFACE2);
            const char *bank = "ABCD";
            String nm = strf("%-6s %2d %c%d ", l.label.c_str(), l.line, bank[(l.line / 8) & 3], l.line % 8) + l.name.substring(0, 14);
            ui::textAt(6, y, nm, l.used ? MUTED : TEXT, 1);
            ui::textAt(200, y, l.used ? l.consumer.substring(0, 18) : String("free"), l.used ? WARN : GOOD, 1);
        }
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) break;
        if (k.code == K_UP) sel--;
        if (k.code == K_DOWN) sel++;
        if (k.code == K_PGUP) sel -= rows;
        if (k.code == K_PGDN) sel += rows;
        if (k.is('f')) { onlyFree = !onlyFree; sel = top = 0; }
        L &l = lines[vis[constrain(sel, 0, (int)vis.size() - 1)]];
        if (k.code == K_ENTER && !l.used) {
            int fd = open(("/dev/gpiochip" + String(l.chip)).c_str(), O_RDWR);
            gpio_v2_line_request rq{};
            rq.offsets[0] = l.line;
            rq.num_lines = 1;
            strncpy(rq.consumer, "benchkit", sizeof rq.consumer);
            rq.config.flags = GPIO_V2_LINE_FLAG_INPUT;
            int v = -1;
            if (fd >= 0 && !ioctl(fd, GPIO_V2_GET_LINE_IOCTL, &rq)) {
                gpio_v2_line_values val{};
                val.mask = 1;
                if (!ioctl(rq.fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &val)) v = val.bits & 1;
                close(rq.fd);
            }
            if (fd >= 0) close(fd);
            ui::toast(l.label + ":" + String(l.line) + (v < 0 ? String(" read failed") : v ? String(" = HIGH") : String(" = LOW")), v < 0 ? ERR : GOOD, 900);
        }
        if (k.is('a') && !l.used) {
            String lab = "P" + String(l.chip) + "_" + String(l.line);
            if (!ui::textInput("Label for this pin", lab, 12, A_SCOPE)) continue;
            hal::sdAppend("pins.conf", lab + " " + l.label + " " + String(l.line) + " added from GPIO explorer\n");
            pins::load();
            ui::toast("added " + lab, GOOD);
        }
    }
}

#include "apps.h"
#include <ctime>

using namespace theme;

String timestamp() {
    time_t t = time(nullptr);
    char b[32];
    strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", localtime(&t));
    return b;
}

void noHardware(const char *title, uint16_t accent, const std::vector<String> &why) {
    ui::frame(title, accent, "any:back");
    ui::card(6, ui::BODY_Y + 4, ui::W - 12, 22 + why.size() * 11, WARN);
    for (size_t i = 0; i < why.size(); i++) ui::textAt(14, ui::BODY_Y + 12 + i * 11, why[i], i ? TEXT : WARN, 1);
    hal::flush();
    hal::waitKey();
}

bool assignPins(const char *title, uint16_t accent, const char *const *names, int *p, int n, bool allowNone) {
    if (!pins::count()) { noHardware(title, accent, {"No probe pins configured", "Edit pins.conf in the BenchKit data folder"}); return false; }
    int sel = 0;
    std::vector<int> work(p, p + n);
    for (auto &w : work) if (w >= pins::count()) w = allowNone ? -1 : 0;
    while (true) {
        ui::frame(title, accent, "enter:start  up/dn:line  l/r:pin  esc:back");
        ui::textAt(8, ui::BODY_Y + 2, "Assign probe pins. Share GND, 3.3 V logic only.", MUTED, 1);
        for (int i = 0; i < n; i++) {
            int y = ui::BODY_Y + 16 + i * 24;
            bool s = i == sel;
            canvas.fillRoundRect(6, y, ui::W - 12, 22, 5, s ? SURFACE2 : SURFACE);
            if (s) canvas.fillRoundRect(6, y + 5, 3, 12, 1, accent);
            ui::textAt(16, y + 3, names[i], s ? TEXT : MUTED, 2);
            String pn = "< " + pinName(work[i]) + " >";
            ui::textAt(ui::W - 14 - pn.length() * 12, y + 3, pn, s ? accent : TEXT, 2);
        }
        int y = ui::BODY_Y + 22 + n * 24;
        if (work[sel] >= 0) ui::textAt(8, y, pins::at(work[sel]).note.substring(0, 52), DIM, 1);
        bool dup = false;
        for (int a = 0; a < n; a++)
            for (int b = a + 1; b < n; b++)
                if (work[a] >= 0 && work[a] == work[b]) dup = true;
        if (dup) ui::textAt(8, y + 14, "Each line needs its own pin", ERR, 1);
        hal::flush();
        Key k = hal::waitKey();
        if (k.code == K_UP) sel = (sel + n - 1) % n;
        else if (k.code == K_DOWN || k.code == K_TAB) sel = (sel + 1) % n;
        else if (k.code == K_RIGHT || k.code == K_LEFT) work[sel] = pins::next(work[sel], k.code == K_RIGHT ? 1 : -1, allowNone);
        else if (k.code == K_ENTER && !dup) { for (int i = 0; i < n; i++) p[i] = work[i]; return true; }
        else if (ui::isBack(k)) return false;
    }
}

String pickString(const char *title, uint16_t accent, const std::vector<String> &items, const char *emptyMsg) {
    if (items.empty()) { noHardware(title, accent, {emptyMsg}); return ""; }
    if (items.size() == 1) return items[0];
    int s = ui::listSelect(title, accent, items);
    return s < 0 ? String("") : items[s];
}

bool pickI2C(uint16_t accent, uint32_t hz) {
    auto b = i2c::buses();
    if (b.empty()) { noHardware("I2C", accent, {"No I2C bus found", "Enable i2c-dev or add probe pins"}); return false; }
    std::vector<String> names;
    for (auto &x : b) names.push_back(x.name);
    static int last = -1;
    if (last < 0) last = (int)b.size() - 1; // the header bus is the most useful default
    int s = ui::listSelect("Pick I2C bus", accent, names, std::min(last, (int)b.size() - 1));
    if (s < 0) return false;
    last = s;
    if (!i2c::open(b[s], hz)) { ui::toast("Cannot open " + b[s].name, ERR, 1500); return false; }
    return true;
}

bool pickUart(const char *title, uint16_t accent, String &dev, uint32_t &baud, bool askBaud) {
    auto ports = uart::ports();
    dev = pickString(title, accent, ports, "No serial ports (ttyS*, ttyUSB*, ttyACM*)");
    if (dev.isEmpty()) return false;
    if (!askBaud) return true;
    std::vector<String> b;
    int def = 8;
    for (int i = 0; i < NUM_BAUDS; i++) { b.push_back(String((unsigned)BAUDS[i])); if (BAUDS[i] == baud) def = i; }
    b.push_back("custom...");
    int s = ui::listSelect("Baud rate", accent, b, def);
    if (s < 0) return false;
    if (s == NUM_BAUDS) baud = (uint32_t)ui::numInput("Baud", 115200, accent);
    else baud = BAUDS[s];
    return true;
}

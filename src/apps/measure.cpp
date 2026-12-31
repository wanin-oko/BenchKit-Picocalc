#include "apps.h"
#include <functional>

using namespace theme;

// ---------------------------------------------------------------------
// Analog source: SoC SARADC through IIO, or an ADS1115 on an I2C bus.
// The PicoCalc header has no ADC pin on the Lyra, so an ADS1115 module on
// GP2/GP3 is the usual way to measure voltages.
struct Analog {
    String name;
    std::function<float()> read;
};
static bool pickAnalog(const char *title, uint16_t accent, Analog &out) {
    auto ch = adc::channels();
    std::vector<String> items;
    for (auto &c : ch) items.push_back("IIO  " + c.name);
    for (int i = 0; i < 4; i++) items.push_back("ADS1115 0x48 A" + String(i) + "  (+-4.096 V)");
    int s = ui::listSelect(title, accent, items);
    if (s < 0) return false;
    if (s < (int)ch.size()) {
        adc::Chan c = ch[s];
        out.name = c.name;
        out.read = [c]() { return adc::readVolts(c); };
        return true;
    }
    if (!pickI2C(accent)) return false;
    int a = s - ch.size();
    uint8_t addr = 0x48;
    for (uint8_t t : {0x48, 0x49, 0x4A, 0x4B}) if (i2c::probe(t)) { addr = t; break; }
    out.name = strf("ADS1115 0x%02X A%d", addr, a);
    out.read = [addr, a]() { return adc::ads1115(addr, a); };
    return true;
}

// =====================================================================
void appVolt() {
    Analog a;
    if (!pickAnalog("Voltmeter source", A_MEAS, a)) return;
    static float ratio = 1;
    float mn = 1e9, mx = -1e9, avg = 0;
    int n = 0;
    std::vector<float> hist;
    bool hold = false;
    float v = NAN;
    while (true) {
        if (!hold) {
            float s = 0;
            int k = 0;
            for (int i = 0; i < 8; i++) { float r = a.read(); if (!std::isnan(r)) { s += r; k++; } }
            v = k ? s / k * ratio : NAN;
            if (!std::isnan(v)) {
                mn = std::min(mn, v); mx = std::max(mx, v);
                avg = (avg * n + v) / (n + 1); n++;
                hist.push_back(v);
                if (hist.size() > 150) hist.erase(hist.begin());
            }
        }
        ui::frame("Voltmeter", A_MEAS, "r:ratio  z:reset  spc:hold  esc:back");
        ui::textAt(6, ui::BODY_Y, a.name + (ratio != 1 ? "  x" + String(ratio, 3) : String("")), MUTED, 1);
        ui::bigValue(6, ui::BODY_Y + 14, ui::W - 12, hold ? "HOLD" : "Voltage", std::isnan(v) ? String("read error") : String(v, 4) + " V", hold ? WARN : A_MEAS);
        int y = ui::BODY_Y + 74;
        ui::card(6, y, ui::W - 12, 42);
        ui::kv(14, y + 8, 140, "min", n ? String(mn, 4) : String("-"));
        ui::kv(166, y + 8, 140, "max", n ? String(mx, 4) : String("-"));
        ui::kv(14, y + 22, 140, "avg", n ? String(avg, 4) : String("-"));
        ui::kv(166, y + 22, 140, "p-p", n ? String(mx - mn, 4) : String("-"));
        ui::graph(6, y + 50, ui::W - 12, ui::BODY_H - 126, hist, 0, 0, A_MEAS);
        hal::flush();
        Key k = hal::waitKey(100);
        if (ui::isBack(k)) break;
        if (k.is('r')) ratio = ui::numInput("Divider ratio (Vin/Vadc)", 1, A_MEAS);
        if (k.is('z')) { mn = 1e9; mx = -1e9; n = 0; avg = 0; hist.clear(); }
        if (k.is(' ')) hold = !hold;
    }
    i2c::close();
}

// =====================================================================
void appOhm() {
    Analog a;
    if (!pickAnalog("Ohmmeter ADC", A_MEAS, a)) return;
    static float rk = 10000, vs = 3.3f;
    while (true) {
        float v = 0;
        int k = 0;
        for (int i = 0; i < 8; i++) { float r = a.read(); if (!std::isnan(r)) { v += r; k++; } }
        v = k ? v / k : NAN;
        float rx = (!std::isnan(v) && v < vs * 0.995f) ? rk * v / (vs - v) : INFINITY;
        ui::frame("Ohmmeter", A_MEAS, "k:known R  s:supply  esc:back");
        ui::bigValue(6, ui::BODY_Y + 4, ui::W - 12, "Resistance", std::isinf(rx) ? String("open") : ui::fmtSI(rx, "ohm"), A_MEAS);
        ui::card(6, ui::BODY_Y + 64, ui::W - 12, 52);
        ui::kv(14, ui::BODY_Y + 72, ui::W - 28, "ADC voltage", String(v, 4) + " V");
        ui::kv(14, ui::BODY_Y + 86, ui::W - 28, "Known R (to supply)", ui::fmtSI(rk, "ohm"));
        ui::kv(14, ui::BODY_Y + 100, ui::W - 28, "Supply", String(vs, 3) + " V");
        int y = ui::BODY_Y + 130;
        ui::textAt(14, y, "Wiring:", TEXT, 1);
        ui::textAt(14, y + 14, "3V3 --[known R]--+--[Rx]-- GND", MUTED, 1);
        ui::textAt(14, y + 26, "                 |", MUTED, 1);
        ui::textAt(14, y + 38, "                ADC", MUTED, 1);
        hal::flush();
        Key key = hal::waitKey(150);
        if (ui::isBack(key)) break;
        if (key.is('k')) rk = ui::numInput("Known resistor (4k7 ok)", rk, A_MEAS);
        if (key.is('s')) vs = ui::numInput("Supply volts", vs, A_MEAS);
    }
    i2c::close();
}

// =====================================================================
// Capacitance by RC charge time, timed by kernel GPIO edge timestamps.
void appCap() {
    static int p[2] = {0, 1};
    const char *n[] = {"CHARGE (out)", "SENSE (in)"};
    if (!assignPins("Capacitance", A_MEAS, n, p, 2)) return;
    static float r = 100000, thr = 0.5f;
    String last = "--";
    std::vector<String> hist;
    while (true) {
        ui::frame("Capacitance", A_MEAS, "enter:measure  r:resistor  t:threshold  esc:back");
        ui::bigValue(6, ui::BODY_Y + 4, ui::W - 12, "Capacitance", last, A_MEAS);
        ui::card(6, ui::BODY_Y + 64, ui::W - 12, 40);
        ui::kv(14, ui::BODY_Y + 72, ui::W - 28, "Charge resistor", ui::fmtSI(r, "ohm"));
        ui::kv(14, ui::BODY_Y + 86, ui::W - 28, "Input threshold", String(thr * 100, 0) + " % of VDD");
        int y = ui::BODY_Y + 116;
        ui::textAt(14, y, pinName(p[0]) + " --[R]--+-- " + pinName(p[1]), MUTED, 1);
        ui::textAt(14, y + 12, "             [C]", MUTED, 1);
        ui::textAt(14, y + 24, "             GND", MUTED, 1);
        for (size_t i = 0; i < hist.size(); i++) ui::textAt(14, y + 44 + i * 10, hist[i], DIM, 1);
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) break;
        if (k.is('r')) r = ui::numInput("Resistor (100k ok)", r, A_MEAS);
        if (k.is('t')) thr = ui::numInput("Threshold fraction (0.3-0.7)", thr, A_MEAS);
        if (k.code != K_ENTER) continue;
        // discharge
        gpio::setMode(p[1], gpio::OUT, 0);
        gpio::setMode(p[0], gpio::OUT, 0);
        delay(200);
        gpio::release(p[1]);
        if (!gpio::watchEdges({p[1]})) { last = "edge err"; continue; }
        std::vector<gpio::Edge> ev;
        uint64_t t0 = 0;
        {
            timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            t0 = (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
        }
        gpio::write(p[0], 1);
        uint64_t tRise = 0;
        uint32_t st = millis();
        while (millis() - st < 3000 && !tRise) {
            ev.clear();
            gpio::readEdges(ev, 50);
            for (auto &e : ev) if (e.rising) { tRise = e.tNs; break; }
        }
        gpio::write(p[0], 0);
        gpio::stopEdges();
        if (!tRise) { last = "> limit"; continue; }
        double t = (tRise - t0) / 1e9;
        double c = t / (r * -log(1 - thr));
        last = ui::fmtSI(c, "F");
        hist.insert(hist.begin(), strf("t = %.1f us -> ", t * 1e6) + last);
        if (hist.size() > 6) hist.pop_back();
    }
}

// =====================================================================
void appCont() {
    static int p[2] = {0, 1};
    const char *n[] = {"PROBE A (drive)", "PROBE B (sense)"};
    if (!assignPins("Continuity", A_MEAS, n, p, 2)) return;
    gpio::setMode(p[0], gpio::OUT, 0);
    gpio::setMode(p[1], gpio::IN_PU);
    uint32_t contacts = 0, lastBeep = 0;
    bool was = false;
    while (true) {
        bool c = !gpio::read(p[1]);
        if (c && !was) contacts++;
        was = c;
        if (c && millis() - lastBeep > 120) { hal::beep(2400, 100); lastBeep = millis(); }
        ui::frame("Continuity", A_MEAS, "z:reset  esc:back");
        canvas.fillRoundRect(40, ui::BODY_Y + 30, 240, 120, 16, c ? GOOD : SURFACE);
        ui::centered(ui::BODY_Y + 76, c ? "CONNECTED" : "open", c ? BG : MUTED, 3);
        ui::centered(ui::BODY_Y + 170, "contacts: " + String((unsigned)contacts), TEXT, 2);
        ui::centered(ui::BODY_Y + 200, pinName(p[0]) + " drives low, " + pinName(p[1]) + " has pull-up", DIM, 1);
        ui::centered(ui::BODY_Y + 212, "Unpowered circuits only (< ~30 kohm)", DIM, 1);
        hal::flush();
        Key k = hal::waitKey(15);
        if (ui::isBack(k)) break;
        if (k.is('z')) contacts = 0;
    }
}

// =====================================================================
void appFreq() {
    static int p[1] = {0};
    const char *n[] = {"IN"};
    if (!assignPins("Frequency counter", A_MEAS, n, p, 1)) return;
    static int gate = 1;
    const uint32_t G[] = {100000, 250000, 1000000};
    std::vector<float> hist;
    while (true) {
        cap::Opts o;
        o.windowUs = G[gate];
        o.maxEvents = 4000000;
        cap::capture({p[0]}, o);
        uint32_t rises = 0;
        uint64_t first = 0, last = 0;
        for (size_t i = 1; i < cap::count; i++)
            if (!cap::lvl(cap::buf[i - 1], 0) && cap::lvl(cap::buf[i], 0)) { if (!rises) first = cap::buf[i].t; last = cap::buf[i].t; rises++; }
        double f = rises > 1 ? (rises - 1) / ((last - first) / 1e9) : 0;
        hist.push_back(f);
        if (hist.size() > 100) hist.erase(hist.begin());
        ui::frame("Frequency counter", A_MEAS, "g:gate  esc:back");
        ui::bigValue(6, ui::BODY_Y + 4, ui::W - 12, "Frequency", rises > 1 ? ui::fmtSI(f, "Hz", 3) : String("--"), A_MEAS);
        ui::card(6, ui::BODY_Y + 64, ui::W - 12, 40);
        ui::kv(14, ui::BODY_Y + 72, ui::W - 28, "Gate", ui::fmtSI(G[gate] / 1e6f, "s", 2));
        ui::kv(14, ui::BODY_Y + 86, ui::W - 28, "Sampler", cap::engineInfo().substring(0, 34), DIM);
        ui::graph(6, ui::BODY_Y + 112, ui::W - 12, ui::BODY_H - 116, hist, 0, 0, A_MEAS);
        hal::flush();
        Key k = hal::poll();
        if (ui::isBack(k)) break;
        if (k.is('g')) gate = (gate + 1) % 3;
    }
}

// =====================================================================
// INA219 / INA226 power meter with energy integration.
void appPower() {
    if (!pickI2C(A_MEAS)) return;
    uint8_t addr = 0;
    for (uint8_t a = 0x40; a <= 0x4F; a++) if (i2c::probe(a)) { addr = a; break; }
    if (!addr) { noHardware("Power meter", A_MEAS, {"No INA219/INA226 at 0x40-0x4F"}); i2c::close(); return; }
    uint8_t id[2] = {0};
    bool ina226 = i2c::readReg(addr, 0xFE, id, 2) && id[0] == 0x54 && id[1] == 0x49;
    static float shunt = 0.1f;
    if (ina226) { uint8_t c[3] = {0x00, 0x45, 0x27}; i2c::write(addr, c, 3); } // avg 16, 1.1 ms, continuous
    else { uint8_t c[3] = {0x00, 0x39, 0x9F}; i2c::write(addr, c, 3); }        // 32 V, +-320 mV, 12-bit
    double mWh = 0, mAh = 0;
    uint64_t last = micros();
    std::vector<float> hist;
    float peak = 0;
    bool logging = false;
    while (true) {
        uint8_t s[2], b[2];
        bool ok = i2c::readReg(addr, 0x01, s, 2) && i2c::readReg(addr, 0x02, b, 2);
        int16_t sr = (int16_t)(s[0] << 8 | s[1]);
        uint16_t br = (uint16_t)(b[0] << 8 | b[1]);
        float vsh = ina226 ? sr * 2.5e-6f : sr * 10e-6f;
        float vbus = ina226 ? br * 1.25e-3f : (br >> 3) * 4e-3f;
        float I = vsh / shunt, P = I * vbus;
        uint64_t now = micros();
        double dt = (now - last) / 3.6e9; // hours
        last = now;
        if (ok) { mWh += P * 1000 * dt; mAh += I * 1000 * dt; peak = std::max(peak, fabsf(I)); }
        hist.push_back(I * 1000);
        if (hist.size() > 200) hist.erase(hist.begin());
        if (logging && ok) hal::sdAppend("logs/power.csv", strf("%s,%.4f,%.5f,%.5f\n", timestamp().c_str(), vbus, I, P));
        ui::frame("Power meter", A_MEAS, "s:shunt  z:reset  l:log  esc:back");
        ui::textAt(6, ui::BODY_Y, strf("%s @0x%02X  shunt %.3f ohm", ina226 ? "INA226" : "INA219", addr, shunt), MUTED, 1);
        if (logging) ui::pill(ui::W - 44, ui::BODY_Y - 2, "LOG", ERR, TEXT);
        ui::bigValue(6, ui::BODY_Y + 12, 150, "Bus voltage", ok ? String(vbus, 3) + " V" : String("err"), A_MEAS);
        ui::bigValue(164, ui::BODY_Y + 12, 150, "Current", ok ? ui::fmtSI(I, "A") : String("err"), A_MEAS);
        ui::card(6, ui::BODY_Y + 70, ui::W - 12, 44);
        ui::kv(14, ui::BODY_Y + 78, 140, "Power", ui::fmtSI(P, "W"));
        ui::kv(166, ui::BODY_Y + 78, 140, "Peak I", ui::fmtSI(peak, "A"));
        ui::kv(14, ui::BODY_Y + 92, 140, "Energy", String(mWh, 3) + " mWh");
        ui::kv(166, ui::BODY_Y + 92, 140, "Charge", String(mAh, 3) + " mAh");
        ui::graph(6, ui::BODY_Y + 122, ui::W - 12, ui::BODY_H - 126, hist, 0, 0, A_MEAS);
        hal::flush();
        Key k = hal::waitKey(50);
        if (ui::isBack(k)) break;
        if (k.is('s')) shunt = ui::numInput("Shunt resistance (ohm)", shunt, A_MEAS);
        if (k.is('z')) { mWh = mAh = 0; peak = 0; hist.clear(); }
        if (k.is('l')) { logging = !logging; if (logging) hal::sdAppend("logs/power.csv", "time,V,A,W\n"); }
    }
    i2c::close();
}

// =====================================================================
// Data logger: any mix of IIO channels, ADS1115, w1 temps, CPU temp, battery.
void appLogger() {
    struct Src { String name; std::function<float()> f; bool on; };
    std::vector<Src> src;
    for (auto &c : adc::channels()) src.push_back({c.name, [c]() { return adc::readVolts(c); }, false});
    for (auto &d : hal::listDir("/sys/bus/w1/devices/", "28-")) {
        String p = "/sys/bus/w1/devices/" + d + "/temperature";
        src.push_back({"DS18B20 " + d.substring(3, 9), [p]() { String s = hal::readFile(p, 32); return s.isEmpty() ? NAN : s.toFloat() / 1000.0f; }, false});
    }
    src.push_back({"CPU temperature", []() { return hal::cpuTempC(); }, true});
    src.push_back({"Battery volts", []() { return hal::batteryVolts(); }, true});
    bool adsOpen = false;
    for (int i = 0; i < 4; i++)
        src.push_back({"ADS1115 A" + String(i), [i, &adsOpen]() {
                           if (!adsOpen) return NAN;
                           return adc::ads1115(0x48, i);
                       }, false});
    static float interval = 1.0f;
    int sel = 0;
    while (true) {
        ui::frame("Data logger", A_MEAS, "spc:toggle  i:interval  enter:start  esc:back");
        ui::textAt(6, ui::BODY_Y, "Interval " + String(interval, 2) + " s -> logs/datalog-*.csv", MUTED, 1);
        for (size_t i = 0; i < src.size() && i < 20; i++) {
            int y = ui::BODY_Y + 14 + i * 12;
            if ((int)i == sel) canvas.fillRoundRect(4, y - 2, ui::W - 8, 12, 3, SURFACE2);
            ui::textAt(10, y, String(src[i].on ? "[x] " : "[ ] ") + src[i].name, src[i].on ? TEXT : MUTED, 1);
        }
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) return;
        if (k.code == K_UP) sel = (sel + src.size() - 1) % src.size();
        if (k.code == K_DOWN) sel = (sel + 1) % src.size();
        if (k.is(' ')) src[sel].on = !src[sel].on;
        if (k.is('i')) interval = ui::numInput("Interval seconds", interval, A_MEAS);
        if (k.code == K_ENTER) break;
    }
    bool needAds = false;
    for (auto &s : src) if (s.on && s.name.startsWith("ADS")) needAds = true;
    if (needAds) { if (!pickI2C(A_MEAS)) return; adsOpen = true; }
    std::vector<Src *> on;
    for (auto &s : src) if (s.on) on.push_back(&s);
    if (on.empty()) return;
    time_t tt = time(nullptr);
    char fn[64];
    strftime(fn, sizeof fn, "logs/datalog-%Y%m%d-%H%M%S.csv", localtime(&tt));
    String hdr = "time";
    for (auto *s : on) hdr += "," + s->name;
    hal::sdAppend(fn, hdr + "\n");
    std::vector<std::vector<float>> hist(on.size());
    uint32_t rows = 0, next = millis();
    int show = 0;
    std::vector<float> lastV(on.size(), NAN);
    while (true) {
        if ((int32_t)(millis() - next) >= 0) {
            next += (uint32_t)(interval * 1000);
            String row = timestamp();
            for (size_t i = 0; i < on.size(); i++) {
                float v = on[i]->f();
                lastV[i] = v;
                row += "," + (std::isnan(v) ? String("") : String(v, 4));
                hist[i].push_back(v);
                if (hist[i].size() > 300) hist[i].erase(hist[i].begin());
            }
            hal::sdAppend(fn, row + "\n");
            rows++;
        }
        ui::frame("Data logger", A_MEAS, "l/r:channel  esc:stop");
        ui::textAt(6, ui::BODY_Y, String(fn).substring(5) + "  rows " + String((unsigned)rows), MUTED, 1);
        for (size_t i = 0; i < on.size() && i < 8; i++)
            ui::kv(10, ui::BODY_Y + 14 + i * 11, ui::W - 20, on[i]->name.c_str(), std::isnan(lastV[i]) ? String("-") : String(lastV[i], 4), (int)i == show ? A_MEAS : TEXT);
        int gy = ui::BODY_Y + 20 + std::min<int>(on.size(), 8) * 11;
        ui::textAt(6, gy, on[show]->name, A_MEAS, 1);
        ui::graph(6, gy + 12, ui::W - 12, ui::BODY_Y + ui::BODY_H - gy - 14, hist[show], 0, 0, A_MEAS);
        hal::flush();
        Key k = hal::waitKey(100);
        if (ui::isBack(k)) break;
        if (k.code == K_RIGHT) show = (show + 1) % on.size();
        if (k.code == K_LEFT) show = (show + on.size() - 1) % on.size();
    }
    i2c::close();
}

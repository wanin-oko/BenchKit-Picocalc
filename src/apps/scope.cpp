#include "apps.h"
#include "../pinviz.h"
#include <algorithm>

using namespace theme;

// =====================================================================
// Oscilloscope: a 4-lane logic scope on the header pins (capture engine,
// mmap sampler) and an analog scope on IIO ADC channels. Every lane and
// channel is labelled with its pin name and header position.

static const uint16_t LANE_COL[4] = {A_SCOPE, A_SNIFF, WARN, A_SIG};
static const uint32_t TB_US[] = {1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000};
static const int NTB = sizeof(TB_US) / sizeof(TB_US[0]);

// "J703-6 RM_IO26 (GPIO1_B3)" -> "J703-6"
static String headerPos(int pin) {
    String n = pins::at(pin).note;
    int sp = n.indexOf(' ');
    return sp > 0 ? n.substring(0, sp) : n.substring(0, 8);
}

static String fmtTime(double ns) {
    if (ns < 1000) return String(ns, 0) + "ns";
    if (ns < 1e6) return String(ns / 1e3, ns < 1e4 ? 2 : ns < 1e5 ? 1 : 0) + "us";
    if (ns < 1e9) return String(ns / 1e6, ns < 1e7 ? 2 : ns < 1e8 ? 1 : 0) + "ms";
    return String(ns / 1e9, 2) + "s";
}

static void logicScope() {
    static int lanePin[4] = {0, 1, -1, -1};
    const char *LN[] = {"CH1", "CH2", "CH3", "CH4"};
    if (!assignPins("Logic scope lanes", A_SCOPE, LN, lanePin, 4, true)) return;
    std::vector<int> act, laneOf; // active pins, original lane index (for colour/name)
    for (int i = 0; i < 4; i++) if (lanePin[i] >= 0) { act.push_back(lanePin[i]); laneOf.push_back(i); }
    if (act.empty()) { ui::toast("assign at least one lane", WARN); return; }
    int nl = act.size();
    static int tb = 6;
    int trigLane = 0, trigEdge = 1; // edge: 0 any, 1 rise, 2 fall; trigLane -1 = free run
    int selLane = 0;
    bool run = true, single = false, cursors = false, autoMode = false;
    double viewNs = 0;            // left edge of the view inside the capture
    double curA = 2, curB = 6;    // cursor positions in divisions
    const int px0 = 72, pw = 240, divPx = 24;
    // built-in test signal: soft PWM on a non-lane pin, jumper it to a lane
    static int genPin = -1, genSel = 0;
    struct Gen { const char *name; float hz, duty; };
    static const Gen GENS[] = {{"1 kHz 50%", 1000, 0.5f}, {"100 Hz 50%", 100, 0.5f}, {"5 kHz 50%", 5000, 0.5f},
                               {"1 kHz 25%", 1000, 0.25f}, {"50 Hz 10%", 50, 0.1f}};
    bool genOn = false;
    auto genStop = [&]() { if (genOn) { pwm::softStop(); gpio::release(genPin); genOn = false; } };
    while (true) {
        double windowNs = TB_US[tb] * 10 * 1000.0;
        if (run) {
            cap::Opts o;
            o.windowUs = TB_US[tb] * 10;
            o.trigCh = trigLane;
            o.trigEdge = trigEdge;
            o.waitUs = trigLane >= 0 ? 150000 : 0;
            cap::capture(act, o);
            autoMode = false;
            if (trigLane >= 0 && cap::count == 0) { // no trigger: auto mode free-run so the screen never freezes
                o.trigCh = -1;
                o.waitUs = 0;
                cap::capture(act, o);
                autoMode = true;
            }
            viewNs = 0;
            if (single && cap::count) { run = false; single = false; }
        }
        uint64_t capEnd = cap::count ? std::max<uint64_t>(cap::buf[cap::count - 1].t, (uint64_t)windowNs) : (uint64_t)windowNs;

        ui::frame("Logic scope", A_SCOPE, cursors ? ",/.:cur A  </>:cur B  c:cursors off  esc:back"
                                                  : "l/r:time t/e:trig a:auto s:1x c:cur g:gen v:vcd");
        // status line
        String trg = trigLane < 0 ? String("free") : String(LN[laneOf[trigLane]]) + " " + pins::at(act[trigLane]).label + (trigEdge == 1 ? " rise" : trigEdge == 2 ? " fall" : " any");
        String tbs = fmtTime(TB_US[tb] * 1000.0) + "/div";
        ui::textAt(4, ui::BODY_Y, tbs, TEXT, 1);
        ui::textAt(4 + 6 * tbs.length() + 10, ui::BODY_Y, "trig " + trg, WARN, 1);
        const char *st = run ? (autoMode ? "AUTO" : "RUN") : "STOP";
        ui::pill(ui::W - 40, ui::BODY_Y - 2, st, run ? (autoMode ? WARN : GOOD) : ERR, BG);

        // lanes
        int ly0 = ui::BODY_Y + 13, laneArea = 176, lh = laneArea / nl; // lanes share the whole plot area
        double nsPerPx = TB_US[tb] * 1000.0 / divPx;
        for (int l = 0; l < nl; l++) {
            int y = ly0 + l * lh;
            uint16_t col = LANE_COL[laneOf[l]];
            bool s = l == selLane;
            // label box: big pin name, channel + header position below
            canvas.fillRoundRect(2, y + 1, px0 - 6, lh - 3, 4, s ? SURFACE2 : SURFACE);
            canvas.fillRect(2, y + 1, 3, lh - 3, col);
            ui::textAt(9, y + 4, pins::at(act[l]).label, s ? TEXT : col, 2);
            if (lh >= 34) ui::textAt(9, y + (lh >= 50 ? 26 : 22), String(LN[laneOf[l]]) + " " + headerPos(act[l]).substring(0, 6), MUTED, 1);
            else ui::textAt(px0 - 26, y + 6, LN[laneOf[l]], MUTED, 1);
            // plot background + grid
            canvas.fillRect(px0, y + 1, pw, lh - 3, BG);
            for (int d = 0; d <= 10; d++) canvas.drawFastVLine(px0 + d * divPx, y + 1, lh - 3, d == 0 || d == 10 ? BORDER : SURFACE2);
            int yh = y + 5, yl = y + lh - 7;
            uint16_t fill = pinviz::mix(BG, col, 50);
            if (!cap::count) continue;
            size_t k = 0;
            int prev = -1;
            for (int x = 0; x < pw; x++) {
                double t0 = viewNs + x * nsPerPx, t1 = t0 + nsPerPx;
                if (t0 > capEnd) break;
                while (k + 1 < cap::count && cap::buf[k + 1].t <= t0) k++;
                int v = cap::lvl(cap::buf[k], l);
                // several edges inside one pixel: draw a full bar so short glitches stay visible
                size_t j = k;
                int changes = 0;
                while (j + 1 < cap::count && cap::buf[j + 1].t < t1) { if (cap::lvl(cap::buf[j + 1], l) != cap::lvl(cap::buf[j], l)) changes++; j++; }
                int X = px0 + x;
                if (changes > 1) { canvas.drawFastVLine(X, yh, yl - yh + 1, col); prev = cap::lvl(cap::buf[j], l); continue; }
                if (v) { canvas.drawFastVLine(X, yh + 1, yl - yh, fill); canvas.drawPixel(X, yh, col); }
                else canvas.drawPixel(X, yl, col);
                if (prev >= 0 && prev != v) canvas.drawFastVLine(X, yh, yl - yh + 1, col);
                prev = v;
            }
        }
        // trigger marker + time axis
        int ay = ly0 + nl * lh + 1;
        if (trigLane >= 0 && !autoMode && viewNs == 0) canvas.fillTriangle(px0, ay, px0 + 5, ay, px0, ay + 5, WARN);
        ui::textAt(px0 + 6, ay + 1, fmtTime(viewNs), DIM, 1);
        String endT = fmtTime(viewNs + windowNs);
        ui::textAt(px0 + pw - 6 * endT.length(), ay + 1, endT, DIM, 1);
        if (viewNs > 0) ui::textAt(px0 + pw / 2 - 12, ay + 1, "PAN", INFO, 1);
        if (genOn) ui::textAt(4, ay + 1, "GEN " + pins::at(genPin).label, A_SIG, 1);
        // cursors
        if (cursors) {
            int xa = px0 + (int)(curA * divPx), xb = px0 + (int)(curB * divPx);
            for (int y = ly0; y < ly0 + nl * lh; y += 3) { canvas.drawPixel(xa, y, INFO); canvas.drawPixel(xb, y, A_UTIL); }
            ui::textAt(xa - 2, ay + 1, "A", INFO, 1);
            ui::textAt(xb - 2, ay + 1, "B", A_UTIL, 1);
        }
        // measurement card for the selected lane
        int cy = ay + 12, ch = ui::BODY_Y + ui::BODY_H - cy;
        uint16_t sc = LANE_COL[laneOf[selLane]];
        ui::card(2, cy, ui::W - 4, ch, sc);
        auto stt = cap::pulseStats(selLane);
        ui::textAt(8, cy + 5, pins::at(act[selLane]).label + " " + LN[laneOf[selLane]], sc, 1);
        if (cursors) {
            double dt = fabs(curB - curA) * TB_US[tb] * 1000.0;
            ui::kv(8, cy + 18, 138, "dT A-B", fmtTime(dt), INFO);
            ui::kv(170, cy + 18, 140, "1/dT", dt > 0 ? ui::fmtSI(1e9 / dt, "Hz") : String("-"), INFO);
        } else {
            ui::kv(8, cy + 18, 138, "freq", stt.periods ? ui::fmtSI(stt.freqHz, "Hz") : String("-"));
            ui::kv(170, cy + 18, 140, "duty", stt.periods ? String(stt.duty, 1) + " %" : String("-"));
        }
        ui::kv(8, cy + 30, 138, "+width", stt.periods ? fmtTime(stt.highUs * 1000) : String("-"));
        ui::kv(170, cy + 30, 140, "-width", stt.periods ? fmtTime(stt.lowUs * 1000) : String("-"));
        ui::kv(8, cy + 42, 138, "edges", String(stt.edges));
        ui::kv(170, cy + 42, 140, "min pulse", stt.edges > 1 ? fmtTime(stt.minPulseUs * 1000) : String("-"));
        if (genOn) ui::textAt(8, cy + ch - 11, String("test ") + GENS[genSel].name + " on " + pins::at(genPin).label + " " + headerPos(genPin) + " - jumper to a lane", A_SIG, 1);
        else ui::textAt(8, cy + ch - 11, cap::engineInfo().substring(0, 50), DIM, 1);
        hal::flush();

        Key k = hal::waitKey(run ? 15 : 0);
        if (ui::isBack(k)) break;
        if (k.is('g')) {
            std::vector<String> items{"Off"};
            for (auto &g : GENS) items.push_back(g.name);
            int s = ui::listSelect("Test signal", A_SIG, items, genOn ? genSel + 1 : 0);
            if (s == 0) genStop();
            else if (s > 0) {
                std::vector<String> pn;
                std::vector<int> idx;
                for (int i = 0; i < pins::count(); i++) {
                    if (std::find(act.begin(), act.end(), i) != act.end()) continue; // lanes are inputs
                    pn.push_back(pins::at(i).label + "  " + headerPos(i));
                    idx.push_back(i);
                }
                if (idx.empty()) ui::toast("all pins are lanes - free one for the generator", WARN, 1400);
                else {
                    int start = 0;
                    for (size_t i = 0; i < idx.size(); i++) if (idx[i] == genPin) start = i;
                    int ps = ui::listSelect("Output pin (jumper it to a lane)", A_SIG, pn, start);
                    if (ps >= 0) {
                        genStop();
                        genPin = idx[ps];
                        genSel = s - 1;
                        genOn = pwm::softStart(genPin, GENS[genSel].hz, GENS[genSel].duty);
                        ui::toast(genOn ? String(GENS[genSel].name) + " on " + pins::at(genPin).label : String("generator failed"), genOn ? GOOD : ERR, 900);
                    }
                }
            }
        }
        if (k.code == K_UP) selLane = (selLane + nl - 1) % nl;
        if (k.code == K_DOWN) selLane = (selLane + 1) % nl;
        if (k.code == K_RIGHT && tb < NTB - 1) tb++;
        if (k.code == K_LEFT && tb > 0) tb--;
        if (k.is(' ')) run = !run;
        if (k.is('s')) { run = true; single = true; }
        if (k.is('t')) trigLane = trigLane + 1 >= nl ? -1 : trigLane + 1;
        if (k.is('e')) trigEdge = (trigEdge + 1) % 3;
        if (k.is('c')) cursors = !cursors;
        if (cursors) {
            if (k.is(',')) curA = std::max(0.0, curA - 0.25);
            if (k.is('.')) curA = std::min(10.0, curA + 0.25);
            if (k.is('<')) curB = std::max(0.0, curB - 0.25);
            if (k.is('>')) curB = std::min(10.0, curB + 0.25);
        } else if (!run) { // pan through a stopped capture
            if (k.is(',')) viewNs = std::max(0.0, viewNs - windowNs / 2);
            if (k.is('.')) viewNs = std::min((double)capEnd, viewNs + windowNs / 2);
        }
        if (k.is('a')) { // auto-set: pick a timebase that shows ~4 periods of the selected lane
            cap::capture(act, 200000, 0, 0);
            auto st2 = cap::pulseStats(selLane);
            if (st2.periods && st2.freqHz > 0) {
                double want = 4.0 / st2.freqHz / 10 * 1e6; // us per div
                tb = NTB - 1;
                for (int i = 0; i < NTB; i++) if (TB_US[i] >= want) { tb = i; break; }
                trigLane = selLane;
                ui::toast("auto: " + ui::fmtSI(st2.freqHz, "Hz") + "  " + fmtTime(TB_US[tb] * 1000.0) + "/div", GOOD, 700);
            } else ui::toast("no periodic signal on " + pins::at(act[selLane]).label, WARN);
            run = true;
        }
        if (k.is('v') && cap::count) {
            std::vector<String> names;
            for (int l = 0; l < nl; l++) names.push_back(pins::at(act[l]).label);
            String p = cap::exportVCD(names);
            ui::toast(p.isEmpty() ? String("save failed") : "saved " + p.substring(p.lastIndexOf('/') + 1), p.isEmpty() ? ERR : GOOD, 1200);
        }
    }
    genStop();
}

// ---------------------------------------------------------------- analog
static float niceStep(float range) {
    float raw = range / 4, mag = powf(10, floorf(log10f(raw))), r = raw / mag;
    return (r < 1.5f ? 1 : r < 3.5f ? 2 : r < 7.5f ? 5 : 10) * mag;
}

static void analogScope(const adc::Chan &c) {
    String lab = adc::label(c);
    static int rateSel = 3;
    const uint32_t RATES[] = {1000, 5000, 20000, 0}; // 0 = as fast as the driver allows
    const char *RN[] = {"1k", "5k", "20k", "MAX"};
    bool run = true;
    float trig = NAN;
    std::vector<float> blk, v;
    double rate = 0;
    const int N = 270, PRE = 27;
    bool trigd = false;
    while (true) {
        if (run) {
            rate = adc::sampleBlock(c, blk, N * 3, RATES[rateSel]);
            int start = 0;
            trigd = false;
            if (!std::isnan(trig))
                for (int i = PRE + 1; i < (int)blk.size() - N + PRE; i++)
                    if (blk[i - 1] < trig && blk[i] >= trig) { start = i - PRE; trigd = true; break; }
            v.assign(blk.begin() + start, blk.begin() + start + N);
        }
        float mn = 1e9, mx = -1e9, avg = 0, rms = 0;
        int ok = 0;
        for (float x : v) if (!std::isnan(x)) { mn = std::min(mn, x); mx = std::max(mx, x); avg += x; rms += x * x; ok++; }
        if (ok) { avg /= ok; rms = sqrtf(rms / ok); } else mn = mx = 0;
        // frequency: mean crossings with hysteresis over the whole block
        float hyst = (mx - mn) * 0.1f, f = 0;
        if (mx - mn > 0.02f && rate > 0) {
            int first = -1, last = -1, cnt = 0;
            bool lo = blk.size() && blk[0] < avg;
            for (size_t i = 1; i < blk.size(); i++) {
                if (lo && blk[i] > avg + hyst) { lo = false; if (first < 0) first = i; else cnt++; last = i; }
                else if (!lo && blk[i] < avg - hyst) lo = true;
            }
            if (cnt > 0) f = cnt * rate / (last - first);
        }
        String title = lab.isEmpty() ? c.name : lab;
        ui::frame("Oscilloscope", A_SCOPE, "l/r:rate  t:trigger  spc:run/stop  esc:back");
        ui::textAt(4, ui::BODY_Y, title.substring(0, 26), TEXT, 2);
        ui::pill(ui::W - 40, ui::BODY_Y, run ? (std::isnan(trig) ? "RUN" : trigd ? "TRIG" : "AUTO") : "STOP",
                 run ? (std::isnan(trig) || trigd ? GOOD : WARN) : ERR, BG);
        ui::textAt(4, ui::BODY_Y + 18, (lab.isEmpty() ? String("") : c.name + "  ") + strf("rate %s  got %.0f S/s", RN[rateSel], rate), MUTED, 1);
        // plot with volt axis
        int gx = 40, gy = ui::BODY_Y + 30, gw = ui::W - gx - 4, gh = 150;
        float lo = mn, hi = mx;
        if (hi - lo < 0.1f) { lo -= 0.05f; hi += 0.05f; }
        float step = niceStep(hi - lo);
        lo = floorf(lo / step) * step;
        hi = ceilf(hi / step) * step;
        canvas.fillRect(gx, gy, gw, gh, BG);
        canvas.drawRect(gx, gy, gw, gh, BORDER);
        for (int d = 1; d < 10; d++) canvas.drawFastVLine(gx + d * gw / 10, gy + 1, gh - 2, SURFACE2);
        for (float y = lo; y <= hi + step / 2; y += step) {
            int py = gy + gh - 1 - (int)((y - lo) / (hi - lo) * (gh - 1));
            canvas.drawFastHLine(gx + 1, py, gw - 2, SURFACE2);
            ui::textAt(2, py - 3, String(y, step < 0.1f ? 2 : 1), DIM, 1);
        }
        auto Y = [&](float x) { return gy + gh - 1 - (int)((x - lo) / (hi - lo) * (gh - 1)); };
        if (!std::isnan(trig) && trig >= lo && trig <= hi) {
            int ty = Y(trig);
            for (int x = gx; x < gx + gw; x += 4) canvas.drawFastHLine(x, ty, 2, WARN);
            ui::textAt(gx + gw - 8, ty - 9, "T", WARN, 1);
            if (trigd) canvas.fillTriangle(gx + PRE * gw / N, gy + 1, gx + PRE * gw / N - 3, gy - 4, gx + PRE * gw / N + 3, gy - 4, WARN);
        }
        int prevY = -1;
        for (int x = 0; x < gw; x++) {
            float s = v[(size_t)x * v.size() / gw];
            if (std::isnan(s)) { prevY = -1; continue; }
            int y = constrain(Y(s), gy, gy + gh - 1);
            if (prevY >= 0) canvas.drawLine(gx + x - 1, prevY, gx + x, y, A_SCOPE);
            prevY = y;
        }
        int ty = gy + gh + 2;
        ui::textAt(gx, ty, rate > 0 ? fmtTime(1e9 * N / rate / 10) + "/div" : String("-"), DIM, 1);
        ui::textAt(gx + gw - 60, ty, strf("%.2f V/div", step), DIM, 1);
        int cy = ty + 12;
        ui::card(2, cy, ui::W - 4, ui::BODY_Y + ui::BODY_H - cy, BORDER);
        ui::kv(8, cy + 6, 96, "min", String(mn, 3));
        ui::kv(110, cy + 6, 96, "max", String(mx, 3));
        ui::kv(212, cy + 6, 100, "p-p", String(mx - mn, 3));
        ui::kv(8, cy + 18, 96, "avg", String(avg, 3));
        ui::kv(110, cy + 18, 96, "rms", String(rms, 3));
        ui::kv(212, cy + 18, 100, "freq", f > 0 ? ui::fmtSI(f, "Hz", 1) : String("-"));
        ui::kv(8, cy + 30, 300, "trigger", std::isnan(trig) ? String("free run") : String(trig, 3) + " V rising", WARN);
        hal::flush();
        Key k = hal::waitKey(run ? 10 : 0);
        if (ui::isBack(k)) break;
        if (k.code == K_RIGHT && rateSel < 3) rateSel++;
        if (k.code == K_LEFT && rateSel > 0) rateSel--;
        if (k.is(' ')) run = !run;
        if (k.is('t')) { float t = ui::numInput("Trigger volts (0 = free run)", std::isnan(trig) ? avg : trig, A_SCOPE); trig = t > 0 ? t : NAN; }
    }
}

void appScope() {
    auto ch = adc::channels();
    std::vector<String> items;
    String lanes;
    for (int i = 0; i < pins::count() && i < 6; i++) lanes += (i ? " " : "") + pins::at(i).label;
    items.push_back("Logic scope  " + lanes);
    for (auto &c : ch) {
        String l = adc::label(c);
        items.push_back("Analog  " + (l.isEmpty() ? c.name : l + "  (" + c.name + ")"));
    }
    if (ch.empty()) items.push_back("Analog  no IIO ADC found");
    int s = ui::listSelect("Scope input", A_SCOPE, items);
    if (s < 0) return;
    if (s == 0) { logicScope(); return; }
    if (ch.empty()) { noHardware("Oscilloscope", A_SCOPE, {"No /sys/bus/iio ADC channels", "Name channels in adc.conf once present"}); return; }
    analogScope(ch[s - 1]);
}

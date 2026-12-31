#include "apps.h"
#include "../pinviz.h"

using namespace theme;

// =====================================================================
// Header pins: set each probe pin to in / pull-up / pull-down / out / soft PWM,
// with live traces per pin, a detail scope for the selected pin and a
// header-strip diagram showing direction and level of every pin.
void appHeader() {
    int n = std::min(pins::count(), 32);
    if (!n) { noHardware("Header pins", A_SCOPE, {"No pins in pins.conf"}); return; }
    using pinviz::Kind;
    const Kind ORDER[] = {pinviz::IN, pinviz::IN_PU, pinviz::IN_PD, pinviz::OUT_LO, pinviz::OUT_HI, pinviz::PWM};
    const char *MN[] = {"input", "pull-up", "pull-dn", "out LOW", "out HIGH", "soft PWM"};
    std::vector<int> m(n, 0);
    std::vector<bool> ok(n, true), lv(n, false);
    std::vector<uint32_t> edgeCount(n, 0);
    pinviz::History hist;
    int sel = 0, pwmPin = -1;
    static float pwmHz = 1000, pwmDuty = 0.5f;
    auto apply = [&](int i) {
        if (pwmPin == i && m[i] != 5) { pwm::softStop(); pwmPin = -1; }
        switch (m[i]) {
            case 0: ok[i] = gpio::setMode(i, gpio::IN); break;
            case 1: ok[i] = gpio::setMode(i, gpio::IN_PU); break;
            case 2: ok[i] = gpio::setMode(i, gpio::IN_PD); break;
            case 3: ok[i] = gpio::setMode(i, gpio::OUT, 0); break;
            case 4: ok[i] = gpio::setMode(i, gpio::OUT, 1); break;
            case 5:
                if (pwmPin >= 0 && pwmPin != i) { m[pwmPin] = 3; pwm::softStop(); gpio::setMode(pwmPin, gpio::OUT, 0); }
                pwmPin = i;
                ok[i] = pwm::softStart(i, pwmHz, pwmDuty);
                break;
        }
    };
    for (int i = 0; i < n; i++) apply(i);
    const int rowH = 21, rows = std::min(n, 6);
    int top = 0;
    while (true) {
        // sample levels (PWM pin is drawn as an ideal waveform instead)
        uint32_t mask = 0;
        for (int i = 0; i < n; i++) {
            bool v = ok[i] && m[i] != 5 && gpio::read(i);
            if (v != lv[i]) edgeCount[i]++;
            lv[i] = v;
            if (v) mask |= 1u << i;
        }
        hist.push(mask);
        std::vector<Kind> kinds(n);
        for (int i = 0; i < n; i++) kinds[i] = ok[i] ? ORDER[m[i]] : pinviz::OFF;

        ui::frame("Header pins", A_SCOPE, "up/dn:pin  l/r:mode  spc:toggle  f/d:pwm  esc:back");
        if (sel < top) top = sel;
        if (sel >= top + rows) top = sel - rows + 1;
        for (int r = 0; r < rows; r++) {
            int i = top + r, y = ui::BODY_Y + 1 + r * rowH;
            bool s = i == sel;
            Kind k = kinds[i];
            uint16_t kc = pinviz::kindColor(k);
            canvas.fillRoundRect(4, y, ui::W - 8, rowH - 2, 5, s ? SURFACE2 : SURFACE);
            if (s) canvas.fillRoundRect(4, y + 4, 3, rowH - 10, 1, A_SCOPE);
            ui::textAt(11, y + 2, pins::at(i).label, s ? TEXT : MUTED, 2);
            // mode pill with direction arrow
            canvas.fillRoundRect(62, y + 3, 64, 13, 6, pinviz::mix(SURFACE, kc, 70));
            bool out = k == pinviz::OUT_LO || k == pinviz::OUT_HI || k == pinviz::PWM;
            int ax = 69, ay = y + 9;
            if (k == pinviz::OFF) ui::textAt(68, y + 6, "busy", ERR, 1);
            else {
                if (out) canvas.fillTriangle(ax - 3, ay - 3, ax - 3, ay + 3, ax + 2, ay, kc);
                else canvas.fillTriangle(ax + 2, ay - 3, ax + 2, ay + 3, ax - 3, ay, kc);
                ui::textAt(76, y + 6, MN[m[i]], kc, 1);
            }
            pinviz::led(136, y + 9, 4, lv[i] || k == pinviz::PWM, k == pinviz::PWM ? A_SIG : GOOD);
            if (k == pinviz::PWM) pinviz::pwmWave(146, y + 3, 124, 13, pwmDuty, A_SIG, 4);
            else pinviz::trace(146, y + 3, 124, 13, hist, i, lv[i] ? GOOD : A_SCOPE);
            if (k == pinviz::PWM) ui::textAt(276, y + 6, String(pwmDuty * 100, 0) + "%", A_SIG, 1);
            else {
                canvas.fillRoundRect(ui::W - 42, y + 3, 32, 13, 5, lv[i] ? GOOD : DIM);
                ui::textAt(ui::W - 34, y + 6, lv[i] ? "HI" : "LO", BG, 1);
            }
        }

        // detail card for the selected pin
        int cy = ui::BODY_Y + 1 + rows * rowH + 2, ch = ui::BODY_Y + ui::BODY_H - cy;
        Kind k = kinds[sel];
        ui::card(4, cy, ui::W - 8, ch, pinviz::kindColor(k));
        const PinDef &p = pins::at(sel);
        ui::textAt(12, cy + 6, p.label, TEXT, 1);
        ui::textAt(12 + 6 * (p.label.length() + 1), cy + 6, String(MN[m[sel]]) + "  " + p.bank + ":" + String(p.line), MUTED, 1);
        String right = k == pinviz::PWM ? ui::fmtSI(pwmHz, "Hz", 0) + "  T=" + ui::fmtSI(1.0f / pwmHz, "s", 1)
                                        : strf("%u edge%s", edgeCount[sel], edgeCount[sel] == 1 ? "" : "s");
        ui::textAt(ui::W - 12 - 6 * right.length(), cy + 6, right, k == pinviz::PWM ? A_SIG : MUTED, 1);
        int sx = 12, sw = ui::W - 24, sy = cy + 18, sh = 40;
        if (k == pinviz::PWM) {
            pinviz::pwmWave(sx, sy, sw, sh, pwmDuty, A_SIG, 3);
            // duty annotation under the first full high phase
            ui::textAt(sx, sy + sh + 3, strf("high %.0f%%  %s", pwmDuty * 100, ui::fmtSI(pwmDuty / pwmHz, "s", 1).c_str()), A_SIG, 1);
            ui::textAt(sx + sw - 90, sy + sh + 3, strf("low %s", ui::fmtSI((1 - pwmDuty) / pwmHz, "s", 1).c_str()), DIM, 1);
        } else {
            pinviz::trace(sx, sy, sw, sh, hist, sel, lv[sel] ? GOOD : A_SCOPE);
            ui::textAt(sx, sy + sh + 3, strf("last %.0f s", sw * 0.04f), DIM, 1);
            ui::textAt(sx + sw - 70, sy + sh + 3, String("level ") + (lv[sel] ? "HIGH" : "LOW"), lv[sel] ? GOOD : MUTED, 1);
        }
        // header diagram with every pin
        int dy = sy + sh + 15;
        if (dy + 26 <= cy + ch) {
            pinviz::strip(12, dy, sw, kinds, lv, sel);
        }
        ui::textAt(6, ui::BODY_Y + ui::BODY_H + 1 - 10, p.note.substring(0, 52), DIM, 1);
        hal::flush();
        Key key = hal::waitKey(40);
        if (ui::isBack(key)) break;
        if (key.code == K_UP) sel = (sel + n - 1) % n;
        if (key.code == K_DOWN) sel = (sel + 1) % n;
        if (key.code == K_RIGHT) { m[sel] = (m[sel] + 1) % 6; apply(sel); }
        if (key.code == K_LEFT) { m[sel] = (m[sel] + 5) % 6; apply(sel); }
        if (key.is(' ')) { if (m[sel] == 3) m[sel] = 4; else if (m[sel] == 4) m[sel] = 3; apply(sel); }
        if (key.is('z')) std::fill(edgeCount.begin(), edgeCount.end(), 0);
        if (key.is('f')) { pwmHz = constrain(ui::numInput("Soft PWM Hz (<= 5k)", pwmHz, A_SCOPE), 1.0f, 5000.0f); pwm::softUpdate(pwmHz, pwmDuty); }
        if (key.is('d')) { pwmDuty = constrain(ui::numInput("Duty % (1-99)", pwmDuty * 100, A_SCOPE), 1.0f, 99.0f) / 100; pwm::softUpdate(pwmHz, pwmDuty); }
    }
    pwm::softStop();
}

// =====================================================================
// Pin matrix: drive each probe pin in turn (HIGH against pull-downs, then LOW
// against pull-ups) and read the others, to find shorts, jumpers and stuck pins.
void appPinMatrix() {
    int n = std::min(pins::count(), 12);
    if (n < 2) { noHardware("Pin matrix", A_SCOPE, {"Needs at least two probe pins"}); return; }
    if (!ui::confirm("Drives each pin briefly. Unplug anything that must not be driven. Run the test?")) return;
    std::vector<std::vector<int>> mtx(n, std::vector<int>(n, 0)); // 2 = linked both ways, 1 = one level only
    std::vector<int> stuck(n, -1);                                // -1 ok, 0 stuck low, 1 stuck high
    for (int d = 0; d < n; d++) {
        std::vector<int> seen(n, 0);
        for (int pass = 0; pass < 2; pass++) {
            bool drive = pass == 0;
            for (int i = 0; i < n; i++) if (i != d) gpio::setMode(i, drive ? gpio::IN_PD : gpio::IN_PU);
            gpio::setMode(d, gpio::OUT, drive);
            delayMicroseconds(300);
            bool back = gpio::read(d);
            if (back != drive) stuck[d] = back;
            for (int i = 0; i < n; i++) if (i != d && gpio::read(i) == drive) seen[i]++;
        }
        for (int i = 0; i < n; i++) mtx[d][i] = seen[i];
        gpio::setMode(d, gpio::IN);
    }
    gpio::releaseAll();
    while (true) {
        ui::frame("Pin matrix", A_SCOPE, "r:run again  esc:back");
        int cell = std::min(20, (ui::W - 60) / n), x0 = 52, y0 = ui::BODY_Y + 30;
        ui::textAt(6, ui::BODY_Y, "row drives, column reads", MUTED, 1);
        for (int i = 0; i < n; i++) {
            String l = pins::at(i).label;
            ui::textAt(6, y0 + i * cell + cell / 2 - 4, l, TEXT, 1);
            // column headers drawn vertically compact: last 2 chars
            ui::textAt(x0 + i * cell + cell / 2 - 6, y0 - 12, l.substring(l.length() >= 2 ? l.length() - 2 : 0), TEXT, 1);
        }
        int links = 0;
        for (int r = 0; r < n; r++)
            for (int c = 0; c < n; c++) {
                int x = x0 + c * cell, y = y0 + r * cell;
                uint16_t col = r == c ? (stuck[r] >= 0 ? ERR : SURFACE2) : mtx[r][c] == 2 ? GOOD : mtx[r][c] == 1 ? WARN : SURFACE;
                canvas.fillRoundRect(x + 1, y + 1, cell - 2, cell - 2, 3, col);
                if (r != c && mtx[r][c] == 2 && r < c) links++;
            }
        int ly = y0 + n * cell + 8;
        canvas.fillRoundRect(6, ly, 10, 10, 2, GOOD); ui::textAt(20, ly + 1, "connected", MUTED, 1);
        canvas.fillRoundRect(90, ly, 10, 10, 2, WARN); ui::textAt(104, ly + 1, "one level only", MUTED, 1);
        canvas.fillRoundRect(204, ly, 10, 10, 2, ERR); ui::textAt(218, ly + 1, "stuck pin", MUTED, 1);
        String sum;
        for (int r = 0; r < n; r++)
            for (int c = r + 1; c < n; c++)
                if (mtx[r][c] == 2 && mtx[c][r] == 2) sum += pins::at(r).label + "-" + pins::at(c).label + " ";
        for (int r = 0; r < n; r++) if (stuck[r] >= 0) sum += pins::at(r).label + (stuck[r] ? " stuck HI " : " stuck LO ");
        ui::textAt(6, ly + 16, sum.isEmpty() ? String("no links between header pins") : sum.substring(0, 52), sum.isEmpty() ? GOOD : WARN, 1);
        if (sum.length() > 52) ui::textAt(6, ly + 27, sum.substring(52, 104), WARN, 1);
        (void)links;
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) return;
        if (k.is('r')) { appPinMatrix(); return; }
    }
}
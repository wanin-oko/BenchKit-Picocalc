#include "apps.h"
#include <atomic>
#include <fcntl.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>

using namespace theme;

// PWM output: a kernel PWM channel when the device tree routes one to the
// header (exact frequency, zero CPU), otherwise software PWM on a probe pin.
struct PwmOut {
    bool hw = false;
    pwm::Chan c{};
    int pin = -1;
    String name;
    bool start(double hz, double duty) { return hw ? pwm::hwStart(c, hz, duty) : pwm::softStart(pin, hz, duty); }
    void update(double hz, double duty) { if (hw) pwm::hwStart(c, hz, duty); else pwm::softUpdate(hz, duty); }
    void stop() { if (hw) pwm::hwStop(c); else pwm::softStop(); }
};
static bool pickPwm(const char *title, uint16_t accent, PwmOut &o, const char *pinLabel = "OUT") {
    auto hw = pwm::channels();
    std::vector<String> items;
    for (auto &c : hw) items.push_back("HW  " + c.name);
    items.push_back("Software PWM on a probe pin");
    int s = items.size() == 1 ? 0 : ui::listSelect(title, accent, items);
    if (s < 0) return false;
    if (s < (int)hw.size()) { o.hw = true; o.c = hw[s]; o.name = hw[s].name; return true; }
    static int p[1] = {0};
    const char *n[] = {pinLabel};
    if (!assignPins(title, accent, n, p, 1)) return false;
    o.pin = p[0];
    o.name = "soft " + pinName(p[0]);
    return true;
}

// =====================================================================
void appSigGen() {
    PwmOut o;
    if (!pickPwm("Signal generator", A_SIG, o)) return;
    static double hz = 1000, duty = 0.5;
    bool on = false;
    const double STEPS[] = {1, 10, 100, 1000, 10000};
    int st = 2;
    while (true) {
        ui::frame("Signal generator", A_SIG, "enter:on/off  l/r:freq  up/dn:duty  s:step  f:type  esc:back");
        ui::textAt(6, ui::BODY_Y, o.name + (o.hw ? "" : "  (jitter ~us, <= 5 kHz)"), MUTED, 1);
        ui::bigValue(6, ui::BODY_Y + 14, ui::W - 12, "Frequency", ui::fmtSI(hz, "Hz", 2), on ? A_SIG : MUTED);
        ui::bigValue(6, ui::BODY_Y + 72, 150, "Duty", String(duty * 100, 1) + " %", on ? A_SIG : MUTED);
        ui::bigValue(164, ui::BODY_Y + 72, 150, "Step", ui::fmtSI(STEPS[st], "Hz", 0), TEXT);
        // waveform preview
        int y = ui::BODY_Y + 140, x0 = 20, w = ui::W - 40, h = 40;
        for (int c = 0; c < 4; c++) {
            int xs = x0 + c * w / 4, xh = xs + (int)(w / 4 * duty), xe = xs + w / 4;
            canvas.drawFastHLine(xs, y, xh - xs, A_SIG);
            canvas.drawFastVLine(xh, y, h, A_SIG);
            canvas.drawFastHLine(xh, y + h, xe - xh, A_SIG);
            canvas.drawFastVLine(xe, y, h, A_SIG);
        }
        ui::centered(y + 56, on ? "OUTPUT ON" : "output off", on ? GOOD : DIM, 2);
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) break;
        bool ch = false;
        if (k.code == K_ENTER) { on = !on; if (on) o.start(hz, duty); else o.stop(); }
        if (k.code == K_RIGHT) { hz += STEPS[st]; ch = true; }
        if (k.code == K_LEFT) { hz = std::max(0.1, hz - STEPS[st]); ch = true; }
        if (k.code == K_UP) { duty = std::min(0.99, duty + 0.05); ch = true; }
        if (k.code == K_DOWN) { duty = std::max(0.01, duty - 0.05); ch = true; }
        if (k.is('s')) st = (st + 1) % 5;
        if (k.is('f')) { hz = ui::numInput("Frequency (1k, 38k ...)", hz, A_SIG); ch = true; }
        if (k.is('d')) { duty = constrain(ui::numInput("Duty %", duty * 100, A_SIG) / 100, 0.01, 0.99); ch = true; }
        if (ch && on) o.update(hz, duty);
    }
    if (on) o.stop();
}

// =====================================================================
void appServo() {
    PwmOut o;
    if (!pickPwm("Servo tester", A_SIG, o, "SIGNAL")) return;
    static int us = 1500;
    int lo = 500, hi = 2500;
    bool sweep = false;
    int dir = 10;
    o.start(50, us / 20000.0);
    while (true) {
        if (sweep) { us += dir; if (us >= hi || us <= lo) dir = -dir; o.update(50, us / 20000.0); }
        ui::frame("Servo tester", A_SIG, "l/r:move  c:center  s:sweep  [/]:limits  esc:back");
        ui::bigValue(6, ui::BODY_Y + 4, 150, "Pulse", String(us) + " us", A_SIG);
        ui::bigValue(164, ui::BODY_Y + 4, 150, "Angle", String((us - 500) * 180 / 2000) + " deg", A_SIG);
        int cx = ui::W / 2, cy = ui::BODY_Y + 200, r = 90;
        canvas.drawCircle(cx, cy, r, BORDER);
        canvas.fillRect(cx - r - 2, cy + 1, 2 * r + 4, r + 2, BG);
        float a = PI * (1 - (us - 500) / 2000.0f);
        canvas.drawLine(cx, cy, cx + (int)(r * cosf(a)), cy - (int)(r * sinf(a)), A_SIG);
        canvas.fillCircle(cx, cy, 5, A_SIG);
        ui::centered(cy + 14, o.name + "  50 Hz  range " + String(lo) + "-" + String(hi), MUTED, 1);
        hal::flush();
        Key k = hal::waitKey(sweep ? 20 : 0);
        if (ui::isBack(k)) break;
        int step = k.fn ? 100 : 10;
        if (k.code == K_RIGHT) us = std::min(hi, us + step);
        if (k.code == K_LEFT) us = std::max(lo, us - step);
        if (k.is('c')) us = 1500;
        if (k.is('s')) sweep = !sweep;
        if (k.is('[')) lo = (int)ui::numInput("Min pulse us", lo, A_SIG);
        if (k.is(']')) hi = (int)ui::numInput("Max pulse us", hi, A_SIG);
        if (k) o.update(50, us / 20000.0);
    }
    o.stop();
}

// =====================================================================
void appMotor() {
    static int p[2] = {0, 1};
    const char *n[] = {"IN1 (PWM)", "IN2 (DIR)"};
    if (!assignPins("DC motor", A_SIG, n, p, 2)) return;
    int speed = 0; // -100..100
    bool brake = false;
    auto apply = [&]() {
        pwm::softStop();
        if (brake) { gpio::setMode(p[0], gpio::OUT, 1); gpio::setMode(p[1], gpio::OUT, 1); return; }
        bool rev = speed < 0;
        gpio::setMode(p[1], gpio::OUT, rev);
        double d = abs(speed) / 100.0;
        // with IN2 high the bridge drives when IN1 is low, so invert the duty
        if (rev) d = 1 - d;
        if (d <= 0.001) gpio::setMode(p[0], gpio::OUT, 0);
        else if (d >= 0.999) gpio::setMode(p[0], gpio::OUT, 1);
        else pwm::softStart(p[0], 1000, d);
    };
    apply();
    while (true) {
        ui::frame("DC motor", A_SIG, "l/r:speed  0:stop  b:brake  esc:back");
        ui::bigValue(6, ui::BODY_Y + 4, ui::W - 12, brake ? "BRAKE" : speed == 0 ? "Stopped" : speed > 0 ? "Forward" : "Reverse", String(abs(speed)) + " %", brake ? ERR : A_SIG);
        int y = ui::BODY_Y + 80;
        canvas.fillRoundRect(20, y, ui::W - 40, 16, 8, SURFACE2);
        int mid = ui::W / 2, w = (ui::W / 2 - 22) * abs(speed) / 100;
        if (speed > 0) canvas.fillRoundRect(mid, y + 2, w, 12, 6, A_SIG);
        if (speed < 0) canvas.fillRoundRect(mid - w, y + 2, w, 12, 6, INFO);
        canvas.drawFastVLine(mid, y - 4, 24, TEXT);
        ui::centered(y + 40, "H-bridge (L298N, DRV8833, TB6612): IN1/IN2", MUTED, 1);
        ui::centered(y + 52, "1 kHz software PWM on IN1", DIM, 1);
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) break;
        int step = k.fn ? 25 : 5;
        if (k.code == K_RIGHT) { brake = false; speed = std::min(100, speed + step); apply(); }
        if (k.code == K_LEFT) { brake = false; speed = std::max(-100, speed - step); apply(); }
        if (k.is('0')) { brake = false; speed = 0; apply(); }
        if (k.is('b')) { brake = !brake; speed = 0; apply(); }
    }
    pwm::softStop();
}

// =====================================================================
void appStepper() {
    static int p[3] = {0, 1, 2};
    const char *n[] = {"STEP", "DIR", "EN (active low)"};
    if (!assignPins("Stepper", A_SIG, n, p, 3, true)) return;
    gpio::setMode(p[0], gpio::OUT, 0);
    gpio::setMode(p[1], gpio::OUT, 0);
    if (p[2] >= 0) gpio::setMode(p[2], gpio::OUT, 1);
    static float rate = 400;
    static int spr = 200 * 16;
    std::atomic<bool> run{false}, quit{false}, toTarget{false};
    std::atomic<int> dir{1};
    std::atomic<long> pos{0}, target{0};
    std::atomic<float> rateA{rate};
    // one worker for the whole session, joined before we return
    std::thread worker([&]() {
        sched_param sp{40};
        sched_setscheduler(0, SCHED_FIFO, &sp);
        while (!quit) {
            if (toTarget && pos == target) toTarget = false;
            if (!run && !toTarget) { delay(2); continue; }
            int d = toTarget ? (target > pos ? 1 : -1) : dir.load();
            gpio::write(p[1], d > 0);
            gpio::write(p[0], 1);
            delayMicroseconds(5);
            gpio::write(p[0], 0);
            pos += d;
            uint32_t us = (uint32_t)(1e6 / std::max(1.0f, rateA.load()));
            delayMicroseconds(us > 5 ? us - 5 : 1);
        }
    });
    auto spin = [&](bool start) { run = start; if (!start) toTarget = false; };
    bool enabled = true;
    if (p[2] >= 0) gpio::write(p[2], 0);
    while (true) {
        ui::frame("Stepper", A_SIG, "enter:run  r:reverse  g:goto  l/r:rate  e:enable  esc:back");
        ui::bigValue(6, ui::BODY_Y + 4, 150, "Position", String(pos.load()), A_SIG);
        ui::bigValue(164, ui::BODY_Y + 4, 150, "Rate", String(rateA.load(), 0) + "/s", A_SIG);
        ui::card(6, ui::BODY_Y + 64, ui::W - 12, 56);
        ui::kv(14, ui::BODY_Y + 72, ui::W - 28, "State", run ? (dir > 0 ? "running CW" : "running CCW") : toTarget ? String("moving to target") : String("idle"), run || toTarget ? GOOD : MUTED);
        ui::kv(14, ui::BODY_Y + 86, ui::W - 28, "Revolutions", String(pos.load() / (float)spr, 3) + "  (" + String(spr) + " steps/rev)");
        ui::kv(14, ui::BODY_Y + 100, ui::W - 28, "Driver", p[2] < 0 ? String("EN not wired") : enabled ? String("enabled") : String("disabled"), enabled ? TEXT : WARN);
        hal::flush();
        Key k = hal::waitKey(100);
        if (ui::isBack(k)) break;
        if (k.code == K_ENTER) spin(!run);
        if (k.is('r')) dir = -dir;
        if (k.code == K_RIGHT) rateA = std::min(20000.0f, rateA * 1.25f);
        if (k.code == K_LEFT) rateA = std::max(1.0f, rateA / 1.25f);
        if (k.is('z')) pos = 0;
        if (k.is('s')) spr = (int)ui::numInput("Steps per revolution", spr, A_SIG);
        if (k.is('g')) {
            target = (long)ui::numInput("Target position (steps)", pos, A_SIG);
            run = false;
            toTarget = true;
        }
        if (k.is('e') && p[2] >= 0) { enabled = !enabled; gpio::write(p[2], !enabled); }
    }
    quit = true;
    worker.join();
    if (p[2] >= 0) gpio::write(p[2], 1);
    rate = rateA;
}

// =====================================================================
// IR transmitter via the kernel LIRC device (gpio-ir-tx / pwm-ir-tx overlay).
void appIrTx() {
    String dev;
    for (auto &n : hal::listDir("/dev", "lirc")) dev = "/dev/" + n;
    if (dev.isEmpty()) {
        noHardware("IR transmitter", A_SIG, {"No /dev/lirc* transmitter.", "Add a gpio-ir-tx or pwm-ir-tx overlay on a", "header pin, IR LED via a transistor."});
        return;
    }
    int fd = open(dev.c_str(), O_RDWR);
    if (fd < 0) { ui::toast("cannot open " + dev, ERR); return; }
    uint32_t carrier = 38000;
    ioctl(fd, _IOW('i', 0x00000013, uint32_t), &carrier); // LIRC_SET_SEND_CARRIER
    static uint8_t addr = 0x00, cmd = 0x45;
    int sent = 0;
    auto sendNec = [&]() {
        std::vector<uint32_t> d = {9000, 4500};
        uint32_t v = addr | ((uint8_t)~addr << 8) | (cmd << 16) | ((uint8_t)~cmd << 24);
        for (int b = 0; b < 32; b++) { d.push_back(560); d.push_back((v >> b) & 1 ? 1690 : 560); }
        d.push_back(560);
        return write(fd, d.data(), d.size() * 4) > 0;
    };
    while (true) {
        ui::frame("IR transmitter", A_SIG, "enter:send  a:addr  c:cmd  up/dn:cmd+-  esc:back");
        ui::bigValue(6, ui::BODY_Y + 4, 150, "Address", "0x" + ui::hex2(addr), A_SIG);
        ui::bigValue(164, ui::BODY_Y + 4, 150, "Command", "0x" + ui::hex2(cmd), A_SIG);
        ui::centered(ui::BODY_Y + 80, "NEC, 38 kHz carrier via " + dev, MUTED, 1);
        ui::centered(ui::BODY_Y + 96, "sent " + String(sent), TEXT, 1);
        hal::flush();
        Key k = hal::waitKey();
        if (ui::isBack(k)) break;
        if (k.code == K_ENTER) { bool ok = sendNec(); sent += ok; ui::toast(ok ? "sent" : "send failed", ok ? GOOD : ERR, 300); }
        if (k.code == K_UP) cmd++;
        if (k.code == K_DOWN) cmd--;
        if (k.is('a')) { String s = ui::hex2(addr); if (ui::textInput("Address hex", s, 2, A_SIG)) addr = strtoul(s.c_str(), nullptr, 16); }
        if (k.is('c')) { String s = ui::hex2(cmd); if (ui::textInput("Command hex", s, 2, A_SIG)) cmd = strtoul(s.c_str(), nullptr, 16); }
    }
    close(fd);
}

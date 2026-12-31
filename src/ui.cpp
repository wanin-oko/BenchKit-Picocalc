#include "ui.h"
#include <ctime>
#include <unistd.h>

using namespace theme;

namespace ui {

String hex2(uint8_t b) { return strf("%02X", b); }
String hexList(const uint8_t *d, size_t n) {
    String s;
    for (size_t i = 0; i < n; i++) { if (i) s += ' '; s += hex2(d[i]); }
    return s;
}
String fmtSI(float v, const char *unit, int digits) {
    const char *p = "";
    float a = fabsf(v);
    if (a >= 1e6f) { v /= 1e6f; p = "M"; }
    else if (a >= 1e3f) { v /= 1e3f; p = "k"; }
    else if (a > 0 && a < 1e-6f) { v *= 1e9f; p = "n"; }
    else if (a > 0 && a < 1e-3f) { v *= 1e6f; p = "u"; }
    else if (a > 0 && a < 1.0f && unit[0] != 'V' && unit[0] != '%') { v *= 1e3f; p = "m"; }
    return String(v, digits) + " " + p + unit;
}

void textAt(int x, int y, const String &s, uint16_t col, uint8_t font, uint16_t bg) {
    setFontN(font);
    canvas.setTextDatum(TL_DATUM);
    if (bg == 0xFFFF) canvas.setTextColor(col);
    else canvas.setTextColor(col, bg);
    canvas.drawString(s, x, y);
    setFontN(1);
}
void centered(int y, const String &s, uint16_t col, uint8_t font) {
    setFontN(font);
    canvas.setTextDatum(TC_DATUM);
    canvas.setTextColor(col);
    canvas.drawString(s, W / 2, y);
    canvas.setTextDatum(TL_DATUM);
    setFontN(1);
}

void statusIcons(int xr) {
    // clock
    time_t t = time(nullptr);
    char hm[8];
    strftime(hm, sizeof hm, "%H:%M", localtime(&t));
    int x = xr - 30;
    textAt(x, 8, hm, MUTED, 1);
    // battery
    int pct = hal::batteryPercent();
    int bx = x - 30, by = 7;
    canvas.drawRoundRect(bx, by, 22, 11, 2, MUTED);
    canvas.fillRect(bx + 22, by + 3, 2, 5, MUTED);
    if (pct >= 0) {
        uint16_t bc = hal::charging() ? INFO : pct > 40 ? GOOD : pct > 15 ? WARN : ERR;
        canvas.fillRect(bx + 2, by + 2, std::max(1, 18 * pct / 100), 7, bc);
    } else textAt(bx + 8, by + 2, "?", MUTED, 1);
    // network link (USB gadget Ethernet; the Lyra has no radio). Checked every 2 s.
    static uint32_t tNet = 0;
    static bool net = false;
    if (!tNet || millis() - tNet > 2000) { net = !hal::ipAddress().isEmpty(); tNet = millis(); }
    int nx = bx - 18;
    uint16_t nc = net ? INFO : DIM;
    canvas.drawRect(nx, by + 1, 5, 5, nc);      // two linked nodes
    canvas.drawRect(nx + 9, by + 5, 5, 5, nc);
    canvas.drawLine(nx + 4, by + 4, nx + 10, by + 6, nc);
    if (net) { canvas.fillRect(nx + 1, by + 2, 3, 3, nc); canvas.fillRect(nx + 10, by + 6, 3, 3, nc); }
}

void header(const char *title, uint16_t accent) {
    canvas.fillRect(0, 0, W, HEAD, SURFACE);
    canvas.fillRect(0, HEAD - 1, W, 1, BORDER);
    canvas.fillRoundRect(5, 5, 4, 14, 2, accent);
    String t = title;
    if (t.length() > 17) t = t.substring(0, 17);
    textAt(14, 4, t, TEXT, 2);
    statusIcons(W - 4);
}

void footer(const char *hints) {
    int y = H - FOOT;
    canvas.fillRect(0, y, W, FOOT, SURFACE);
    canvas.fillRect(0, y, W, 1, BORDER);
    if (!hints) return;
    int x = 4;
    String s(hints);
    int i = 0;
    while (i < s.length() && x < W - 10) {
        int sp = s.indexOf("  ", i);
        String tok = s.substring(i, sp < 0 ? s.length() : sp);
        i = sp < 0 ? s.length() : sp + 2;
        int c = tok.indexOf(':');
        String k = c > 0 ? tok.substring(0, c) : tok, v = c > 0 ? tok.substring(c + 1) : "";
        int kw = k.length() * 6 + 6;
        if (x + kw + v.length() * 6 > W - 2) break;
        canvas.fillRoundRect(x, y + 4, kw, 11, 3, SURFACE2);
        textAt(x + 3, y + 6, k, TEXT, 1);
        x += kw + 3;
        textAt(x, y + 6, v, MUTED, 1);
        x += v.length() * 6 + 8;
    }
}

void frame(const char *title, uint16_t accent, const char *hints) {
    canvas.fillSprite(BG);
    header(title, accent);
    footer(hints);
}

void bar(int x, int y, int w, int h, float f, uint16_t color) {
    f = constrain(f, 0.0f, 1.0f);
    canvas.fillRoundRect(x, y, w, h, h / 2, SURFACE2);
    int fw = (int)((w - 2) * f);
    if (fw > 0) canvas.fillRoundRect(x + 1, y + 1, std::max(fw, h - 2), h - 2, (h - 2) / 2, color);
}
void pill(int x, int y, const char *t, uint16_t bg, uint16_t fg) {
    int w = strlen(t) * 6 + 10;
    canvas.fillRoundRect(x, y, w, 13, 6, bg);
    textAt(x + 5, y + 3, t, fg, 1);
}
void card(int x, int y, int w, int h, uint16_t border) {
    canvas.fillRoundRect(x, y, w, h, 6, SURFACE);
    canvas.drawRoundRect(x, y, w, h, 6, border);
}
void bigValue(int x, int y, int w, const char *label, const String &value, uint16_t color) {
    card(x, y, w, 52);
    textAt(x + 8, y + 6, label, MUTED, 1);
    String v = value;
    int maxc = (w - 16) / 18;
    textAt(x + 8, y + 20, v.length() > maxc ? v.substring(0, maxc) : v, color, v.length() > maxc ? 2 : 3);
}
void kv(int x, int y, int w, const char *k, const String &v, uint16_t vc) {
    textAt(x, y, k, MUTED, 1);
    setFontN(1);
    canvas.setTextDatum(TR_DATUM);
    canvas.setTextColor(vc);
    canvas.drawString(v, x + w, y);
    canvas.setTextDatum(TL_DATUM);
}

void graph(int x, int y, int w, int h, const std::vector<float> &v, float lo, float hi, uint16_t color, bool grid) {
    canvas.fillRect(x, y, w, h, rgb(6, 9, 12));
    canvas.drawRect(x, y, w, h, BORDER);
    if (grid) {
        for (int i = 1; i < 4; i++) canvas.drawFastHLine(x + 1, y + h * i / 4, w - 2, rgb(24, 30, 38));
        for (int i = 1; i < 8; i++) canvas.drawFastVLine(x + w * i / 8, y + 1, h - 2, rgb(24, 30, 38));
    }
    if (v.empty()) return;
    if (lo >= hi) {
        lo = 1e30f; hi = -1e30f;
        for (float f : v) if (!std::isnan(f)) { lo = std::min(lo, f); hi = std::max(hi, f); }
        if (lo > hi) return;
        float pad = (hi - lo) * 0.1f + 1e-6f;
        lo -= pad; hi += pad;
    }
    int px = -1, py = 0;
    size_t n = v.size();
    for (size_t i = 0; i < n; i++) {
        if (std::isnan(v[i])) { px = -1; continue; }
        int xx = x + 1 + (int)((w - 3) * (n == 1 ? 0 : (float)i / (n - 1)));
        int yy = y + h - 2 - (int)((h - 3) * constrain((v[i] - lo) / (hi - lo), 0.0f, 1.0f));
        if (px >= 0) canvas.drawLine(px, py, xx, yy, color);
        else canvas.drawPixel(xx, yy, color);
        px = xx; py = yy;
    }
    textAt(x + 3, y + 2, String(hi, 2), DIM, 1);
    textAt(x + 3, y + h - 10, String(lo, 2), DIM, 1);
}

void help(const char *title, uint16_t accent, const std::vector<const char *> &lines) {
    int top = 0;
    const int rows = (BODY_H - 8) / 11;
    while (true) {
        frame(title, accent, "any:close  up/dn:scroll");
        canvas.fillRoundRect(4, BODY_Y, W - 8, BODY_H, 6, SURFACE);
        for (int i = 0; i < rows && top + i < (int)lines.size(); i++) {
            const char *l = lines[top + i];
            uint16_t c = (l[0] == '!') ? WARN : (l[0] == '#') ? accent : TEXT;
            textAt(12, BODY_Y + 6 + i * 11, (l[0] == '!' || l[0] == '#') ? l + 1 : l, c, 1);
        }
        hal::flush();
        Key k = hal::waitKey();
        if (k.code == K_DOWN && top + rows < (int)lines.size()) top++;
        else if (k.code == K_UP && top > 0) top--;
        else return;
    }
}

void message(const char *title, uint16_t accent, const std::vector<String> &lines) {
    frame(title, accent, "any:close");
    for (size_t i = 0; i < lines.size() && i < 26; i++) textAt(8, BODY_Y + 4 + i * 10, lines[i], i == 0 ? TEXT : MUTED, 1);
    hal::flush();
    hal::waitKey();
}

bool textInput(const char *prompt, String &value, int maxLen, uint16_t accent) {
    String v = value;
    while (true) {
        frame(prompt, accent, "enter:done  bksp:erase  esc:cancel");
        card(6, 110, W - 12, 34, accent);
        String shown = v.length() > 48 ? v.substring(v.length() - 48) : v;
        textAt(14, 123, shown, TEXT, 1);
        if (millis() % 1000 < 550) canvas.fillRect(14 + shown.length() * 6, 121, 2, 11, accent);
        textAt(8, 152, String(v.length()) + "/" + maxLen, MUTED, 1);
        hal::flush();
        Key k = hal::waitKey(250);
        if (!k) continue;
        if (k.code == K_ENTER) { value = v; return true; }
        if (k.code == K_BACK) return false;
        if (k.code == K_DEL) { if (v.length()) v.remove(v.length() - 1); continue; }
        if (k.ch && v.length() < maxLen) v += k.ch;
    }
}

float numInput(const char *prompt, float fallback, uint16_t accent) {
    String s;
    if (!textInput(prompt, s, 16, accent)) return fallback;
    s.trim();
    if (!s.length()) return fallback;
    float mult = 1;
    for (int i = 0; i < s.length(); i++) { // SI suffixes: 4k7, 10k, 1M, 100n, 2u2
        char c = s[i];
        float m = c == 'k' || c == 'K' ? 1e3f : c == 'M' ? 1e6f : c == 'm' ? 1e-3f : c == 'u' ? 1e-6f : c == 'n' ? 1e-9f : c == 'p' ? 1e-12f : 0;
        if (m != 0) { mult = m; s.setCharAt(i, '.'); break; }
    }
    float v = s.toFloat() * mult;
    return v > 0 ? v : fallback;
}

bool confirm(const char *msg, uint16_t accent) {
    // short messages in the large font, longer ones word-wrapped to fit the box
    String m = msg;
    std::vector<String> lines;
    bool big = m.length() <= 22;
    const int maxc = big ? 22 : 44;
    while (m.length()) {
        if ((int)m.length() <= maxc) { lines.push_back(m); break; }
        int cut = maxc;
        while (cut > 0 && m[cut] != ' ') cut--;
        if (cut == 0) cut = maxc;
        String l = m.substring(0, cut);
        l.trim();
        lines.push_back(l);
        m = m.substring(cut);
        m.trim();
    }
    if (lines.size() > 6) lines.resize(6);
    int lh = big ? 18 : 11, h = 44 + (int)lines.size() * lh, y = (H - h) / 2;
    canvas.fillRoundRect(20, y, W - 40, h, 8, SURFACE2);
    canvas.drawRoundRect(20, y, W - 40, h, 8, accent);
    for (size_t i = 0; i < lines.size(); i++) centered(y + 14 + (int)i * lh, lines[i], TEXT, big ? 2 : 1);
    centered(y + h - 18, "enter = yes   esc = no", MUTED, 1);
    hal::flush();
    while (true) {
        Key k = hal::waitKey();
        if (k.code == K_ENTER || k.is('y')) return true;
        if (isBack(k) || k.is('n')) return false;
    }
}

void toast(const String &msg, uint16_t color, uint32_t ms) {
    String m = msg.length() > 48 ? msg.substring(0, 48) : msg;
    int w = std::min(W - 16, m.length() * 6 + 24);
    int x = (W - w) / 2;
    canvas.fillRoundRect(x, 144, w, 26, 7, SURFACE2);
    canvas.drawRoundRect(x, 144, w, 26, 7, color);
    textAt(x + 12, 153, m, color, 1);
    hal::flush();
    if (ms) delay(ms);
}

int listSelect(const char *title, uint16_t accent, const std::vector<String> &items, int sel) {
    if (items.empty()) return -1;
    const int rowH = 18, rows = BODY_H / rowH;
    int top = 0;
    sel = constrain(sel, 0, (int)items.size() - 1);
    while (true) {
        if (sel < top) top = sel;
        if (sel >= top + rows) top = sel - rows + 1;
        frame(title, accent, "enter:select  up/dn:move  esc:back");
        for (int i = 0; i < rows && top + i < (int)items.size(); i++) {
            int y = BODY_Y + i * rowH;
            bool s = top + i == sel;
            if (s) {
                canvas.fillRoundRect(4, y, W - 14, rowH - 2, 4, SURFACE2);
                canvas.fillRoundRect(4, y + 4, 3, rowH - 10, 1, accent);
            }
            textAt(12, y + 4, items[top + i].substring(0, 49), s ? TEXT : MUTED, 1);
        }
        if (items.size() > (size_t)rows) {
            int th = std::max(10, (int)(BODY_H * rows / items.size()));
            int ty = BODY_Y + (BODY_H - th) * top / std::max<int>(1, items.size() - rows);
            canvas.fillRoundRect(W - 6, ty, 3, th, 1, BORDER);
        }
        hal::flush();
        Key k = hal::waitKey();
        int n = items.size();
        if (k.code == K_UP) sel = (sel + n - 1) % n;
        else if (k.code == K_DOWN) sel = (sel + 1) % n;
        else if (k.code == K_PGUP) sel = std::max(0, sel - rows);
        else if (k.code == K_PGDN) sel = std::min(n - 1, sel + rows);
        else if (k.code == K_ENTER || k.code == K_RIGHT) return sel;
        else if (isBack(k) || k.code == K_LEFT) return -1;
    }
}

void LogView::add(const String &s, uint16_t c) {
    if (s.length() == 0) lines.push_back({"", c});
    for (int i = 0; i < s.length(); i += cols) lines.push_back({s.substring(i, i + cols), c});
    if (lines.size() > maxLines) lines.erase(lines.begin(), lines.begin() + (lines.size() - maxLines));
}
void LogView::draw(int x, int y, int w, int h) {
    int rows = h / LINE;
    int n = lines.size();
    int end = n - scroll;
    int start = std::max(0, end - rows);
    for (int i = start, r = 0; i < end; i++, r++) textAt(x, y + r * LINE, lines[i].s, lines[i].c, 1);
    if (scroll) pill(W - 64, y, "SCROLL", WARN);
}
bool LogView::handleScroll(const Key &k) {
    int mx = std::max<int>(0, lines.size() - 1);
    if ((k.fn && k.code == K_UP) || k.code == K_PGUP) { scroll = std::min(scroll + (k.code == K_PGUP ? 20 : 3), mx); return true; }
    if ((k.fn && k.code == K_DOWN) || k.code == K_PGDN) { scroll = std::max(0, scroll - (k.code == K_PGDN ? 20 : 3)); return true; }
    if (k.code == K_HOME) { scroll = mx; return true; }
    if (k.code == K_END) { scroll = 0; return true; }
    return false;
}

} // namespace ui

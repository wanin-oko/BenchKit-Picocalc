// Minimal HTTP server: live screen mirror, remote keyboard, log downloads.
#include "apps.h"
#include <atomic>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>

namespace web {
static std::atomic<bool> on{false};
static int ls = -1, gport = 0;
static std::thread th;

static const char *PAGE = R"HTML(<!doctype html><html><head><meta name=viewport content="width=device-width">
<title>BenchKit Lyra</title><style>body{background:#0a0d12;color:#e8ecf2;font-family:sans-serif;text-align:center}
img{width:640px;max-width:96vw;image-rendering:pixelated;border:1px solid #303a48;border-radius:8px}
button{background:#222a36;color:#e8ecf2;border:1px solid #303a48;border-radius:6px;padding:8px 12px;margin:3px;font-size:15px}
a{color:#50aaff}</style></head><body><h3>BenchKit on PicoCalc</h3><img id=s src="/screen.bmp"><div>
<button onclick="k('up')">&uarr;</button><button onclick="k('down')">&darr;</button><button onclick="k('left')">&larr;</button>
<button onclick="k('right')">&rarr;</button><button onclick="k('enter')">Enter</button><button onclick="k('esc')">Esc</button>
<button onclick="k('f1')">F1 help</button></div><p>Click the page and type: keys go to the PicoCalc. <a href="/files/">Logs and captures</a></p>
<script>function k(c){fetch('/key?k='+encodeURIComponent(c))}
document.addEventListener('keydown',e=>{const m={ArrowUp:'up',ArrowDown:'down',ArrowLeft:'left',ArrowRight:'right',Enter:'enter',Escape:'esc',Backspace:'del',Tab:'tab',F1:'f1',PageUp:'pgup',PageDown:'pgdn',Home:'home',End:'end'};
let c=m[e.key]||(e.key.length==1?e.key:null);if(c){e.preventDefault();k((e.shiftKey&&m[e.key]?'S':'')+c)}});
setInterval(()=>{let i=new Image();i.onload=()=>{document.getElementById('s').src=i.src};i.src='/screen.bmp?'+Date.now()},400);</script></body></html>)HTML";

static void reply(int c, const char *status, const char *type, const void *body, size_t n) {
    String h = strf("HTTP/1.0 %s\r\nContent-Type: %s\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", status, type, (unsigned)n);
    send(c, h.c_str(), h.length(), MSG_NOSIGNAL);
    const char *p = (const char *)body;
    while (n) { ssize_t w = send(c, p, n, MSG_NOSIGNAL); if (w <= 0) break; p += w; n -= w; }
}
static String urlDecode(const String &s) {
    String o;
    for (int i = 0; i < s.length(); i++) {
        if (s[i] == '%' && i + 2 < s.length()) { o += (char)strtol(s.substring(i + 1, i + 3).c_str(), nullptr, 16); i += 2; }
        else if (s[i] == '+') o += ' ';
        else o += s[i];
    }
    return o;
}
static void handle(int c) {
    char buf[2048];
    ssize_t n = recv(c, buf, sizeof buf - 1, 0);
    if (n <= 0) return;
    buf[n] = 0;
    String req = buf;
    int sp = req.indexOf(' '), sp2 = req.indexOf(' ', sp + 1);
    String path = req.substring(sp + 1, sp2);
    if (path == "/" || path.startsWith("/index")) { reply(c, "200 OK", "text/html", PAGE, strlen(PAGE)); return; }
    if (path.startsWith("/screen.bmp")) { auto b = hal::frameBMP(); reply(c, "200 OK", "image/bmp", b.data(), b.size()); return; }
    if (path.startsWith("/key?k=")) {
        String k = urlDecode(path.substring(7));
        Key key;
        if (k.startsWith("S") && k.length() > 1) { key.fn = true; k = k.substring(1); }
        if (k == "up") key.code = K_UP;
        else if (k == "down") key.code = K_DOWN;
        else if (k == "left") key.code = K_LEFT;
        else if (k == "right") key.code = K_RIGHT;
        else if (k == "enter") key.code = K_ENTER;
        else if (k == "esc") key.code = K_BACK;
        else if (k == "del") key.code = K_DEL;
        else if (k == "tab") key.code = K_TAB;
        else if (k == "f1") key.code = K_F1;
        else if (k == "pgup") key.code = K_PGUP;
        else if (k == "pgdn") key.code = K_PGDN;
        else if (k == "home") key.code = K_HOME;
        else if (k == "end") key.code = K_END;
        else if (k.length() == 1) { key.code = (uint8_t)k[0]; key.ch = k[0]; key.fn = false; }
        if (key) hal::injectKey(key);
        reply(c, "200 OK", "text/plain", "ok", 2);
        return;
    }
    if (path.startsWith("/files/")) {
        String rel = urlDecode(path.substring(7));
        if (rel.indexOf("..") >= 0) { reply(c, "403 Forbidden", "text/plain", "no", 2); return; }
        String full = hal::dataDir() + "/" + rel;
        struct stat st;
        if (stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            String html = "<html><body style='font-family:monospace;background:#0a0d12;color:#e8ecf2'><h3>/" + rel + "</h3>";
            for (auto &e : hal::listDir(full)) {
                String p = rel.isEmpty() || rel.endsWith("/") ? rel + e : rel + "/" + e;
                html += "<a style='color:#50aaff' href='/files/" + p + "'>" + e + "</a><br>";
            }
            html += "</body></html>";
            reply(c, "200 OK", "text/html", html.c_str(), html.length());
            return;
        }
        FILE *f = fopen(full.c_str(), "rb");
        if (!f) { reply(c, "404 Not Found", "text/plain", "not found", 9); return; }
        std::string data;
        char b[8192];
        size_t r;
        while ((r = fread(b, 1, sizeof b, f)) > 0 && data.size() < (64u << 20)) data.append(b, r);
        fclose(f);
        const char *type = rel.endsWith(".bmp") ? "image/bmp" : rel.endsWith(".csv") || rel.endsWith(".txt") || rel.endsWith(".conf") ? "text/plain" : "application/octet-stream";
        reply(c, "200 OK", type, data.data(), data.size());
        return;
    }
    if (path.startsWith("/api/status")) {
        String j = strf("{\"battery\":%d,\"volts\":%.3f,\"cpu_temp\":%.1f,\"ip\":\"%s\"}", hal::batteryPercent(), hal::batteryVolts(), hal::cpuTempC(), hal::ipAddress().c_str());
        reply(c, "200 OK", "application/json", j.c_str(), j.length());
        return;
    }
    reply(c, "404 Not Found", "text/plain", "not found", 9);
}

bool start(int port) {
    if (on) return true;
    ls = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (bind(ls, (sockaddr *)&a, sizeof a) || listen(ls, 8)) { close(ls); ls = -1; return false; }
    gport = port;
    on = true;
    th = std::thread([]() {
        while (on) {
            pollfd p{ls, POLLIN, 0};
            if (poll(&p, 1, 200) <= 0) continue;
            int c = accept(ls, nullptr, nullptr);
            if (c < 0) continue;
            timeval tv{2, 0};
            setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            handle(c);
            close(c);
        }
    });
    return true;
}
void stop() {
    if (!on) return;
    on = false;
    if (th.joinable()) th.join();
    close(ls);
    ls = -1;
}
bool running() { return on; }
int port() { return gport; }
} // namespace web

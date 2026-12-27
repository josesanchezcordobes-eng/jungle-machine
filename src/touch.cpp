#include "touch.hpp"
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace touch {
namespace {
const int NOTE = 0x53;
const long AFTER = 2000;                   // ms after a touch in which the display may still show the value, not the name
}

// "FX" in the display's 5 x 7 capitals, wherever it starts: an F (full left side, ink on top, nothing at the bottom right),
// a gap, an X (its corners and its centre, the same seen in a mirror)
bool starts_fx(const uint8_t *a, const uint8_t *b) {
    uint16_t c[128], all = 0;
    for (int x = 0; x < 128; x++) { c[x] = (uint16_t)(a[x] | b[x] << 8); all |= c[x]; }
    if (!all) return false;
    int top = 0, bot = 15, x = 0;
    while (!(all >> top & 1)) top++;
    while (!(all >> bot & 1)) bot--;
    const int h = bot - top;
    if (h < 5 || h > 9) return false;      // the value is in larger figures
    while (!c[x]) x++;
    auto ink = [&](int col, int row) { return col < 128 && (c[col] >> (top + row) & 1); };
    auto wide = [&](int from) { int w = 0; while (from + w < 128 && c[from + w]) w++; return w; };
    const uint16_t full = (uint16_t)(((1 << (h + 1)) - 1) << top);
    const int fw = wide(x);
    if (fw < 4 || fw > 6 || c[x] != full) return false;
    for (int i = 1; i < fw; i++) if (ink(x + i, h) || (i < fw - 1 && !ink(x + i, 0))) return false;
    bool bar = false;
    for (int r = 2; r <= h - 2; r++) bar |= ink(x + 1, r) && ink(x + 2, r);
    if (!bar) return false;
    x += fw;
    int gap = 0;
    while (x < 128 && !c[x]) { x++; gap++; }
    if (gap < 1 || gap > 3 || x >= 128) return false;
    const int w = wide(x);
    if (w < 5 || w > 7) return false;
    for (int i = 0; i < w / 2; i++) if (c[x + i] != c[x + w - 1 - i]) return false;
    return ink(x, 0) && ink(x, h) && !ink(x, h / 2) && ink(x + w / 2, h / 2) && !ink(x + w / 2, 0) && !ink(x + w / 2, h);
}

void Surface::in(const uint8_t *d, size_t n, long ms) {
    for (size_t i = 0; i + 4 <= n; i += 4) {
        const int cin = d[i] & 15, k = d[i + 2] - NOTE;
        if ((cin != 8 && cin != 9) || (d[i + 1] != 0x90 && d[i + 1] != 0x80) || k < 0 || k >= KNOBS) continue;
        if (d[i + 1] == 0x90 && d[i + 3]) { down |= 1u << k; any = true; } else down &= ~(1u << k);
        last[k] = ms;
    }
}

void Surface::out(const uint8_t *d, size_t n, long ms) {
    for (size_t i = 0; i + 4 <= n; i += 4) {
        const int cable = d[i] >> 4, cin = d[i] & 15;
        int len = cin == 4 || cin == 7 ? 3 : cin == 6 ? 2 : cin == 5 ? 1 : 0;
        if (!len || (cin == 5 && d[i + 1] != 0xF7)) continue;
        uint8_t *m = sx[cable]; size_t &at = sn[cable];
        for (int j = 1; j <= len; j++) {
            const uint8_t x = d[i + j];
            if (x == 0xF0) at = 0;
            else if (x == 0xF7) { msg = m; mlen = at; pixels(ms); at = 0; }
            else if (at < sizeof sx[0]) m[at++] = x;
        }
    }
}

// 47 7F 40 0B <len> <len> <display> <page from> <to> <column from> <to> <bytes of 8 rows, packed in sevens, high bit first>
void Surface::pixels(long ms) {
    if (mlen < 11 || msg[0] != 0x47 || msg[2] != 0x40 || msg[3] != 0x0B) return;
    const int k = msg[6], y0 = msg[7], y1 = msg[8], x0 = msg[9], x1 = msg[10];
    if (k >= KNOBS || y1 > 3 || y0 > y1 || x0 > x1 || x1 > 127) return;
    uint32_t acc = 0; int bits = 0; size_t at = 11;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        while (bits < 8) { if (at >= mlen) return; acc = acc << 7 | (msg[at++] & 127); bits += 7; }
        bits -= 8;
        px[k][y][x] = (uint8_t)(acc >> bits);
    }
    if (y0 > 1) return;                    // only the bar under the name
    const bool is = starts_fx(px[k][0], px[k][1]), touched = (down >> k & 1) || ms - last[k] < AFTER;
    if (is) fx |= 1u << k; else if (!touched) fx &= ~(1u << k);
    if (!touched) redraw++;
}

// ---- the reader ----
namespace {
std::mutex mx;
int users = 0;
std::thread *th = nullptr;               // a pointer: a host that exits without closing the plugin must not end in terminate()
std::atomic<bool> quit{false}, any{false}, learnt{false};
std::atomic<uint32_t> adown{0}, afx{0}, events{0}, lost{0};

long now_ms() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long)(t.tv_sec % 1000000) * 1000 + t.tv_nsec / 1000000; }

int number(const std::string &p, int base) {
    int v = -1;
    if (FILE *f = std::fopen(p.c_str(), "r")) { char t[16] = ""; if (std::fgets(t, sizeof t, f)) v = (int)std::strtol(t, nullptr, base); std::fclose(f); }
    return v;
}
bool find(int &bus, int &dev) {            // the Force's surface: 09e8:0040
    const std::string root = "/sys/bus/usb/devices/";
    bool ok = false;
    if (DIR *h = opendir(root.c_str())) {
        while (dirent *e = readdir(h)) {
            const std::string d = root + e->d_name + "/";
            if (e->d_name[0] == '.' || number(d + "idVendor", 16) != 0x09e8 || number(d + "idProduct", 16) != 0x0040) continue;
            bus = number(d + "busnum", 10); dev = number(d + "devnum", 10);
            ok = bus >= 0 && dev >= 0;
        }
        closedir(h);
    }
    return ok;
}

struct Head { uint64_t id; uint8_t type, xfer, ep, dev; uint16_t bus; char setup, data; int64_t sec; int32_t usec, status; uint32_t len, cap; uint8_t s[8]; };
static_assert(sizeof(Head) == 48, "usbmon header");

static bool ours(const Head &h, int dev) { return h.dev == dev && !h.data && (h.xfer == 3 || h.xfer == 1); }
void feed(Surface *s, const Head &h, const uint8_t *d, size_t n) {
    if ((h.ep & 0x80) && h.type == 'C') s->in(d, n, now_ms());
    else if (!(h.ep & 0x80) && h.type == 'S') s->out(d, n, now_ms());
}
uint32_t drawn = 0;
void publish(const Surface *s) {
    if (s->redraw != drawn) { drawn = s->redraw; learnt = false; }
    afx = s->fx; adown = s->down;
    if (s->any) any = true;
}

// Sound cards and disks share the bus, so there may be thousands of events a second, megabytes of them. They stay in the kernel's
// ring, seen through mmap: every 4 ms their headers are walked and only the surface's own bytes are read.
struct Fetch { uint32_t *off; uint32_t want, flush; };
struct Stats { uint32_t queued, dropped; };
bool ring(int fd, int dev, Surface *s) {   // false: this kernel can't
    ioctl(fd, _IO(0x92, 4), 1200 * 1024);  // as large as it gets
    const int size = ioctl(fd, _IO(0x92, 5));
    if (size <= 0) return false;
    void *m = mmap(nullptr, size, PROT_READ, MAP_SHARED, fd, 0);
    if (m == MAP_FAILED) return false;
    const uint8_t *base = static_cast<const uint8_t *>(m);
    std::vector<uint32_t> off(512);
    uint32_t done = 0;
    bool ok = true;
    int bad = 0;
    while (!quit) {
        Fetch f = {off.data(), (uint32_t)off.size(), done};
        const int r = ioctl(fd, _IOWR(0x92, 7, Fetch), &f);
        done = 0;                          // those are given back
        if (r < 0) {
            if (errno != EAGAIN && errno != EINTR && ++bad > 50) { ok = any; break; }
            usleep(4000);
            continue;
        }
        bad = 0;
        for (uint32_t i = 0; i < f.want && i < off.size(); i++) {
            Head h;
            if (off[i] + 64 > (uint32_t)size) continue;
            std::memcpy(&h, base + off[i], sizeof h);
            if (h.type != '@' && ours(h, dev) && h.cap <= (uint32_t)size - off[i] - 64) feed(s, h, base + off[i] + 64, h.cap);
            events++;
        }
        done = f.want;
        Stats t = {0, 0};
        if (!ioctl(fd, _IOR(0x92, 3, Stats), &t) && t.dropped) { lost += t.dropped; s->down = 0; }   // it may have been a finger going up
        publish(s);
        if (f.want < off.size()) usleep(4000);
    }
    munmap(m, size);
    return ok;
}

void stream(int fd, int dev, Surface *s) {   // the plain way, an event a read
    std::vector<uint8_t> b(sizeof(Head) + (1 << 17));
    while (!quit) {
        pollfd p = {fd, POLLIN, 0};
        const int r = ::poll(&p, 1, 100);
        if (r <= 0) { if (r < 0) usleep(20000); continue; }
        if (!(p.revents & POLLIN)) break;
        const ssize_t n = ::read(fd, b.data(), b.size());
        if (n < 0) { usleep(20000); continue; }
        if (n == 0) break;
        for (size_t at = 0; at + sizeof(Head) <= (size_t)n;) {
            Head h;
            std::memcpy(&h, b.data() + at, sizeof h);
            at += sizeof h;
            const size_t len = h.cap < n - at ? h.cap : n - at;
            if (ours(h, dev)) feed(s, h, b.data() + at, len);
            at += len;
        }
        publish(s);
    }
}

void reader() {
    int bus = 0, dev = 0, fd = -1;
    bool file = false;
#ifdef TOUCH_TEST                          // events from a file or a pipe, in the monitor's own format
    if (const char *t = std::getenv("TOUCH_TEST")) { fd = ::open(t, O_RDONLY | O_CLOEXEC); dev = 5; file = fd >= 0; }
#endif
    if (fd < 0) {
        if (!find(bus, dev)) return;
        const std::string n = std::to_string(bus);
        fd = ::open(("/dev/usbmon" + n).c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0) return;
    }
    Surface *s = new Surface();
    drawn = 0;
    if (file || !ring(fd, dev, s)) stream(fd, dev, s);
    adown = 0; any = false;                // no news any more: nothing may stay held
    delete s;
    ::close(fd);
}
}

void open() {
    std::lock_guard<std::mutex> l(mx);
    if (users++) return;
    quit = false;
    try { th = new std::thread(reader); } catch (...) { th = nullptr; }
}
void close() {
    std::lock_guard<std::mutex> l(mx);
    if (--users) return;
    quit = true;
    if (th) { th->join(); delete th; th = nullptr; }
    adown = 0; afx = 0; any = false; learnt = false;
}
bool seen() { return any; }
uint32_t seen_events() { return events; }
uint32_t lost_events() { return lost; }
uint32_t names() { return afx; }
uint32_t down() { return adown; }
uint32_t held() { return learnt || __builtin_popcount(afx) >= 6 ? adown.load() : 0; }
void moved(int k) { if (adown >> k & 1) learnt = true; }
}

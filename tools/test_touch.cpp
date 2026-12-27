// Q-Links 9-16 without a Force: a made-up USB monitor feeds the plugin what the surface and MPC would say.
// g++ -std=gnu++17 -DTOUCH_TEST -Isrc -I<open mpc>/wrapper src/*.cpp tools/test_touch.cpp -lpthread ; a.out <breaks folder>
extern "C" {
#include "engine.h"
int mpc_engine_changed(void *, char *, int);
}
#include "touch.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>
typedef std::vector<uint8_t> B;
static int fails = 0;
#define CK(c) do { const bool ok_ = (c); std::printf("%s %s\n", ok_ ? "ok  " : "FAIL", #c); fails += !ok_; } while (0)
static void nap(int m) { static const int k = std::getenv("SLOW") ? std::atoi(std::getenv("SLOW")) : 1; std::this_thread::sleep_for(std::chrono::milliseconds(m * (m < 2000 ? k : 1))); }
// 5 x 7 capitals, a row a string
static const std::map<char, std::vector<std::string>> FONT = {
    {'F', {"#####", "#....", "#....", "####.", "#....", "#....", "#...."}}, {'X', {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"}},
    {'R', {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"}}, {'O', {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'L', {"#....", "#....", "#....", "#....", "#....", "#....", "#####"}}, {'I', {"###", ".#.", ".#.", ".#.", ".#.", ".#.", "###"}},
    {'T', {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}}, {'V', {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."}},
    {'E', {"#####", "#....", "#....", "####.", "#....", "#....", "#####"}}, {'P', {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."}},
    {'K', {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"}}, {'H', {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}}};
static B oled(int k, const std::string &t, int cable = 0) {   // the message MPC sends for a name, as USB-MIDI packets
    std::vector<uint32_t> col(128, 0);
    int w = 0;
    for (char c : t) w += c == ' ' ? 5 : (int)FONT.at(c)[0].size() + 1;
    int x = (128 - w) / 2;
    for (char c : t) {
        if (c == ' ') { x += 5; continue; }
        const auto &g = FONT.at(c);
        for (size_t i = 0; i < g[0].size(); i++, x++) for (int r = 0; r < 7; r++) if (g[r][i] == '#') col[x] |= 1u << (7 + r);
        x++;
    }
    for (int i = 0; i < 128; i++) col[i] |= 1u << 18 | 1u << 29;   // the bar
    B p; uint32_t acc = 0; int bits = 0;
    for (int y = 0; y < 4; y++) for (int i = 0; i < 128; i++) { acc = acc << 8 | (col[i] >> (8 * y) & 255); bits += 8; while (bits >= 7) { bits -= 7; p.push_back(acc >> bits & 127); } }
    if (bits) p.push_back(acc << (7 - bits) & 127);
    B m = {0xF0, 0x47, 0x7F, 0x40, 0x0B, (uint8_t)((p.size() + 5) >> 7), (uint8_t)((p.size() + 5) & 127), (uint8_t)k, 0, 3, 0, 127};
    m.insert(m.end(), p.begin(), p.end()); m.push_back(0xF7);
    B u;
    for (size_t i = 0; i < m.size(); i += 3) {
        const int n = (int)std::min<size_t>(3, m.size() - i);
        const bool end = i + 3 >= m.size();
        u.push_back((uint8_t)(cable << 4 | (!end ? 4 : n == 1 ? 5 : n == 2 ? 6 : 7)));
        for (int j = 0; j < 3; j++) u.push_back(j < n ? m[i + j] : 0);
    }
    return u;
}
static int fd = -1;
static void event(bool in, const B &d, int dev = 5) {
    struct { uint64_t id; uint8_t type, xfer, ep, dev; uint16_t bus; char setup, data; int64_t sec; int32_t usec, status; uint32_t len, cap; uint8_t s[8]; } h = {};
    h.type = in ? 'C' : 'S'; h.xfer = 3; h.ep = in ? 0x81 : 1; h.dev = (uint8_t)dev; h.len = h.cap = (uint32_t)d.size();
    B b((uint8_t *)&h, (uint8_t *)&h + 48); b.insert(b.end(), d.begin(), d.end());
    if (write(fd, b.data(), b.size()) != (ssize_t)b.size()) std::puts("FAIL write");
}
static void say(int k, const char *t) { const B u = oled(k, t); for (size_t i = 0; i < u.size(); i += 64) event(false, B(u.begin() + i, u.begin() + std::min(u.size(), i + 64))); }
static void finger(int k, bool on, int dev = 5) { event(true, {0x19, 0x90, (uint8_t)(0x53 + k), (uint8_t)(on ? 127 : 0), 0, 0, 0, 0}, dev); }
static const mpc_engine_t *e;
static std::string g(void *s, const std::string &k) { static char b[20000]; const int n = e->get_param(s, k.c_str(), b, sizeof b); return n > 0 ? b : ""; }
static double T = 0;
static std::vector<int16_t> run(void *s, double beats) {
    std::vector<int16_t> o; int16_t b[256];
    const double blk = 128 * 170.0 / 60 / 44100;
    for (double q = 0; q < beats; q += blk) { e->song_pos(s, T, 170, 1, 128); e->render(s, b, 128); T += blk; o.insert(o.end(), b, b + 256); }
    return o;
}
static double rms(const std::vector<int16_t> &a) { double r = 0; for (int16_t x : a) r += (double)x * x; return std::sqrt(r / a.size()); }
static double diff(const std::vector<int16_t> &a, const std::vector<int16_t> &b) { double r = 0; for (size_t i = 0; i < std::min(a.size(), b.size()); i++) r += std::pow(a[i] - b[i], 2.0); return std::sqrt(r / a.size()); }
static std::string on(void *s) { std::string o; for (int i = 1; i <= 8; i++) o += g(s, "fa" + std::to_string(i)); return o; }
static const char *B1[8] = {"PTRO", "FILTRO", "TOPE", "FILTRO", "FOTO", "HPF", "VOL", "KIT"}, *B2[8] = {"FX ROLL", "FX LP", "FX FILTRO", "FX ERO", "FX KIT", "FX HP", "FX TOPE", "FX EKO"};

int main(int, char **v) {
    const char *pipe = std::getenv("FIFO") ? std::getenv("FIFO") : "/tmp/touch_test.fifo";
    unlink(pipe); mkfifo(pipe, 0600); setenv("TOUCH_TEST", pipe, 1);
    fd = open(pipe, O_RDWR);
    e = mpc_engine();
    void *s = e->create(v[1]);
    nap(700); run(s, 1);
    // no news of fingers yet: turning is the effect on, for a moment
    e->set_param(s, "fx1", "70"); run(s, .1); CK(on(s) == "10000000"); run(s, 3); CK(on(s) == "00000000");
    // bank 1 on the displays: a finger does nothing
    for (int k = 0; k < 8; k++) say(k, B1[k]);
    finger(2, true); nap(60); run(s, .1); CK(touch::seen()); CK(touch::down() == 4); CK(on(s) == "00000000"); finger(2, false);
    e->set_param(s, "fx1", "60"); run(s, .1); CK(on(s) == "00000000");   // moved from the screen: not an effect any more
    // bank 2
    nap(2100);
    for (int k = 0; k < 8; k++) say(k, B2[k]);
    nap(60); run(s, .1); CK(on(s) == "00000000");
    while (true) { char k[64]; if (!mpc_engine_changed(s, k, 64)) break; }
    for (int k = 0; k < 8; k++) {
        finger(k, true); nap(40); run(s, .05); std::string w(8, '0'); w[k] = '1'; const bool a = on(s) == w;
        char q[64] = ""; bool rep = false; while (mpc_engine_changed(s, q, 64)) rep |= q == "fa" + std::to_string(k + 1);
        run(s, 2); const bool still = on(s) == w;             // held still, it stays
        finger(k, false); nap(40); run(s, .05); const bool off = on(s) == "00000000";
        std::printf("%s knob %d: on %d reported %d stays %d off %d\n", a && rep && still && off ? "ok  " : "FAIL", k + 9, a, rep, still, off); fails += !(a && rep && still && off);
    }
    finger(0, true); finger(5, true); nap(40); run(s, .05); CK(on(s) == "10000100"); finger(0, false); nap(40); run(s, .05); CK(on(s) == "00000100");
    finger(3, true, 9); nap(40); run(s, .05); CK(on(s) == "00000100");       // another USB device
    // the bank changes with a finger down: it still goes off
    for (int k = 0; k < 8; k++) say(k, B1[k]);
    nap(40); run(s, .05); CK(on(s) == "00000100"); finger(5, false); nap(40); run(s, .05); CK(on(s) == "00000000");
    nap(2100); for (int k = 0; k < 8; k++) say(k, B1[k]);
    finger(1, true); nap(40); run(s, .05); CK(on(s) == "00000000");
    // names never read: the first turn of a touched knob tells
    e->set_param(s, "fx2", "33"); run(s, .1); CK(on(s) == "01000000"); finger(1, false); nap(40); run(s, .05); CK(on(s) == "00000000");
    finger(1, true); nap(40); run(s, .05); CK(on(s) == "01000000"); finger(1, false); nap(2100); run(s, .05); say(4, B1[4]); nap(40); finger(1, true); nap(40); run(s, .05); CK(on(s) == "00000000"); finger(1, false);
    // each effect sounds, its strength changes it, and nothing is left when it goes
    void *d = e->create(v[1]), *w = e->create(v[1]);
    nap(700); T = 0; run(d, .01); T = 0; run(w, .01);
    e->set_param(d, "ptn", "3"); e->set_param(w, "ptn", "3");
    double t = 0;
    for (int k = 1; k <= 8; k++) {
        const std::string fx = "fx" + std::to_string(k), fa = "fa" + std::to_string(k);
        std::vector<int16_t> a, b[2], c, z;
        for (int j = 0; j < 2; j++) {
            T = t; a = run(d, 8); T = t;
            e->set_param(w, fx.c_str(), j ? "90" : "20"); for (int q = 1; q <= 8; q++) if (q != k) e->set_param(w, ("fa" + std::to_string(q)).c_str(), "0");
            e->set_param(w, fa.c_str(), "1"); b[j] = run(w, 8); e->set_param(w, fa.c_str(), "0"); t = T;
            c = b[j]; const std::vector<int16_t> dry = a; T = t; a = run(d, 8); T = t; z = run(w, 8); t = T;
            const double left = diff(std::vector<int16_t>(a.end() - 40000, a.end()), std::vector<int16_t>(z.end() - 40000, z.end()));
            int peak = 0; for (int16_t x : c) peak = std::max(peak, std::abs((int)x));
            std::printf("%s effect %d at %d: level %.0f, away from dry %.0f, peak %d, left after %.1f\n", left < 30 && rms(c) > 100 ? "ok  " : "FAIL", k, j ? 90 : 20, rms(c), diff(dry, c), peak, left); fails += !(left < 30);
        }
        CK(diff(b[0], b[1]) > 100);
    }
    const std::string st = g(w, "state"); CK(st.find("fx8=90") != std::string::npos); CK(st.find("fa8") == std::string::npos);
    e->destroy(d); e->destroy(w); e->destroy(s);
    // open and close quickly
    for (int i = 0; i < 5; i++) e->destroy(e->create(v[1]));
    unlink(pipe);
    std::printf("%d failures\n", fails);
    return fails != 0;
}

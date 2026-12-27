// The plugin sounds with the machine's PLAY and stops, tails included, with its STOP.
extern "C" {
#include "engine.h"
}
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <algorithm>
int main(int, char **v) {
    const mpc_engine_t *e = mpc_engine();
    void *s = e->create(v[1]);
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    int fails = 0; double p = 0; const double blk = 128 * 170.0 / 60 / 44100;
    auto run = [&](double beats, int play) { int pk = 0, jump = 0, last = 0; int16_t b[256]; for (double q = 0; q < beats; q += blk) { e->song_pos(s, p, 170, play, 128); e->render(s, b, 128); if (play) p += blk; for (int i = 0; i < 128; i++) { pk = std::max(pk, std::abs((int)b[2 * i])); jump = std::max(jump, std::abs(b[2 * i] - last)); last = b[2 * i]; } } return pk; };
    auto ck = [&](const char *n, bool ok, int x) { std::printf("%s %s (%d)\n", ok ? "ok  " : "FAIL", n, x); fails += !ok; };
    int x;
    x = run(8, 0); ck("silent when loaded", x == 0, x);
    e->set_param(s, "prev", "1"); x = run(4, 0); ck("no PLAY of its own", x == 0, x); e->set_param(s, "prev", "0");
    e->set_param(s, "pl_4", "1"); x = run(4, 0); ck("choosing a pattern while stopped is silent", x == 0, x);
    e->set_param(s, "gen", "1"); x = run(4, 0); ck("NUEVO while stopped is silent", x == 0, x);
    e->set_param(s, "space", "100"); e->set_param(s, "width", "60");
    for (int k = 0; k <= 8; k++) {
        const std::string fa = "fa" + std::to_string(k);
        if (k) e->set_param(s, fa.c_str(), "1");
        x = run(3.3, 1); ck(("sounds with PLAY, effect " + std::to_string(k)).c_str(), x > 1000, x);
        run(0.06, 0);   // 20 ms
        x = run(6, 0); ck("silent 20 ms after STOP", x == 0, x);
        if (k) e->set_param(s, fa.c_str(), "0");
        p = 0;
    }
    x = run(4, 1); ck("PLAY again", x > 1000, x);
    x = run(64, 1); ck("goes on until STOP", x > 1000, x);
    e->destroy(s);
    std::printf("%d failures\n", fails);
    return fails != 0;
}

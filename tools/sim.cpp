// Offline check: plays the engine like the host does and writes a WAV. sim <breaks dir> <out.wav> <bars> [key=value ...]
extern "C" {
#include "engine.h"
}
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
int main(int c, char **v) {
    const mpc_engine_t *e = mpc_engine();
    void *s = e->create(v[1]);
    double bpm = 170, loop = 0;
    char b[20000];
    for (int i = 4; i < c; i++) {
        std::string a = v[i]; size_t q = a.find('='); std::string k = a.substr(0, q), x = a.substr(q + 1);
        if (k == "bpm") bpm = atof(x.c_str()); else if (k == "loop") loop = atof(x.c_str());
        else if (k == "wait") std::this_thread::sleep_for(std::chrono::milliseconds(atoi(x.c_str())));
        else e->set_param(s, k.c_str(), x.c_str());
        if (k == "brk") std::this_thread::sleep_for(std::chrono::milliseconds(400));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    std::vector<int16_t> o;
    int16_t buf[256];
    double ppq = 0; const double blk = 128 * bpm / 60 / 44100; int peak = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (long n = 0; n < atoi(v[3]) * 4 / blk; n++) {
        e->song_pos(s, ppq + ((n * 7919) % 11 - 9) * 1e-4 * (ppq > 0.01), bpm, 1, 128);
        e->render(s, buf, 128);
        for (int16_t x : buf) { o.push_back(x); peak = std::max(peak, std::abs((int)x)); }
        ppq += blk; if (loop > 0 && ppq >= loop) ppq -= loop;
    }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    e->get_param(s, "bname", b, 200); printf("%s | ", b); e->get_param(s, "binfo", b, 200); printf("%s | ", b); e->get_param(s, "msg", b, 200);
    printf("%s | peak %d | cpu %.2f%%\n", b, peak, ms / (o.size() / 2 / 44.1) * 100);
    std::string w = "RIFF"; auto p32 = [&](uint32_t x) { for (int i = 0; i < 4; i++) w += (char)(x >> 8 * i); };
    p32(36 + o.size() * 2); w += "WAVEfmt "; p32(16); p32(0x20001); p32(44100); p32(176400); p32(0x100004); w += "data"; p32(o.size() * 2);
    FILE *f = fopen(v[2], "wb"); fwrite(w.data(), 1, w.size(), f); fwrite(o.data(), 2, o.size(), f); fclose(f);
    int n = e->get_param(s, "state", b, sizeof b); printf("state %d bytes\n", n);
    e->destroy(s);
}

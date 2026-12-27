#include "brk.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace jb {
namespace {
struct Wav { std::vector<int16_t> pcm; int ch = 0, rate = 0; };

// 8/16/24/32-bit PCM or 32-bit float, mono or stereo, at most 90 s
bool read_wav(const std::string &path, Wav &w) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    unsigned char h[12];
    int bits = 0, fmt = 0;
    bool ok = std::fread(h, 1, 12, f) == 12 && !std::memcmp(h, "RIFF", 4) && !std::memcmp(h + 8, "WAVE", 4), done = false;
    while (ok && !done) {
        unsigned char c[8];
        if (std::fread(c, 1, 8, f) != 8) { ok = false; break; }
        uint32_t len = c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24;
        if (!std::memcmp(c, "fmt ", 4)) {
            unsigned char m[40] = {0};
            uint32_t got = len < 40 ? len : 40;
            if (len < 16 || std::fread(m, 1, got, f) != got) { ok = false; break; }
            fmt = m[0] | m[1] << 8;
            if (fmt == 0xFFFE && got >= 26) fmt = m[24] | m[25] << 8;
            w.ch = m[2] | m[3] << 8;
            w.rate = (int)(m[4] | m[5] << 8 | m[6] << 16 | (uint32_t)m[7] << 24);
            bits = m[14] | m[15] << 8;
            bool pcm = fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32), flt = fmt == 3 && bits == 32;
            if (!(pcm || flt) || (w.ch != 1 && w.ch != 2) || w.rate < 8000 || w.rate > 192000) ok = false;
            std::fseek(f, (long)(len - got + (len & 1)), SEEK_CUR);
        } else if (!std::memcmp(c, "data", 4)) {
            if (!w.ch) { ok = false; break; }
            int bps = bits / 8;
            uint64_t maxb = (uint64_t)w.rate * w.ch * bps * 90;
            std::vector<unsigned char> raw(len < maxb ? len : (size_t)maxb);
            raw.resize(std::fread(raw.data(), 1, raw.size(), f));
            size_t n = raw.size() / bps / w.ch;
            w.pcm.resize(n * 2);
            for (size_t i = 0; i < n * w.ch; i++) {
                const unsigned char *b = &raw[i * bps];
                int v;
                if (fmt == 3) { float x; std::memcpy(&x, b, 4); if (!(x > -1.0f)) x = -1.0f; if (x > 1.0f) x = 1.0f; v = (int)std::lrintf(x * 32767.0f); }
                else if (bps == 1) v = (b[0] - 128) * 256;
                else v = (int16_t)(b[bps - 2] | b[bps - 1] << 8);
                if (w.ch == 2) w.pcm[i] = (int16_t)v;
                else w.pcm[2 * i] = w.pcm[2 * i + 1] = (int16_t)v;
            }
            done = true;
        } else if (std::fseek(f, (long)(len + (len & 1)), SEEK_CUR)) ok = false;
    }
    std::fclose(f);
    return ok && done && w.pcm.size() > 2 * 4000;
}

void fft(std::vector<float> &re, std::vector<float> &im) {   // in place, radix 2
    const int n = (int)re.size();
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
    }
    for (int len = 2; len <= n; len <<= 1) {
        float a = -2.0f * (float)M_PI / len, wr = std::cos(a), wi = std::sin(a);
        for (int i = 0; i < n; i += len) {
            float cr = 1, ci = 0;
            for (int k = 0; k < len / 2; k++) {
                int p = i + k, q = p + len / 2;
                float tr = re[q] * cr - im[q] * ci, ti = re[q] * ci + im[q] * cr;
                re[q] = re[p] - tr; im[q] = im[p] - ti; re[p] += tr; im[p] += ti;
                float t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
            }
        }
    }
}

// Beats in a loop of this length. A tempo in the file name wins when it gives a whole number of bars; else the power of two
// that puts the tempo in 95..190.
double tempo_of(const std::string &name, double sec, int &beats) {
    if (beats > 0) return beats * 60.0 / sec;
    for (size_t i = 0; i < name.size();) {
        if (!std::isdigit((unsigned char)name[i])) { i++; continue; }
        size_t j = i;
        while (j < name.size() && std::isdigit((unsigned char)name[j])) j++;
        int v = std::atoi(name.substr(i, j - i).c_str());
        if (j - i <= 3 && v >= 70 && v <= 200) {
            double b = sec * v / 60.0, r = std::floor(b / 4 + 0.5) * 4;
            if (r >= 4 && std::fabs(b - r) < 0.12 * 4) { beats = (int)r; return beats * 60.0 / sec; }
        }
        i = j;
    }
    beats = 4;
    while (beats * 60.0 / sec < 95 && beats < 256) beats *= 2;
    return beats * 60.0 / sec;
}
}  // namespace

std::shared_ptr<Break> load_break(const std::string &path, const std::string &rel, int beats, int part, int sens) {
    Wav w;
    if (!read_wav(path, w)) return nullptr;
    std::shared_ptr<Break> b = std::make_shared<Break>();
    b->rel = rel;
    size_t sl = rel.rfind('/');
    b->name = rel.substr(sl == std::string::npos ? 0 : sl + 1);
    if (b->name.size() > 4) b->name.resize(b->name.size() - 4);
    b->pcm.swap(w.pcm);
    b->frames = (int)(b->pcm.size() / 2);
    b->rate = w.rate;
    b->bpm = tempo_of(b->name, (double)b->frames / b->rate, beats);
    const double stepf = (double)b->frames / (beats * 4);
    const int total = beats * 4;
    b->parts = std::max(1, (total + 63) / 64);
    b->part = std::min(std::max(part, 0), b->parts - 1);
    b->steps = std::min(64, total - b->part * 64);
    b->first = (int)(b->part * 64 * stepf);

    // Spectral flux (log magnitude) every HOP frames, plus band energies for the drum roles
    const int N = 512, HOP = 96, nh = std::max(4, (int)(b->steps * stepf) / HOP + 1);
    std::vector<float> flux(nh), win(N), prev(N / 2 + 1, 0.0f), re(N), im(N);
    for (int i = 0; i < N; i++) win[i] = 0.5f - 0.5f * std::cos(2 * (float)M_PI * i / N);
    auto mono = [&](int i) { return i < 0 || i >= b->frames ? 0.0f : (b->pcm[2 * i] + b->pcm[2 * i + 1]) / 65536.0f; };
    for (int h = 0; h < nh; h++) {
        int c = b->first + h * HOP;
        for (int i = 0; i < N; i++) { re[i] = mono(c - N / 2 + i) * win[i]; im[i] = 0; }
        fft(re, im);
        float s = 0;
        for (int k = 1; k <= N / 2; k++) {
            float m = std::log1p(30.0f * std::sqrt(re[k] * re[k] + im[k] * im[k]));
            if (h && m > prev[k]) s += m - prev[k];
            prev[k] = m;
        }
        flux[h] = s;
    }
    if (nh > 1) flux[0] = *std::max_element(flux.begin(), flux.end());   // the loop starts on a hit
    std::vector<float> sorted(flux);
    std::sort(sorted.begin(), sorted.end());
    const float med = sorted[nh / 2], top = sorted[(int)(nh * 0.995)];
    const float thr = med + (top - med) * (0.42f - 0.36f * std::min(std::max(sens, 0), 100) / 100.0f);
    for (int &a : b->at) a = -1;
    // Two passes for the amen as it was played: when the hits found are its 46 (a few more or less), it is cut in exactly those
    bool amen = false;
    for (int pass = 0; pass < 2; pass++) {
    int last = -100000;
    if (pass) {
        int miss = 0, extra = 0;
        for (int s = 0; s < 64; s++) { if (AMEN[s] != '.' && b->at[s] < 0) miss++; else if (AMEN[s] == '.' && b->at[s] >= 0) extra++; }
        amen = b->steps == 64 && miss <= 3 && extra <= 8;
        if (!amen) break;
        b->sl.clear();
        for (int &a : b->at) a = -1;
    }
    for (int s = 0; s < b->steps; s++) {
        if (amen && AMEN[s] == '.') continue;
        double g = s * stepf;
        int lo = std::max(0, (int)((g - 0.42 * stepf) / HOP)), hi = std::min(nh - 1, (int)((g + 0.5 * stepf) / HOP)), best = lo;
        float bv = -1;
        for (int h = lo; h <= hi; h++) {
            float d = (float)((h * HOP - g) / stepf), v = flux[h] * (1.0f - 0.5f * std::fabs(d));
            if (v > bv) { bv = v; best = h; }
        }
        if (s && !amen && (flux[best] < thr || best * HOP - last < 0.45 * stepf)) continue;
        // start: the quietest 1 ms in the 10 ms before the flux peak, so the attack stays whole
        int peak = b->first + best * HOP, from = std::max(b->first, peak - b->rate / 100), pos = from, u = std::max(8, b->rate / 1000);
        float q = 1e9f;
        for (int p = from; p <= peak; p += u / 2) {
            float e = 0;
            for (int i = 0; i < u; i++) e += std::fabs(mono(p + i));
            if (e < q * 0.8f) { q = e; pos = p; }
        }
        if (amen) {                        // where the sound jumps up most, a little before to half a step after the grid
            const int w = b->rate / 125, to = b->first + (int)(g + 0.5 * stepf);
            const int first = b->first + (int)(g - 0.15 * stepf);
            std::vector<float> rise;
            for (int p = first; p < to; p += 16) {
                float x0 = 1e-3f * w, x1 = x0;
                for (int i = 0; i < w; i += 2) { const float q0 = mono(p - 1 - i), q1 = mono(p + i); x0 += q0 * q0; x1 += q1 * q1; }
                rise.push_back(std::log(x1 / x0));
            }
            // the first rise worth most of the greatest: a kick often has a hat just before it
            const int m = (int)rise.size();
            const float half = 0.7f * *std::max_element(rise.begin(), rise.end());
            int k = 0;
            while (k + 1 < m && rise[k] < half) k++;
            for (int q = k; q < std::min(m, k + w / 16); q++) if (rise[q] > rise[k]) k = q;
            pos = first + k * 16;
            pos -= b->rate / 1000;
            // and back to where it leaves the level of the sound before, at most 12 ms
            const int ms = b->rate / 1000;
            auto level = [&](int from, int len) { float e = 0; for (int i = 0; i < len; i++) { const float q = mono(from + i); e += q * q; } return std::sqrt(e / len); };
            const float before = level(pos - 30 * ms, 15 * ms);
            for (int j = 0; j < 12 && s && level(pos - ms, ms) > 1.8f * before; j++) pos -= ms;
        }
        if (!s) pos = b->first;
        else {                             // the nearest zero crossing, up to 2 ms before; both channels as one
            const int far = b->rate / 500, near = b->rate / 4000;
            int hit = -1;
            for (int k = 0; k < far && hit < 0; k++) {
                if (k < near && mono(pos + k - 1) * mono(pos + k) <= 0) hit = pos + k;
                else if (pos - k > b->first && mono(pos - k - 1) * mono(pos - k) <= 0) hit = pos - k;
            }
            if (hit > (b->sl.empty() ? b->first : b->sl.back().start)) pos = hit;
        }
        Slice x;
        x.start = pos;
        x.step = s;
        x.late = s ? (float)((pos - b->first - g) / stepf) : 0.0f;
        if ((int)b->sl.size() >= MAX_SLICES) break;
        b->at[s] = (int)b->sl.size();
        b->sl.push_back(x);
        last = best * HOP;
    }
    }
    const int end = std::min(b->frames, b->first + (int)(b->steps * stepf));
    const int n = (int)b->sl.size();
    for (int i = 0; i < n; i++) b->sl[i].end = i + 1 < n ? b->sl[i + 1].start : end;

    // Roles: energy below 130 Hz, 180-900 Hz body, and noise above 3 kHz, over the first 60 ms, compared across the break
    std::vector<float> L(n), M(n), H(n), E(n);
    const int F = 2048;
    std::vector<float> r2(F), i2(F);
    for (int i = 0; i < n; i++) {
        const Slice &s = b->sl[i];
        int len = std::min(s.end - s.start, F);
        for (int k = 0; k < F; k++) { r2[k] = k < len ? mono(s.start + k) * (0.5f + 0.5f * std::cos((float)M_PI * k / F)) : 0; i2[k] = 0; }
        fft(r2, i2);
        for (int k = 1; k < F / 2; k++) {
            float hz = (float)k * b->rate / F, e = r2[k] * r2[k] + i2[k] * i2[k];
            if (hz < 130) L[i] += e; else if (hz >= 180 && hz < 900) M[i] += e; else if (hz >= 3000) H[i] += e;
        }
        L[i] = std::sqrt(L[i]); M[i] = std::sqrt(M[i]); H[i] = std::sqrt(H[i]);
    }
    auto norm = [n](std::vector<float> &v) {
        if (!n) return;
        std::vector<float> t(v);
        std::sort(t.begin(), t.end());
        float m = std::max(1e-6f, t[(int)((n - 1) * 0.92f)]);
        for (float &x : v) x = std::min(1.3f, x / m);
    };
    norm(L); norm(M); norm(H);
    for (int i = 0; i < n; i++) {
        Slice &s = b->sl[i];
        int q = s.step % 16;
        float bs = (q == 4 || q == 12) ? 0.42f : 0.0f, bk = q == 0 ? 0.2f : (q == 2 || q == 8 || q == 10) ? 0.06f : 0.0f;
        float sn = M[i] + 0.8f * H[i] + bs;
        E[i] = std::max(L[i], 0.5f * (M[i] + H[i]));
        s.level = std::min(1.0f, E[i]);
        if (L[i] > 0.55f && L[i] + bk >= 0.44f * (M[i] + H[i]) + 0.5f * bs) s.role = R_KICK;
        else if (sn > 1.22f && M[i] > 0.18f) s.role = R_SNARE;
        else if (M[i] > 0.3f && M[i] > 0.7f * H[i]) s.role = R_GHOST;
        else if (H[i] > 0.05f) s.role = R_HAT;
        else s.role = R_PERC;
        if (amen) { const char c = AMEN[s.step]; s.role = c == 'K' ? R_KICK : c == 'S' ? R_SNARE : c == 's' ? R_GHOST : R_HAT; }
    }

    for (int bar = 0; bar < 4; bar++) {
        float m = 0; int k = 0;
        for (const Slice &s : b->sl) if (s.step / 16 == bar) { m += s.late; k++; }
        for (Slice &s : b->sl) if (s.step / 16 == bar) s.feel = s.late - m / k;
    }

    // What the screen draws
    b->last = end;
    float col[WAVE], hi = 1e-6f;
    const double span = (double)(end - b->first) / WAVE;
    for (int c = 0, k = 0; c < WAVE; c++) {
        const int from = b->first + (int)(c * span), to = b->first + (int)((c + 1) * span);
        col[c] = 0;
        for (int i = from; i < to; i++) col[c] = std::max(col[c], std::fabs(mono(i)));
        hi = std::max(hi, col[c]);
        const int was = k;
        while (k + 1 < n && b->sl[k + 1].start < to) k++;
        b->wsl[c] = (uint8_t)k;
        b->wst[c] = !c || k != was;
    }
    for (int c = 0; c < WAVE; c++) b->wave[c] = (uint8_t)std::lround(15 * std::pow(col[c] / hi, 0.8f));
    return b;
}
}  // namespace jb

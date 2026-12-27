#include "midifile.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace jb {
namespace {
// The amen break bar by bar, one character for each 16th: K kick, S snare, s ghost, h ride. Its 46 hits are notes 48-93.
int role_char(char c) { return c == 'K' ? R_KICK : c == 'S' ? R_SNARE : c == 's' ? R_GHOST : R_HAT; }
int gm_role(int n) {
    switch (n) {
        case 35: case 36: return R_KICK;
        case 38: case 40: return R_SNARE;
        case 37: case 39: return R_GHOST;
        case 42: case 44: case 46: case 49: case 51: case 52: case 53: case 55: case 57: case 59: return R_HAT;
        default: return R_PERC;
    }
}
int weight(int map, int note) {   // which of two hits on the same step stays
    if (map != MAP_DRUMS) return 0;
    const int r = gm_role(note);
    return r == R_SNARE ? 4 : r == R_KICK ? 3 : r == R_GHOST ? 2 : r == R_PERC ? 1 : 0;
}
// The slice with this role nearest to a source step; any slice when the break has none
int find(const Break &b, int step, int role) {
    int best = 0, d = 10000;
    for (int i = 0; i < (int)b.sl.size(); i++) {
        const int have = b.sl[i].role, gap = std::abs(b.sl[i].step - step % std::max(1, b.steps));
        const bool strong = have == R_KICK || have == R_SNARE, want = role == R_KICK || role == R_SNARE;
        const int e = gap + (have == role ? 0 : strong || want ? 200 : 2);
        if (e < d) { d = e; best = i; }
    }
    return best;
}
struct Raw { long tick; uint8_t note, vel; };

bool parse(const std::vector<uint8_t> &d, std::vector<Raw> &out, long &div, long &end, bool &own) {
    if (d.size() < 14 || std::memcmp(d.data(), "MThd", 4)) return false;
    div = d[12] << 8 | d[13];
    if (!div || div & 0x8000) return false;   // SMPTE time
    size_t p = 8 + ((size_t)d[4] << 24 | d[5] << 16 | d[6] << 8 | d[7]);
    while (p + 8 <= d.size()) {
        const size_t n = (size_t)d[p + 4] << 24 | d[p + 5] << 16 | d[p + 6] << 8 | d[p + 7];
        const bool trk = !std::memcmp(&d[p], "MTrk", 4);
        size_t q = p + 8;
        const size_t e = n > d.size() - q ? d.size() : q + n;
        p = e;
        if (!trk) continue;
        long t = 0;
        int st = 0;
        auto var = [&] { long v = 0; for (int i = 0; i < 4 && q < e; i++) { const int b = d[q++]; v = v << 7 | (b & 127); if (b < 128) break; } return v; };
        while (q < e) {
            t += var();
            if (q >= e) break;
            if (d[q] & 128) st = d[q++];
            if (st == 0xFF) {
                if (q >= e) break;
                const int type = d[q++];
                const size_t l = (size_t)var();
                if (l > e - q) break;
                if (type == 3 && l == 14 && !std::memcmp(&d[q], "Jungle Machine", 14)) own = true;
                q += l;
            } else if (st == 0xF0 || st == 0xF7) {
                const size_t l = (size_t)var();
                if (l > e - q) break;
                q += l;
            } else if (st >= 0x80 && st < 0xF0) {
                const size_t l = (st & 0xE0) == 0xC0 ? 1 : 2;
                if (l > e - q) break;
                if ((st & 0xF0) == 0x90 && d[q + 1] & 127 && out.size() < 20000) out.push_back({t, (uint8_t)(d[q] & 127), (uint8_t)(d[q + 1] & 127)});
                q += l;
            } else break;
        }
        end = std::max(end, t);
    }
    return !out.empty();
}
}  // namespace

bool read_midi(const std::string &path, Midi &m) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> d(1 << 20);
    d.resize(std::fread(d.data(), 1, d.size(), f));
    std::fclose(f);
    std::vector<Raw> raw;
    long div = 0, end = 0;
    bool own = false;
    if (!parse(d, raw, div, end, own)) return false;
    std::stable_sort(raw.begin(), raw.end(), [](const Raw &a, const Raw &b) { return a.tick < b.tick; });
    int lo = 127, hi = 0, kinds = 0;
    bool seen[128] = {false}, chords = false, climbs = raw.size() >= 12;
    for (size_t i = 0; i < raw.size(); i++) {
        const int n = raw[i].note;
        lo = std::min(lo, n); hi = std::max(hi, n);
        if (!seen[n]) { seen[n] = true; kinds++; }
        if (i && raw[i].tick == raw[i - 1].tick) chords = true;
        if (i && n != raw[i - 1].note + 1) climbs = false;
    }
    m.map = own ? MAP_SLICES : chords ? MAP_DRUMS : lo >= 48 && hi <= 93 ? MAP_AMEN : climbs ? MAP_SOURCE : kinds > 13 ? MAP_SLICES : MAP_DRUMS;
    if (m.map == MAP_DRUMS)                // above the drum notes there are only key switches
        raw.erase(std::remove_if(raw.begin(), raw.end(), [](const Raw &r) { return r.note > 87; }), raw.end());
    const int bar = 16;
    Hit at[STEPS];
    std::memset(at, 0, sizeof at);
    int last = 0;
    for (const Raw &r : raw) {
        const long s = (r.tick * 4 + div / 2) / div;
        if (s >= STEPS) break;
        Hit &h = at[s];
        last = (int)s;
        const uint8_t v = r.vel >= 96 ? 3 : r.vel >= 56 ? 2 : 1;
        if (h.vel && h.note == r.note) h.roll = (uint8_t)std::min(4, h.roll + 1);
        else if (!h.vel || weight(m.map, r.note) > weight(m.map, h.note)) h = {(uint8_t)s, r.note, v, 1};
    }
    // 1 or 2 bars repeat up to 4
    int len = std::max((int)((end * 4 + div / 2) / div), last + 1);
    len = len <= bar ? bar : len <= 2 * bar ? 2 * bar : STEPS;
    m.hits.clear();
    for (int s = 0; s < STEPS; s++) if (at[s % len].vel) { Hit h = at[s % len]; h.step = (uint8_t)s; m.hits.push_back(h); }
    return !m.hits.empty();
}

void to_pattern(const Midi &m, const Break &b, Pattern &p) {
    for (Step &x : p.st) x = Step();
    if (b.sl.empty()) return;
    int src[46], n = 0;
    for (int i = 0; i < STEPS; i++) if (AMEN[i] != '.' && n < 46) src[n++] = i;
    for (const Hit &h : m.hits) {
        Step &x = p.st[h.step & (STEPS - 1)];
        int s;
        if (m.map == MAP_SLICES) s = (h.note - 36 + 128) % (int)b.sl.size();
        else if (m.map == MAP_AMEN) { const int k = src[std::min(45, std::max(0, h.note - 48))]; s = find(b, k, role_char(AMEN[k])); }
        else if (m.map == MAP_SOURCE) s = b.at[h.step % std::max(1, b.steps)];   // no hit there: the one before rings on
        else s = find(b, h.step, gm_role(h.note));
        if (s < 0) continue;
        x.slice = (int8_t)s; x.vel = (int8_t)h.vel; x.roll = (int8_t)h.roll;
    }
}

// "<map><4 characters a hit><space><name>"
std::string pack(const Midi &m) {
    std::string o(1, (char)('0' + m.map));
    for (const Hit &h : m.hits) { o += (char)('0' + h.step); o += (char)('A' + (h.note >> 4)); o += (char)('A' + (h.note & 15)); o += (char)('A' + h.vel + 4 * (h.roll - 1)); }
    return o + " " + m.name;
}
Midi unpack(const std::string &s) {
    Midi m;
    const size_t e = s.find(' ');
    if (e == std::string::npos || e < 5 || (e - 1) % 4) return m;
    m.map = std::min(3, std::max(0, s[0] - '0'));
    m.name = s.substr(e + 1);
    for (size_t i = 1; i < e; i += 4) {
        const int f = (s[i + 3] - 'A') & 15;
        m.hits.push_back({(uint8_t)((s[i] - '0') & 63), (uint8_t)(((s[i + 1] - 'A') & 7) << 4 | ((s[i + 2] - 'A') & 15)), (uint8_t)std::max(1, f & 3), (uint8_t)((f >> 2) + 1)});
    }
    return m;
}
}  // namespace jb

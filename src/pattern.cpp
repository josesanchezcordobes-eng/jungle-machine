#include "pattern.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace jb {
namespace {
// One bar each. K kick, S snare, s soft snare, h hat, . free (filled from the break itself)
const int NT = 5;
const char *TPL[6][NT] = {
    // RODADO
    {"K.K.S..s.sK.S..s", "K.K.S..s.sKKS..s", "K.K.S..s.sK...S.", "K..KS..s.K.KS.s.", "K.K.S..sK.K.S..s"},
    // LOOP
    {"K...S...K.K.S...", "K.K.S.....K.S...", "K...S..K..K.S...", "K.h.S.h...K.S.h.", "K..KS.....K.S..."},
    // PROGRAMADO
    {"K..K..S.K.K.S...", "K...S..K.K..S.K.", "K.S...K.S...K.S.", "K..S..K.S..KS...", "K...S.K...K.S.S."},
    // SINCOPADO
    {"K.K.S..S..K...S.", "K..S..S.K..S..S.", "..K.S..K.S..K.S.", "K.K...S.K..SS...", "K..KS..S.KK...S."},
    // HALFTIME
    {"K.......S.......", "K..K....S..s..K.", "K.h.K.h.S.....K.", "K.....K.S...K...", "K.K.....S.s....s"},
    // BREAKCORE
    {"KKS.K.SSKSK.SSKS", "K.SSK.S.KKSSK.SS", "S.K.SSK.S.KKSSSS", "KSK.SKKSS.KSSKSS", "K.K.S.SSSSK.SKSS"},
};

int role_of(char c) { return c == 'K' ? R_KICK : c == 'S' ? R_SNARE : c == 's' ? R_GHOST : c == 'h' ? R_HAT : R_NONE; }

struct Pools {
    int id[6][MAX_SLICES], n[6];
    explicit Pools(const Break &b) {
        std::memset(n, 0, sizeof n);
        for (int i = 0; i < (int)b.sl.size(); i++) { int r = b.sl[i].role; id[r][n[r]++] = i; }
        // a break without a role borrows the hit that sits where it usually is
        if (!n[R_KICK]) id[R_KICK][n[R_KICK]++] = 0;
        if (!n[R_SNARE]) id[R_SNARE][n[R_SNARE]++] = near(b, 4);
        for (int r : {(int)R_GHOST, (int)R_HAT}) if (!n[r]) {
            const int o = r == R_GHOST ? R_HAT : R_GHOST;
            if (n[o]) { n[r] = n[o]; std::memcpy(id[r], id[o], sizeof id[r]); }
            else id[r][n[r]++] = near(b, 6);
        }
        // full hits only: the loudest two thirds of the kicks and snares
        for (int r : {(int)R_KICK, (int)R_SNARE}) {
            std::stable_sort(id[r], id[r] + n[r], [&b](int x, int y) { return b.sl[x].level > b.sl[y].level; });
            n[r] = std::max(1, (n[r] * 2 + 2) / 3);
        }
    }
    static int near(const Break &b, int step) {
        int best = 0, d = 1000;
        for (int i = 0; i < (int)b.sl.size(); i++) { int e = std::abs(b.sl[i].step - step); if (e < d) { d = e; best = i; } }
        return best;
    }
    int pick(int role, Rng &r) const { return n[role] ? id[role][r.n(n[role])] : 0; }
};

// Role a slice can stand in for: a soft hit accepts any quiet one
bool fits(int have, int want) {
    if (want == R_NONE || have == want) return true;
    return want == R_GHOST && have != R_KICK && have != R_SNARE;
}

void make_bar(Step *d, int bar, const Break &b, const Pools &pool, const GenCfg &c, Rng &r) {
    const float var = c.variety / 100.0f, chop = c.chop / 100.0f;
    const char *t = TPL[c.style][var < 0.35f ? r.n(2) : r.n(NT)];
    const int back = c.style == 4 ? 8 : 4;
    for (int p = 0; p < 16;) {
        // phrase length: whole bars at CHOP 0, eighths and sixteenths at 100
        int len;
        float x = r.f() * 0.5f + chop * 0.75f;
        if (x < 0.3f) len = 16; else if (x < 0.55f) len = 8; else if (x < 0.85f) len = r.f() < 0.3f * var ? 6 : 4; else if (x < 1.05f) len = r.f() < 0.4f ? 3 : 2; else len = r.f() < 0.5f ? 2 : 1;
        len = std::min(len, 16 - p);
        int q = (bar * 16 + p) % b.steps;                          // the original place
        if (r.f() < var) {                                         // or another phrase of the break with the same first hit
            int want = role_of(t[p]), cand[64], nc = 0;
            for (int s = 0; s < b.steps; s++) {
                if (b.at[s] < 0) continue;
                if (want != R_NONE ? fits(b.sl[b.at[s]].role, want) : s % 4 == p % 4) cand[nc++] = s;
            }
            if (nc) q = cand[r.n(nc)];
        }
        for (int i = 0; i < len; i++) {
            Step s;
            s.slice = (int8_t)b.at[(q + i) % b.steps];
            if (!i && s.slice < 0) {                               // a phrase starts on a hit
                int want = role_of(t[p]);
                if (want != R_NONE || p == 0) s.slice = (int8_t)pool.pick(want == R_NONE ? (int)R_KICK : want, r);
            }
            d[p + i] = s;
        }
        p += len;
    }
    // Anchors of the chosen groove, stronger with VARIEDAD (every style but RODADO keeps them more)
    const float hold = std::min(1.0f, (c.style ? 0.45f : 0.1f) + var * 0.6f);
    for (int p = 0; p < 16; p++) {
        int want = role_of(t[p]), have = d[p].slice < 0 ? 0 : b.sl[d[p].slice].role;
        if (want == R_NONE) {
            // hits that would hide the groove of a programmed or halftime bar go away
            if (c.style >= 1 && c.style != 5 && (have == R_KICK || have == R_SNARE) && r.f() < hold) {
                if (r.f() < 0.5f) d[p].slice = (int8_t)pool.pick(R_HAT, r); else d[p].slice = -1;
            }
            continue;
        }
        if (!fits(have, want) && r.f() < hold) d[p].slice = (int8_t)pool.pick(want, r);
    }
    // Backbeat: always a snare in the bar where the ear expects it (moved ones only in the broken styles)
    auto snare_at = [&](int p) { return d[p].slice >= 0 && b.sl[d[p].slice].role == R_SNARE; };
    if (c.style != 2 && c.style != 3 && c.style != 5) { if (!snare_at(back)) d[back].slice = (int8_t)pool.pick(R_SNARE, r); }
    else {
        bool any = false;
        for (int p = 0; p < 16; p++) any = any || snare_at(p);
        if (!any) d[4].slice = (int8_t)pool.pick(R_SNARE, r);
    }
    // No long holes
    for (int p = 0, gap = 0; p < 16; p++) {
        gap = d[p].slice < 0 ? gap + 1 : 0;
        if (gap >= (c.style == 4 ? 5 : 4)) { d[p].slice = (int8_t)pool.pick(p % 4 == 2 ? R_HAT : R_GHOST, r); gap = 0; }
    }
}
}  // namespace

void generate(Pattern &p, const Break &b, const GenCfg &c) {
    for (Step &s : p.st) s = Step();
    if (b.sl.empty()) return;
    Rng r(p.seed);
    Pools pool(b);
    const float rep = c.repeat / 100.0f;
    Step bar[4][16];
    for (int i = 0; i < 4; i++) {
        make_bar(bar[i], i, b, pool, c, r);
        const int src = i == 3 ? 1 : 0;                            // A B A B' at half, A A A A' at full
        if (i && r.f() < rep * (i == 2 ? 1.2f : 0.9f)) {
            int from = i >= 2 ? (i == 3 && rep < 0.8f ? src : 0) : 0, upto = i == 3 ? 8 + r.n(2) * 4 : 16;   // bar 4 is never a copy
            std::memcpy((void *)bar[i], (const void *)bar[from], sizeof(Step) * upto);
        }
    }
    Step &one = bar[0][0];
    if (one.slice < 0 || b.sl[one.slice].role != R_KICK) one.slice = (int8_t)pool.pick(R_KICK, r);
    for (int i = 0; i < 4; i++) for (int k = 0; k < 16; k++) p.st[i * 16 + k] = bar[i][k];
}

void vary(const Step *in, Step *out, const Break &b, const VarCfg &v, uint32_t seed, bool always_fill) {
    std::memcpy((void *)out, (const void *)in, sizeof(Step) * STEPS);
    if (b.sl.empty() || !(v.mutate | v.ghost | v.roll | v.reverse | v.fill | v.chaos)) return;
    Rng r(seed);
    Pools pool(b);
    const int len = v.bars * 16;
    const float mu = v.mutate / 100.0f, gh = v.ghost / 100.0f, ro = v.roll / 100.0f, re = v.reverse / 100.0f, ch = v.chaos / 100.0f;
    for (int i = 0; i < len; i++) {
        Step &s = out[i];
        // fixed number of draws per step: moving one knob leaves what the others do alone
        const float a[7] = {r.f(), r.f(), r.f(), r.f(), r.f(), r.f(), r.f()};
        const int x[4] = {r.n(4096), r.n(4096), r.n(4096), r.n(4096)};
        if (s.slice < 0) {
            if (a[1] < gh * 0.7f) {
                const int g = x[0] % 3 ? (int)R_GHOST : (int)R_SNARE;
                s.slice = (int8_t)pool.id[g][x[1] % pool.n[g]];
                s.vel = 1;
            }
            continue;
        }
        if (!s.vel) continue;
        const int role = b.sl[s.slice].role, q = i % 16;
        const bool anchor = v.lock && (i == 0 || ((q == 4 || q == 12) && role == R_SNARE));
        if (a[0] < mu) { const int pr = pool.n[role] ? role : (int)R_HAT; s.slice = (int8_t)pool.id[pr][x[2] % pool.n[pr]]; }
        if (role == R_HAT && a[1] < gh * 0.35f) { s.slice = (int8_t)pool.id[R_GHOST][x[1] % pool.n[R_GHOST]]; s.vel = 2; }
        if (a[3] < re * (anchor ? 0.0f : q % 4 == 3 ? 0.8f : 0.45f)) s.rev = 1;
        if (a[2] < ro * (anchor ? 0.05f : q >= 13 || q == 7 ? 0.6f : 0.25f)) s.roll = (int8_t)(2 + x[3] % 3);
        if (!anchor && a[4] < ch * 0.5f) {
            switch (x[3] / 4 % 6) {
                case 0: s.pitch = (int8_t)(-12 + x[0] % 8); break;
                case 1: s.pitch = (int8_t)(3 + x[0] % 10); break;
                case 2: s.fx = FX_STOP; break;
                case 3: s.fx = FX_CHOKE; s.roll = 4; break;
                case 4: s.slice = (int8_t)(x[1] % (int)b.sl.size()); break;
                default: s.rev = 1; s.pitch = (int8_t)(x[0] % 2 ? 5 : -5); break;
            }
        }
    }
    // Fill at the end of the pattern: longer and more frequent as FILL goes up
    const float fl = v.fill / 100.0f, go = r.f();
    const int kind = r.n(8), sz = r.n(3), sn = pool.pick(R_SNARE, r), kk = pool.pick(R_KICK, r), gs = pool.pick(R_GHOST, r);
    if (v.fill <= 0 || (!always_fill && go > 0.25f + fl)) return;
    int n = fl < 0.34f ? 4 : fl < 0.67f ? (sz ? 8 : 4) : (sz ? 8 : 16);
    n = std::min(n, len);
    Step *d = out + len - n;
    auto put = [&](int i, int slice, int roll = 1, int vel = 3, int pitch = 0, int rev = 0) {
        Step s; s.slice = (int8_t)slice; s.roll = (int8_t)roll; s.vel = (int8_t)vel; s.pitch = (int8_t)pitch; s.rev = (int8_t)rev; d[i] = s;
    };
    auto rest = [&](int i) { d[i] = Step(); };
    for (int i = 0; i < n; i++) {
        const float pos = (float)i / n;
        switch (kind) {
            case 0: put(i, sn, pos < 0.5f ? 1 : pos < 0.8f ? 2 : 4, pos < 0.4f ? 2 : 3); break;                         // snare roll that speeds up
            case 1: if (i % 2) rest(i); else put(i, sn, pos < 0.5f ? 1 : 2, 3, (int)(pos * 8)); break;                  // rising snares
            case 2: put(i, i % 4 == 0 ? kk : i % 4 == 2 ? sn : gs, i % 4 == 3 ? 2 : 1); break;                          // kick and snare run
            case 3: put(i, in[len - n + i % 2].slice < 0 ? sn : in[len - n + i % 2].slice, 1, 3); break;                // the same eighth, over and over
            case 4: if (i % 4 == 0) put(i, sn, 1, 3, 0, 1); else if (i % 4 == 2) put(i, kk); else rest(i); break;       // backwards snares
            case 5: if (i < n / 2) put(i, i % 2 ? gs : sn, 2); else if (i == n - 2) put(i, sn); else { rest(i); if (i == n / 2) { put(i, kk); d[i].fx = FX_CHOKE; } } break;   // roll, hole, snare
            case 6: put(i, std::max(0, (int)b.sl.size() - 1 - i % (int)b.sl.size()), 1, 3); break;                      // the break from the end
            default: if (i % 3) rest(i); else put(i, i / 3 % 2 ? kk : sn, 1, 3, -(int)(pos * 7)); break;                // threes, falling
        }
    }
}
}  // namespace jb

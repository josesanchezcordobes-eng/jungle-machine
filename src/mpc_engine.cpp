// Jungle break machine for MPC OS / Akai Force (Open MPC's mpc_engine_t).
// Loads a break, cuts it into slices, writes a pattern for them and plays it on the host's song position.
//
// Breaks: WAV files in <plugin>/breaks/[<group>/] and in a "Breaks" folder at the root of any drive (/media/*/Breaks).
// Patterns: MIDI files in <plugin>/patterns/[<group>/] and in "Patrones..." or "Jungle Export" at the root of any drive.
// The list of patterns: the break as recorded, 15 made here ("JUNGLE n"), then the MIDI files.
// MIDI notes: 36-99 patterns 1-64 of the list (or slices 1-64, see "pads") | 16-23 effects while held | Program Change = pattern.
// Q-Links 9-16: an effect each, on while the knob is touched (touch.hpp); turning it sets how strong it is.
extern "C" {
#include "engine.h"
}
#include "brk.hpp"
#include "pattern.hpp"
#include "midifile.hpp"
#include "touch.hpp"
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <mutex>
#include <new>
#include <strings.h>
#include <sys/stat.h>
#include <thread>

using namespace jb;

namespace {
const double SR = 44100.0;
const int NPAT = 8, NV = 10, LIB = 16, MADE = 15, HEADS = 20, HEADPOS = 31, SHOWN = 32, ROWS = 5, EDITS = 24;
enum { P_BRK, P_PAT, P_PLAY, P_CHOP, P_VARIETY, P_REPEAT, P_STYLE, P_SWING, P_GROOVE, P_MUTATE, P_GHOST, P_ROLL, P_REVERSE, P_FILL, P_CHAOS, P_LOCK,
       P_ENGINE, P_TUNE, P_LENGTH, P_FILTER, P_DRIVE, P_OUTPUT, P_PERF, P_BARS, P_PREV, P_BEATS, P_PART, P_SENS, P_TOOL, P_STOOL, P_SPACE, P_WIDTH, P_REC, P_TIMES, P_GRAIN, P_VARY, P_PTN, P_PADS,
       P_FX, P_FA = P_FX + 8, P_COUNT = P_FA + 8 };   // eight effects: how strong, and on or off
struct Def { const char *key; int lo, hi, def; };
const Def DEF[P_COUNT] = {
    {"brk", 0, 998, 0}, {"pat", 0, 7, 0}, {"play", 0, 2, 0}, {"chop", 0, 100, 45}, {"variety", 0, 100, 35}, {"repeat", 0, 100, 50}, {"style", 0, 5, 0},
    {"swing", 0, 100, 0}, {"groove", 0, 100, 60}, {"mutate", 0, 100, 0}, {"ghost", 0, 100, 0}, {"roll", 0, 100, 0}, {"reverse", 0, 100, 0},
    {"fill", 0, 100, 0}, {"chaos", 0, 100, 0}, {"lock", 0, 1, 1}, {"engine", 0, 2, 0}, {"tune", -12, 12, 0}, {"length", 5, 100, 100},
    {"filter", -100, 100, 0}, {"drive", 0, 100, 0}, {"output", 0, 100, 85}, {"perf", 0, 8, 0}, {"bars", 0, 2, 2}, {"prev", 0, 1, 0},
    {"beats", 0, 5, 0}, {"part", 1, 8, 1}, {"sens", 0, 100, 70}, {"tool", 0, 5, 0}, {"stool", 0, 1, 0},
    {"space", 0, 100, 0}, {"width", 0, 100, 0}, {"rec", 0, 1, 0}, {"times", 2, 8, 4}, {"grain", 10, 80, 35},
    {"vary", 0, 100, 0}, {"ptn", 0, 998, 0}, {"pads", 0, 1, 0},
    {"fx1", 0, 100, 50}, {"fx2", 0, 100, 50}, {"fx3", 0, 100, 100}, {"fx4", 0, 100, 50}, {"fx5", 0, 100, 100}, {"fx6", 0, 100, 100}, {"fx7", 0, 100, 35}, {"fx8", 0, 100, 50},
    {"fa1", 0, 1, 0}, {"fa2", 0, 1, 0}, {"fa3", 0, 1, 0}, {"fa4", 0, 1, 0}, {"fa5", 0, 1, 0}, {"fa6", 0, 1, 0}, {"fa7", 0, 1, 0}, {"fa8", 0, 1, 0}};
static_assert(P_COUNT <= 64, "ch_par is 64 bits");
enum { PADS_PATTERNS, PADS_SLICES };
enum { REC_OFF, REC_ARMED, REC_ON, REC_STOPPING };
const size_t STATE_ROOM = 32000;          // vst.json: STATE_MAX 32768
const size_t REC_MAX = 120 * 44100 * 2;
enum { PLAY_AUTO, PLAY_CLIP, PLAY_PADS };
enum { ENG_REPITCH, ENG_ORIGINAL, ENG_STRETCH };
enum { PF_OFF, PF_ROLL, PF_STUTTER, PF_REVERSE, PF_STOP, PF_HALF, PF_GATE, PF_STRETCH, PF_ECHO, NFX = 8 };
const char *ROLE[6] = {"-", "BOMBO", "CAJA", "HAT", "GHOST", "PERC"};

std::string file_name(std::string s) { for (char &c : s) if ((unsigned char)c < 32 || std::strchr("/\\:*?\"<>|", c)) c = '-'; return s; }
int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

struct Edit { std::string name, rel; Step st[STEPS]; };   // SECUENCIA: a pattern of the list as the user left it, for one break
struct Entry { std::string path, rel; };   // rel: "<group>/<file>", what a project stores

struct Voice {
    bool on = false, seq = false, rev = false;
    const Break *b = nullptr;
    int start = 0, end = 0, att = 0;
    double pos = 0, inc = 1, slow = 1;     // slow: per-frame factor of a tape stop inside the step
    double brake = 1;
    long age = 0, len = 0;                 // output frames until the fade
    float g = 1, rel = 1;                  // rel < 1 or fading: release
    bool fading = false;
    int out = 220;                         // frames of the fade before the end
    bool str = false;                      // STRETCH: attack as it is, then overlapping grains
    double speed = 1, gp[2] = {0, 0};
    int ga[2] = {0, 0};
};

// Short bright room (four combs and two all-passes a side)
struct Room {
    std::vector<float> d[2][6];
    int at[2][6];
    float damp[2][4];
    Room() {
        static const int LEN[6] = {1116, 1277, 1422, 1557, 556, 341};
        std::memset(at, 0, sizeof at); std::memset(damp, 0, sizeof damp);
        for (int c = 0; c < 2; c++) for (int i = 0; i < 6; i++) d[c][i].assign(LEN[i] + c * 23, 0.0f);
    }
    float run(int c, float x) {
        float o = 0;
        for (int i = 0; i < 4; i++) {
            float &m = d[c][i][at[c][i]], y = m;
            damp[c][i] += (y - damp[c][i]) * 0.6f + 1e-18f;
            m = x + damp[c][i] * 0.8f;
            o += y;
            if (++at[c][i] >= (int)d[c][i].size()) at[c][i] = 0;
        }
        o *= 0.25f;
        for (int i = 4; i < 6; i++) {
            float &m = d[c][i][at[c][i]], y = m;
            m = o + y * 0.5f; o = y - o * 0.5f;
            if (++at[c][i] >= (int)d[c][i].size()) at[c][i] = 0;
        }
        return o;
    }
};

// STRETCH held: the old sampler time stretch. Half a bar at a time, the first 1/x of what the voices play is drawn out to fill it,
// in short grains of fixed length read one after the other (that is the metallic ring), so the pitch stays.
struct Stretch {
    static const uint32_t N = 1 << 19;     // 12 s
    std::vector<float> d;
    uint32_t w = 0, from = 0, t = 0;       // write place, start of the piece, frames into it
    float mix = 0;
    bool on = false;
    long half = -1;
    Stretch() : d(2 * N, 0.0f) {}
    void run(float &l, float &r, bool held, long h, int x, int grain) {
        d[2 * (w & (N - 1))] = l; d[2 * (w & (N - 1)) + 1] = r;
        if (held && (!on || h != half || w - from > N - 16384)) { from = w; t = 0; }
        on = held; half = h;
        mix += ((held ? 1.0f : 0.0f) - mix) * 0.01f;
        if (held || mix > 0.001f) {
            const uint32_t k = t / grain, j = t % grain, a = from + k * grain / x + j;
            const float *p = &d[2 * (a & (N - 1))];
            float sl = p[0], sr = p[1];
            if (k && j < 96) {             // out of the grain before
                const float *q = &d[2 * ((from + (k - 1) * grain / x + grain + j) & (N - 1))], f = (j + 1) / 97.0f;
                sl = q[0] + (sl - q[0]) * f; sr = q[1] + (sr - q[1]) * f;
            }
            l += (sl - l) * mix; r += (sr - r) * mix;
            t++;
        }
        w++;
    }
};

// ECO: dotted eighths, darker each time. It goes with the finger: the tail fades as soon as the effect is off.
struct Echo {
    enum { N = 1 << 17 };                  // 3 s
    std::vector<float> d;
    uint32_t w = 0;
    float mix = 0, z[2] = {0, 0};
    Echo() : d(2 * N, 0.0f) {}
    void run(float &l, float &r, bool on, uint32_t time, float a) {
        if (!on && mix < 0.0005f) { mix = 0; return; }
        if (on && mix == 0) { std::fill(d.begin(), d.end(), 0.0f); z[0] = z[1] = 0; }
        mix += ((on ? 1.0f : 0.0f) - mix) * (on ? 0.02f : 0.0006f);
        const uint32_t at = w & (N - 1), from = (w - std::min<uint32_t>(time, N - 1)) & (N - 1);
        const float fb = 0.3f + 0.5f * a, x[2] = {l, r}, e[2] = {d[2 * from], d[2 * from + 1]};
        for (int c = 0; c < 2; c++) {      // it crosses from side to side
            z[c] += (e[1 - c] * fb - z[c]) * 0.35f;
            d[2 * at + c] = std::tanh(x[c] * (on ? 1.0f : 0.0f) + z[c]) + 1e-18f;
        }
        const float wet = mix * (0.25f + 0.75f * a);
        l += e[0] * wet; r += e[1] * wet;
        w++;
    }
};

struct Job { int kind = 0; std::string path, rel, a, b; std::vector<int16_t> pcm; int beats = 0, part = 0, sens = 55, id = 0; };   // 1 load, 2 export (a: state, b: tempo), 4 a recording (pcm, a: name, b: tempo)

struct Inst {
    std::string dir;
    std::vector<Entry> lib;                // breaks
    std::vector<Midi> mlib;                // MIDI patterns
    uint32_t seeds[MADE];                  // the patterns made here
    int style[MADE];
    std::string pname;                     // the pattern playing, as the list calls it
    bool custom = false;                   // it is not in the list (a project of version 1)
    int lastmade = 0;
    int v[P_COUNT];
    Pattern pat[NPAT];
    Midi mid[NPAT];                        // the MIDI file a pattern came from, so another break can play it too
    Step eff[STEPS];                       // the pattern after the variation layer, for loop number eff_loop
    long eff_loop = -1;
    bool eff_dirty = true;
    std::shared_ptr<Break> brk;
    std::string roles;                     // roles saved in a project, applied when its break is ready
    bool keep = false;                     // the next break ready keeps the patterns (project load)
    int ptnpage = 0, libpage = 0, slot = -1, ptnslot = -1;   // slot: a place past the end of the list, shown as chosen, nothing loaded
    std::string msg = "Elige un break y pulsa GENERAR";
    // SECUENCIA: two bars on the screen, a row per kind of hit
    std::vector<Edit> edits;               // newest last
    struct Undo { Step st[STEPS]; };
    std::deque<Undo> undo;
    int page = 0, sel = -1, none = 0;      // none: the kind of hit asked for that this break does not have
    int gx = 0, gy = 0;                    // the finger on the grid, 0..1000 from the bottom left; 0 is no finger
    enum { UP, HELD, IGNORED } touch = UP;
    int gfrom = -1, grow = 0;              // where the note held was when the finger came down
    bool gmoved = false, gnew = false, gwas = false;
    Step gnote, gsnap[STEPS];              // the note held, and the pattern without it
    int grid[SHOWN], lane[SHOWN];          // frames of their pictures
    // transport
    double bpm = 170, sent = 0;
    bool running = false, neworigin = false;
    bool cut = false; float open = 1;      // STOP: the tails of the effects go too
    long origin = 0, cur = -1, fired = -1;
    long since = 1 << 20;                  // frames since the last fired step
    int held = -1;                         // pattern note held (CLIP)
    unsigned heldperf = 0;                 // effects held by a MIDI note, by a finger on a Q-Link, by a turn (when touch is unknown)
    unsigned fingers = 0;
    long turn[8] = {0};                    // frames left of the turn
    long stut = 0; int stutlen = 0; bool stuton = false;
    double tape = 1;
    double gatepos = 0;
    int lastslice = -1;
    struct Ev { int at, idx, sub; double step; } ev[64];
    int nev = 0, frame = 0;
    Voice vo[NV];
    float lp[2][2] = {{0, 0}, {0, 0}};
    Stretch str; Echo echo;
    Room room; float hp = 0, widlp = 0, spc = 0, wid = 0;
    float haas[1024] = {0}; int haasat = 0;
    float fcut = 0, drv = 0, gain = 0.85f, gate = 1;
    uint32_t rnd = 12345;
    // GRABAR: what the plugin plays, effects included, in whole loops
    int rec = 0;                           // REC_*
    std::vector<int16_t> take;
    size_t mark = 0;                       // samples up to the last loop start
    int ra = -1, rb = -1;                  // frames of this block where the recording starts and ends
    // reports to the screen
    uint64_t ch_tint = ~0ull; uint64_t ch_par = 0;
    int tint[STEPS];
    int top = -1, lit = -1;                // voice of the last hit; the slice drawn as playing
    int wv[WAVE], ph[HEADS];               // waveform columns and playhead, as frames of their pictures
    unsigned rev = 1;                      // moves when one of them changes
    // worker
    std::thread th;
    std::mutex mx;
    std::condition_variable cv;
    std::deque<Job> jobs;
    bool quit = false, sync = false, hands = false;   // hands: this instance is played (not an export)
    int want = 0;
    std::shared_ptr<Break> ready; int ready_id = 0; bool ready_new = false; std::string ready_msg;
    std::vector<std::shared_ptr<Break>> bin;   // old breaks, freed by the worker once no voice reads them
    std::vector<Entry> found; std::vector<Midi> mfound; bool found_new = false;

    Inst() {
        for (int i = 0; i < P_COUNT; i++) v[i] = DEF[i].def;
        for (int i = 0; i < NPAT; i++) pat[i].seed = 1000 + i * 77;
        std::memset(tint, 0, sizeof tint); std::memset(wv, 0, sizeof wv); std::memset(ph, 0, sizeof ph); std::memset(grid, 0, sizeof grid); std::memset(lane, 0, sizeof lane);
        for (int i = 0; i < MADE; i++) { seeds[i] = 4001 + i * 613; style[i] = i % 5; }
    }
    int len() const { return 16 << v[P_BARS]; }
    bool fx(int e) const { return v[P_PERF] == e || v[P_FA + e - 1] || (heldperf >> (e - 1) & 1); }
    float amt(int e) const { return v[P_FX + e - 1] / 100.0f; }
    int rolls() const { static const int R[5] = {2, 2, 3, 4, 6}; return R[std::min(4, v[P_FX + PF_ROLL - 1] / 20)]; }
};

// ---- files ----
std::vector<std::string> list_dir(const std::string &d, bool dirs, const char *ext = ".wav") {
    std::vector<std::string> out;
    if (DIR *h = opendir(d.c_str())) {
        while (dirent *e = readdir(h)) {
            std::string n = e->d_name;
            if (n.empty() || n[0] == '.') continue;   // also macOS "._" files
            struct stat st;
            bool isdir = e->d_type == DT_DIR;
            if (e->d_type != DT_DIR && e->d_type != DT_REG) { if (stat((d + "/" + n).c_str(), &st)) continue; isdir = S_ISDIR(st.st_mode); }
            if (dirs ? isdir : (!isdir && n.size() > 4 && !strcasecmp(n.c_str() + n.size() - 4, ext))) out.push_back(n);
        }
        closedir(h);
    }
    std::sort(out.begin(), out.end(), [](const std::string &a, const std::string &b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
    return out;
}
void scan(const std::string &root, const std::string &tag, std::vector<Entry> &out, const char *ext = ".wav") {
    for (const std::string &n : list_dir(root, false, ext)) if (out.size() < 999) out.push_back({root + "/" + n, tag + n});
    for (const std::string &g : list_dir(root, true))
        for (const std::string &n : list_dir(root + "/" + g, false, ext)) if (out.size() < 999) out.push_back({root + "/" + g + "/" + n, tag + g + "/" + n});
}
std::string base_name(const std::string &rel) {
    size_t p = rel.rfind('/');
    std::string s = rel.substr(p == std::string::npos ? 0 : p + 1);
    if (s.size() > 4) s.resize(s.size() - 4);
    return s;
}
void scan_drives(std::vector<Entry> &breaks, std::vector<Entry> &midis) {
    for (const std::string &m : list_dir("/media", true)) {
        scan("/media/" + m + "/Breaks", m + ":", breaks);
        for (const std::string &n : list_dir("/media/" + m, true))   // "Patrones", "patrones midi"...
            if (!strncasecmp(n.c_str(), "patrones", 8)) scan("/media/" + m + "/" + n, m + ":" + n + "/", midis, ".mid");
        scan("/media/" + m + "/Jungle Export", m + ":Jungle Export/", midis, ".mid");
    }
}
// Where exports go: "<drive>/Jungle Export" when the plugin sits in "<drive>/VST2 Plugins/...", else next to its breaks
std::string export_dir(const std::string &dir) {
    size_t p = dir.find("/VST2 Plugins/");
    return p == std::string::npos ? dir + "/../Jungle Export" : dir.substr(0, p) + "/Jungle Export";
}

void run_export(const std::string &dir, const Job &j, std::string &msg);
void write_take(const std::string &dir, const Job &j, std::string &msg);

void do_load(const Job &j, std::shared_ptr<Break> &out) {
    static const int BEATS[6] = {0, 4, 8, 16, 32, 64};
    out = load_break(j.path, j.rel, BEATS[clampi(j.beats, 0, 5)], j.part, j.sens);
}
std::vector<Midi> read_all(const std::vector<Entry> &files) {
    std::vector<Midi> out;
    for (const Entry &e : files) { Midi m; if (read_midi(e.path, m)) { m.name = e.rel; out.push_back(std::move(m)); } }
    return out;
}
void worker(Inst *s) {
    {   // breaks on other drives, added after the plugin's own
        std::vector<Entry> f, g;
        scan(s->dir + "/../patterns", "", g, ".mid");
        scan_drives(f, g);
        std::vector<Midi> r = read_all(g);
        std::lock_guard<std::mutex> l(s->mx);
        s->found.swap(f);
        s->mfound.swap(r);
        s->found_new = !s->found.empty() || !s->mfound.empty();
    }
    std::unique_lock<std::mutex> l(s->mx);
    for (;;) {
        s->cv.wait_for(l, std::chrono::seconds(2), [s] { return s->quit || !s->jobs.empty(); });
        if (s->quit) return;
        if (s->jobs.empty()) {
            std::vector<std::shared_ptr<Break>> old;
            for (size_t i = 0; i < s->bin.size();)
                if (s->bin[i].use_count() == 1) { old.push_back(s->bin[i]); s->bin.erase(s->bin.begin() + i); } else i++;
            l.unlock(); old.clear(); l.lock();
            continue;
        }
        Job j = std::move(s->jobs.front());
        s->jobs.pop_front();
        if (j.kind == 1 && j.id != s->want) continue;   // a newer choice is waiting
        l.unlock();
        std::shared_ptr<Break> b;
        std::string m;
        if (j.kind == 1) { do_load(j, b); if (!b) m = "No se puede leer: " + base_name(j.rel); }
        else if (j.kind == 4) write_take(s->dir, j, m);
        else run_export(s->dir, j, m);
        l.lock();
        if (j.kind == 1 && b) { if (s->ready) s->bin.push_back(s->ready); s->ready = b; s->ready_id = j.id; }
        s->ready_msg = m;
        s->ready_new = true;
    }
}

// ---- patterns ----
void report(Inst *s, int i) { s->ch_par |= 1ull << i; }
GenCfg gencfg(const Inst *s) { GenCfg g; g.chop = s->v[P_CHOP]; g.variety = s->v[P_VARIETY]; g.repeat = s->v[P_REPEAT]; g.style = s->v[P_STYLE]; return g; }
void retint(Inst *s) {
    const Pattern &p = s->pat[s->v[P_PAT]];
    for (int i = 0; i < STEPS; i++) {
        int t = 0;
        if (s->brk && i < s->len() && p.st[i].slice >= 0 && p.st[i].slice < (int)s->brk->sl.size() && p.st[i].vel) t = s->brk->sl[p.st[i].slice].role;
        if (t != s->tint[i]) { s->tint[i] = t; s->ch_tint |= 1ull << i; }
    }
}
void dirty(Inst *s) { s->eff_dirty = true; retint(s); }
void regen(Inst *s, int k) { if (s->brk) { s->mid[k] = Midi(); generate(s->pat[k], *s->brk, gencfg(s)); } }
// Q-Links 9-16: a finger on the knob is the effect on, no finger is off
void hands(Inst *s, int frames) {
    if (!s->hands) return;
    const unsigned now = touch::held() | (s->fingers & touch::down()), dif = now ^ s->fingers;
    s->fingers = now;
    for (int k = 0; k < NFX; k++) {
        if (s->turn[k] > 0 && ((s->turn[k] -= frames) <= 0 || touch::seen())) { s->turn[k] = 0; if (!(now >> k & 1)) { s->v[P_FA + k] = 0; report(s, P_FA + k); } }
        if (dif >> k & 1) { s->v[P_FA + k] = now >> k & 1; report(s, P_FA + k); }
    }
}
// Effect k was turned from outside
void turned(Inst *s, int k) {
    if (!s->hands) return;
    if (touch::seen()) { touch::moved(k); return; }
    if (s->v[P_FA + k] && !s->turn[k]) return;   // it was on already, from the screen
    s->turn[k] = (long)(SR * 0.4);         // no news of fingers here: on while it turns
    if (!s->v[P_FA + k]) { s->v[P_FA + k] = 1; report(s, P_FA + k); }
}
uint32_t rnd(Inst *s) { s->rnd ^= s->rnd << 13; s->rnd ^= s->rnd >> 17; s->rnd ^= s->rnd << 5; return s->rnd; }
VarCfg varcfg(const Inst *s) {
    VarCfg c;
    c.mutate = s->v[P_MUTATE]; c.ghost = s->v[P_GHOST]; c.roll = s->v[P_ROLL]; c.reverse = s->v[P_REVERSE]; c.fill = s->v[P_FILL]; c.chaos = s->v[P_CHAOS];
    const int a = s->v[P_VARY];   // VARIAR: all of them from one knob
    auto more = [a](int &x, int most) { x = std::max(x, a * most / 100); };
    more(c.mutate, 55); more(c.ghost, 45); more(c.roll, 45); more(c.reverse, 30); more(c.fill, 80); if (a > 60) c.chaos = std::max(c.chaos, a - 60);
    c.lock = s->v[P_LOCK] != 0; c.bars = 1 << s->v[P_BARS];
    return c;
}
void effective(Inst *s, long loop) {
    if (!s->eff_dirty && loop == s->eff_loop) return;
    s->eff_dirty = false;
    s->eff_loop = loop;
    const Pattern &p = s->pat[s->v[P_PAT]];
    if (s->brk) vary(p.st, s->eff, *s->brk, varcfg(s), p.seed * 31 + (uint32_t)loop * 7919u + 5, false);
}

// ---- the list of patterns ----
int ptn_count(const Inst *s) { return 1 + MADE + (int)s->mlib.size(); }
std::string midi_name(const std::string &rel) {   // "AmenMachine_Amen Var 01_110bpm.mid" -> "Amen Var 01"
    std::string n = base_name(rel);
    if (!strncasecmp(n.c_str(), "AmenMachine_", 12)) n.erase(0, 12);
    const size_t u = n.rfind('_');
    if (u != std::string::npos && u && n.size() > u + 4 && !strcasecmp(n.c_str() + n.size() - 3, "bpm") && n.find_first_not_of("0123456789.", u + 1) == n.size() - 3) n.resize(u);
    const size_t a = n.rfind(" (Amen)");
    if (a != std::string::npos && a && a + 7 == n.size()) n.resize(a);
    return n;
}
std::string ptn_name(const Inst *s, int i) {
    if (i == 0) return "ORIGINAL";
    if (i > 0 && i <= MADE) return "JUNGLE " + std::to_string(i);
    return i > 0 && i < ptn_count(s) ? midi_name(s->mlib[i - 1 - MADE].name) : "";
}
Edit *find_edit(Inst *s, const std::string &name) {
    if (s->brk) for (Edit &e : s->edits) if (e.name == name && e.rel == s->brk->rel) return &e;
    return nullptr;
}
void apply_ptn(Inst *s) {   // the chosen entry of the list becomes what plays, at once and in place
    const int i = s->v[P_PTN], k = s->v[P_PAT];
    if (s->custom || i >= ptn_count(s)) return;
    s->pname = ptn_name(s, i);
    s->mid[k] = Midi();
    Pattern &p = s->pat[k];
    if (i > MADE) s->mid[k] = s->mlib[i - 1 - MADE];
    if (s->v[P_BARS] != 2) { s->v[P_BARS] = 2; report(s, P_BARS); }
    if (s->brk) {
        if (i > MADE) to_pattern(s->mid[k], *s->brk, p);
        else if (i) {
            GenCfg g = gencfg(s);
            p.seed = s->seeds[i - 1]; g.style = s->style[i - 1];
            generate(p, *s->brk, g);
        } else for (int j = 0; j < STEPS; j++) { p.st[j] = Step(); p.st[j].slice = (int8_t)s->brk->at[j % s->brk->steps]; }
        if (const Edit *e = find_edit(s, s->pname))
            for (int j = 0; j < STEPS; j++) { p.st[j] = e->st[j]; if (p.st[j].slice >= (int)s->brk->sl.size()) p.st[j] = Step(); }
    }
    dirty(s);
}
void choose(Inst *s, int i) {
    if (i < 0 || i >= ptn_count(s)) return;
    s->custom = false; s->ptnslot = -1;
    s->undo.clear(); s->sel = -1; if (s->touch == Inst::HELD) s->touch = Inst::IGNORED;
    if (i && i <= MADE) s->lastmade = i;
    s->v[P_PTN] = i;
    s->ptnpage = i / LIB;
    apply_ptn(s);
}
// The MIDI files have arrived: where in the list is the pattern the project had?
void find_ptn(Inst *s) {
    if (s->pname.empty()) return;
    for (int i = 0; i < ptn_count(s); i++) if (ptn_name(s, i) == s->pname) {
        if (s->v[P_PTN] != i) { s->v[P_PTN] = i; report(s, P_PTN); }
        s->custom = false; s->ptnpage = i / LIB;
        return;
    }
    s->custom = true;
}
uint32_t rnd(Inst *s);
void make_new(Inst *s) {   // NUEVO: another one in the JUNGLE pad chosen, or in the last one used
    int i = s->custom ? 0 : s->v[P_PTN];
    if (i < 1 || i > MADE) i = s->lastmade ? s->lastmade : 1;
    s->seeds[i - 1] = rnd(s) >> 4;
    s->style[i - 1] = (int)(rnd(s) >> 8) % 5;
    const std::string name = ptn_name(s, i);   // what was edited there is of the one before
    s->edits.erase(std::remove_if(s->edits.begin(), s->edits.end(), [&](const Edit &e) { return e.name == name; }), s->edits.end());
    choose(s, i);
    report(s, P_PTN);
}

void kill_voices(Inst *s, bool seq_only) { for (Voice &v : s->vo) if (v.on && (!seq_only || v.seq)) v.fading = true; }

void request(Inst *s) {   // load the break of v[P_BRK]
    if (s->v[P_BRK] >= (int)s->lib.size()) { if (s->lib.empty()) s->msg = "No hay breaks: copia WAV en la carpeta breaks"; return; }
    Job j;
    const Entry &e = s->lib[s->v[P_BRK]];
    j.kind = 1; j.path = e.path; j.rel = e.rel; j.beats = s->v[P_BEATS]; j.part = s->v[P_PART] - 1; j.sens = s->v[P_SENS];
    std::unique_lock<std::mutex> l(s->mx);
    j.id = ++s->want;
    if (s->sync) { l.unlock(); std::shared_ptr<Break> b; do_load(j, b); l.lock(); if (b) { s->ready = b; s->ready_id = j.id; } s->ready_new = true; }
    else { s->jobs.push_back(j); l.unlock(); s->cv.notify_one(); }
}

// The waveform: frame = colour (kick, snare, the rest, playing) x 32 + slice start x 16 + level
void paint(Inst *s, int lit) {
    s->lit = lit;
    if (!s->brk) return;
    const Break &b = *s->brk;
    for (int c = 0; c < WAVE; c++) {
        const int k = b.wsl[c], r = k < (int)b.sl.size() ? b.sl[k].role : R_HAT;
        const int f = (k == lit ? 3 : r == R_KICK ? 0 : r == R_SNARE ? 1 : 2) * 32 + (b.wst[c] ? 16 : 0) + b.wave[c];
        if (f != s->wv[c]) { s->wv[c] = f; s->rev++; }
    }
}
// Where in the break the sound is now (after each block)
void playhead(Inst *s) {
    int at = -1;
    if (s->top >= 0 && s->brk) {
        const Voice &v = s->vo[s->top];
        const Break &b = *s->brk;
        if (v.on && v.b == &b) {
            double p = v.pos;
            if (v.str && v.age * v.inc >= v.att) p = v.start + v.att + (v.age - v.att / v.inc) * v.speed;
            at = clampi((int)((p - b.first) / std::max(1, b.last - b.first) * HEADS * HEADPOS), 0, HEADS * HEADPOS - 1);
        } else if (s->running) return;     // between two hits it waits where it was
        if (at < 0) s->top = -1;
    } else if (s->lit < 0) return;
    for (int i = 0; i < HEADS; i++) {
        const int f = at >= 0 && at / HEADPOS == i ? at % HEADPOS + 1 : 0;
        if (f != s->ph[i]) { s->ph[i] = f; s->rev++; }
    }
    const int lit = at < 0 ? -1 : s->lastslice;
    if (lit != s->lit) paint(s, lit);
}

// ---- SECUENCIA ----
Step *steps(Inst *s) { return s->pat[s->v[P_PAT]].st; }
int row_of(const Inst *s, const Step &x) { return clampi(s->brk->sl[x.slice].role, 1, ROWS) - 1; }
bool note_at(const Inst *s, const Step &x) { return s->brk && x.slice >= 0 && x.slice < (int)s->brk->sl.size(); }
// The two pictures of each column. Grid: 0 nothing, 1..5 a note rings on in that row, 6..25 a note (row x muted x chosen), 26..41 the
// same under the playhead (nothing, ringing, note, muted). Lane: 0 nothing, 1 the playhead, then volume x roll x reverse x playhead.
void seqview(Inst *s) {
    const Step *st = steps(s);
    const int from = s->page * SHOWN;
    int tail = -1;                         // the row still ringing when the page starts
    for (int i = 0; i < from; i++) if (note_at(s, st[i])) tail = st[i].vel ? row_of(s, st[i]) : -1;
    for (int c = 0; c < SHOWN; c++) {
        const int i = from + c;
        const bool in = i < s->len(), now = s->running && s->cur == i;
        int g, l = now;
        if (in && note_at(s, st[i])) {
            const Step &x = st[i];
            const int row = row_of(s, x), mute = !x.vel;
            g = now ? 32 + row * 2 + mute : 6 + row * 4 + mute * 2 + (i == s->sel);
            l = 2 + clampi(x.vel, 0, 3) * 16 + (clampi(x.roll, 1, 4) - 1) * 4 + (x.rev ? 2 : 0) + now;
            tail = mute ? -1 : row;
        } else g = !in ? 0 : now ? 26 + tail + 1 : tail + 1;
        if (g != s->grid[c]) { s->grid[c] = g; s->rev++; }
        if (l != s->lane[c]) { s->lane[c] = l; s->rev++; }
    }
}
void keep_undo(Inst *s, const Step *st) {
    Inst::Undo u;
    std::copy(st, st + STEPS, u.st);
    s->undo.push_back(u);
    if (s->undo.size() > 32) s->undo.pop_front();
}
void edited(Inst *s) {                     // the pattern of the list stays as it is now, also when another one is played in between
    dirty(s);
    if (s->custom || !s->brk) return;
    Edit e;
    e.name = s->pname; e.rel = s->brk->rel;
    std::copy(steps(s), steps(s) + STEPS, e.st);
    s->edits.erase(std::remove_if(s->edits.begin(), s->edits.end(), [&](const Edit &x) { return x.name == e.name && x.rel == e.rel; }), s->edits.end());
    s->edits.push_back(e);
    if (s->edits.size() > EDITS) s->edits.erase(s->edits.begin());
}
// The slice of that kind the drummer played nearest to step i, or -1
int slice_for(const Inst *s, int row, int i) {
    int best = -1, most = 1 << 20;
    const int n = std::max(1, s->brk->steps);
    for (int k = 0; k < (int)s->brk->sl.size(); k++) {
        if (s->brk->sl[k].role != row + 1) continue;
        int d = std::abs(s->brk->sl[k].step - i % n);
        d = std::min(d, n - d);
        if (d < most) { most = d; best = k; }
    }
    return best;
}
bool cell(const Inst *s, int &step, int &row, double &in) {   // the grid in the touch area: 1172 x 300 with a margin of 10, 5
    const double x = (s->gx / 1000.0 * 1172 - 10) / 36, y = (300 - s->gy / 1000.0 * 300 - 5) / 58;
    const bool inside = x >= 0 && x < SHOWN && y >= 0 && y < ROWS;
    const int c = clampi((int)std::floor(x), 0, SHOWN - 1);
    step = s->page * SHOWN + c; row = clampi((int)std::floor(y), 0, ROWS - 1); in = x - c;
    return inside && step < s->len();
}
void put_note(Inst *s, int step, int row) {   // the note held goes to (step, row)
    Step x = s->gnote;
    if (row != s->grow || x.slice < 0) {
        const int k = slice_for(s, row, step);
        s->none = k < 0 ? row + 1 : 0;
        if (k >= 0) x.slice = (int8_t)k; else if (x.slice < 0) return;   // no hit of that kind in this break: the note keeps its row
    }
    std::copy(s->gsnap, s->gsnap + STEPS, steps(s));
    steps(s)[step] = x;
    s->sel = step;
    dirty(s);
}
void finger_down(Inst *s) {
    int i, row; double in;
    s->touch = Inst::IGNORED; s->none = 0;
    if (!s->brk || !cell(s, i, row, in)) return;
    Step *st = steps(s);
    auto mine = [&](int k) { return k >= s->page * SHOWN && k < std::min(s->len(), (s->page + 1) * SHOWN) && note_at(s, st[k]) && row_of(s, st[k]) == row; };
    if (!mine(i)) { if (in > 0.65 && mine(i + 1)) i++; else if (in < 0.35 && mine(i - 1)) i--; }   // just beside a note is the note
    std::copy(st, st + STEPS, s->gsnap);
    s->gnew = !mine(i);
    s->gfrom = i; s->grow = row; s->gmoved = false;
    if (s->gnew) {
        const int k = slice_for(s, row, i);
        if (k < 0) { s->none = row + 1; return; }
        keep_undo(s, st);
        s->gnote = Step(); s->gnote.slice = (int8_t)k;
    } else s->gnote = st[i];
    s->gwas = !s->gnew && s->sel == i;
    s->gsnap[i] = Step();
    s->touch = Inst::HELD;
    if (s->gnew) put_note(s, i, row); else s->sel = i;
}
void finger_move(Inst *s) {
    int i, row; double in;
    cell(s, i, row, in);
    i = std::min(i, s->len() - 1);
    if (!s->gmoved) {
        if (i == s->gfrom && row == s->grow) return;
        if (!s->gnew) { Step was[STEPS]; std::copy(s->gsnap, s->gsnap + STEPS, was); was[s->gfrom] = s->gnote; keep_undo(s, was); }
        s->gmoved = true;
    }
    put_note(s, i, row);
}
void finger_up(Inst *s) {
    if (s->touch != Inst::HELD) return;
    if (s->gnew || s->gmoved) edited(s);
    else if (s->gwas && s->sel >= 0) {     // a tap on the note already chosen: mute, or sound again
        keep_undo(s, steps(s));
        Step &x = steps(s)[s->sel];
        x.vel = x.vel ? 0 : 3;
        edited(s);
    }
}
void finger(Inst *s, bool horizontal, int x) {   // the pad sends x and y apart, and 0 for both when the finger leaves
    (horizontal ? s->gx : s->gy) = clampi(x, 0, 1000);
    const bool on = s->gx > 0 && s->gy > 0;
    if (on && s->touch == Inst::UP) finger_down(s);
    else if (on && s->touch == Inst::HELD) finger_move(s);
    else if (!on) {
        finger_up(s);
        if (!s->gx && !s->gy) s->touch = Inst::UP; else if (s->touch == Inst::HELD) s->touch = Inst::IGNORED;   // it comes back only after a new touch
    }
    seqview(s);
}
void note_button(Inst *s, const char *k) {   // the buttons under the grid
    if (!s->brk || s->touch == Inst::HELD) return;
    s->none = 0;
    Step *st = steps(s);
    if (!std::strcmp(k, "undo")) {
        if (s->undo.empty()) { s->msg = "Nada que deshacer"; return; }
        std::copy(s->undo.back().st, s->undo.back().st + STEPS, st);
        s->undo.pop_back();
        edited(s);
    } else if (!std::strcmp(k, "orig")) {
        if (s->custom || !find_edit(s, s->pname)) return;
        keep_undo(s, st);
        s->edits.erase(s->edits.begin() + (find_edit(s, s->pname) - &s->edits[0]));
        apply_ptn(s);
    } else {
        if (s->sel < 0 || s->sel >= s->len() || !note_at(s, st[s->sel])) return;
        keep_undo(s, st);
        Step &x = st[s->sel];
        const int n = (int)s->brk->sl.size();
        if (!std::strcmp(k, "mute")) x.vel = x.vel ? 0 : 3;
        else if (!std::strcmp(k, "del")) x = Step();
        else if (!std::strcmp(k, "roll")) x.roll = (int8_t)(x.roll % 4 + 1);
        else if (!std::strcmp(k, "back")) x.rev = !x.rev;
        else if (!std::strcmp(k, "vol")) x.vel = x.vel > 1 ? x.vel - 1 : 3;
        else if (!std::strcmp(k, "sprev")) x.slice = (int8_t)((x.slice + n - 1) % n);
        else if (!std::strcmp(k, "snext")) x.slice = (int8_t)((x.slice + 1) % n);
        else if (!std::strcmp(k, "tdn")) x.pitch = (int8_t)std::max(-12, x.pitch - 1);
        else if (!std::strcmp(k, "tup")) x.pitch = (int8_t)std::min(12, x.pitch + 1);
        edited(s);
    }
    if (s->sel >= 0 && !note_at(s, st[s->sel])) s->sel = -1;
    seqview(s);
}

// Take what the worker finished (called under the wrapper's engine lock; never waits)
void poll(Inst *s) {
    std::unique_lock<std::mutex> l(s->mx, std::try_to_lock);
    if (!l.owns_lock()) return;
    if (s->found_new) {
        s->found_new = false;
        for (Entry &e : s->found) if (s->lib.size() < 999) s->lib.push_back(e);
        s->found.clear();
        s->mlib.insert(s->mlib.end(), s->mfound.begin(), s->mfound.end());
        s->mfound.clear();
        find_ptn(s);
    }
    if (!s->ready_new) return;
    s->ready_new = false;
    if (!s->ready_msg.empty()) s->msg = s->ready_msg;
    if (!s->ready || s->ready_id != s->want) return;
    kill_voices(s, false);
    if (s->brk) s->bin.push_back(s->brk);
    s->brk = s->ready;
    s->ready.reset();
    l.unlock();
    s->undo.clear(); s->sel = -1; if (s->touch == Inst::HELD) s->touch = Inst::IGNORED;
    Break &b = *s->brk;
    if (s->keep && s->roles.size() == b.sl.size()) for (size_t i = 0; i < b.sl.size(); i++) b.sl[i].role = clampi(s->roles[i] - '0', 1, 5);
    if (!s->keep) { for (int i = 0; i < NPAT; i++) { if (s->mid[i].hits.empty()) regen(s, i); else to_pattern(s->mid[i], b, s->pat[i]); } apply_ptn(s); }
    else for (Pattern &p : s->pat) for (Step &x : p.st) if (x.slice >= (int)b.sl.size()) x.slice = -1;
    s->keep = false;
    s->roles.clear();
    char t[96];
    std::snprintf(t, sizeof t, "%d slices, %d compases a %.1f BPM", (int)b.sl.size(), std::max(1, b.steps / 16), b.bpm);
    s->msg = t;
    dirty(s);
    s->top = -1;
    paint(s, -1);
}

// ---- voices ----
void start_voice(Inst *s, int slice, bool seq, float g, double inc, long len, bool rev, int fx, double slot) {
    const Break *b = s->brk.get();
    if (!b || slice < 0 || slice >= (int)b->sl.size()) return;
    for (Voice &v : s->vo) if (v.on && v.seq == seq) v.fading = true;   // one drummer: a new hit cuts the one before
    Voice *f = nullptr;
    for (Voice &v : s->vo) if (!v.on) { f = &v; break; }
    if (!f) { f = &s->vo[0]; for (Voice &v : s->vo) if (v.rel < f->rel) f = &v; }
    Voice &v = *f;
    v = Voice();
    const Slice &x = b->sl[slice];
    if (!seq) s->cut = false;
    v.on = true; v.seq = seq; v.b = b; v.start = x.start; v.end = x.end; v.rev = rev; v.g = g;
    v.inc = inc * b->rate / SR;
    double natural = (x.end - x.start) / v.inc;
    if (s->v[P_ENGINE] == ENG_STRETCH && !rev) {
        const double sp = s->bpm / b->bpm, src = x.end - x.start;
        v.att = (int)std::min(0.035 * b->rate, src * 0.5);
        const double left = (src - v.att), out = src / b->rate * SR / sp - v.att / v.inc;
        v.str = out > 64;
        if (v.str) {
            v.speed = left / out;
            natural = src / b->rate * SR / sp;
            v.gp[0] = v.start + v.att; v.gp[1] = -1;
        }
    }
    v.len = (long)std::max(48.0, std::min(natural * s->v[P_LENGTH] / 100.0, len > 0 ? (double)len : 1e9));
    if (fx == FX_CHOKE) v.len = std::min(v.len, 1100L);
    if (fx == FX_STOP) { double n = std::max(2000.0, slot); v.slow = 1.0 / n; v.len = std::max(v.len, (long)n); }
    // it ends in silence before the next hit of the pattern: a longer tail, so the room does not stop dead
    if (seq && fx != FX_CHOKE && s->v[P_LENGTH] == 100 && v.len < slot - 400) v.out = (int)std::min(1300.0, v.len * 0.3);
    v.pos = rev ? std::min((double)v.end, v.start + v.len * v.inc) - 1 : v.start;
    s->lastslice = slice; s->top = (int)(f - s->vo);
}

// Windowed sinc, 16 points. Faster than the recording, it also takes away what would fold back above 20 kHz.
struct Sinc {
    enum { N = 16, PH = 256, BANDS = 5 };
    float t[BANDS][PH + 1][N];
    Sinc() {
        static const double CUT[BANDS] = {0.95, 0.86, 0.76, 0.64, 0.48};
        for (int c = 0; c < BANDS; c++) for (int p = 0; p <= PH; p++) {
            double sum = 0, h[N];
            for (int k = 0; k < N; k++) {
                const double x = k - (N / 2 - 1) - (double)p / PH, w = x / (N / 2);
                h[k] = (std::fabs(x) < 1e-9 ? CUT[c] : std::sin(M_PI * CUT[c] * x) / (M_PI * x)) * (std::fabs(w) < 1 ? 0.42 + 0.5 * std::cos(M_PI * w) + 0.08 * std::cos(2 * M_PI * w) : 0);
                sum += h[k];
            }
            for (int k = 0; k < N; k++) t[c][p][k] = (float)(h[k] / sum / 32768);
        }
    }
};
const Sinc SINC;
int band(double inc) { return inc < 1.04 ? 0 : inc < 1.15 ? 1 : inc < 1.3 ? 2 : inc < 1.55 ? 3 : 4; }

inline void read(const Break *b, double p, int band, float &l, float &r) {
    l = r = 0;
    if (p < 0) return;
    const int i = (int)p, n = b->frames, from = i - (Sinc::N / 2 - 1);
    const float f = (float)(p - i) * Sinc::PH;
    const int k = (int)f;
    const float u = f - k, *a = SINC.t[band][k], *c = SINC.t[band][k + 1];
    const int16_t *d = b->pcm.data();
    int16_t edge[2 * Sinc::N];
    if (from < 0 || from + Sinc::N > n) {  // past the end the loop starts again, as the drummer would
        for (int j = 0; j < Sinc::N; j++) { int q = from + j; if (q < 0) q = 0; else if (q >= n) q -= n; edge[2 * j] = q < n ? d[2 * q] : 0; edge[2 * j + 1] = q < n ? d[2 * q + 1] : 0; }
        d = edge;
    } else d += 2 * from;
    for (int j = 0; j < Sinc::N; j++) { const float h = a[j] + (c[j] - a[j]) * u; l += h * d[2 * j]; r += h * d[2 * j + 1]; }
}

const int GRAIN = 1764;   // 40 ms
inline float curve(float x) { return x <= 0 ? 0 : x >= 1 ? 1 : x * x * (3 - 2 * x); }
// No clicks: slices start on a zero crossing, every fade is a smooth curve, and a slice is silent before the hit that follows it
// in the recording (a sound that went on past its end would let the start of the next hit through).
void run_voice(Inst *s, Voice &v, float *L, float *R, int n) {
    const int bd = band(v.inc), in = v.rev ? 128 : 32;
    for (int i = 0; i < n && v.on; i++) {
        float l = 0, r = 0;
        const double k = v.brake * s->tape;
        const bool grains = v.str && v.age * v.inc >= v.att;
        if (grains) {
            for (int g = 0; g < 2; g++) {
                if (v.gp[g] < 0) { if (v.ga[g] == 0 && g == 1 && v.ga[0] >= GRAIN / 2) v.gp[1] = v.start + v.att + v.ga[0] * v.speed; else continue; }
                float a, b, w = 0.5f - 0.5f * std::cos(2 * (float)M_PI * v.ga[g] / GRAIN);
                if (g == 0 && v.age * v.inc < v.att + GRAIN / 2 * v.inc) w = 1;   // the attack runs into the first grain
                const double p = v.gp[g] + v.ga[g] * v.inc * k;
                read(v.b, p, bd, a, b);
                w *= curve((float)((v.end - p) / 200));
                l += a * w; r += b * w;
                if (++v.ga[g] >= GRAIN) {
                    v.ga[g] = 0;
                    v.gp[g] = std::max((double)v.start + v.att, std::min(v.end - GRAIN * v.inc, v.start + v.att + (v.age - v.att / v.inc) * v.speed));
                }
            }
        } else read(v.b, v.pos, bd, l, r);
        // frames left: of its time, and of the slice at the speed it was started
        double left = v.len - v.age;
        if (!grains && !v.str) left = std::min(left, (v.rev ? v.pos - v.start : v.end - v.pos) / v.inc);
        v.pos += (v.rev ? -1 : 1) * v.inc * k;
        if (v.slow < 1) v.brake = std::max(0.0, v.brake - v.slow);
        if (v.fading) v.rel -= 1.0f / 220;
        if (left <= 0 || v.rel <= 0) { v.on = false; break; }
        const float e = curve((v.age + 1.0f) / in) * curve((float)(left / v.out)) * curve(v.rel) * v.g;
        v.age++;
        L[i] += l * e; R[i] += r * e;
    }
}

double ratio(const Inst *s, const Break &b) {
    double t = std::pow(2.0, s->v[P_TUNE] / 12.0);
    return s->v[P_ENGINE] == ENG_REPITCH ? t * s->bpm / b.bpm : t;
}
void fire(Inst *s, const Inst::Ev &e) {
    if (!s->brk) return;
    const Step &x = s->eff[e.idx];
    static const float VEL[4] = {0, 0.32f, 0.65f, 1.0f};
    int next = 1;
    while (next < s->len() && s->eff[(e.idx + next) % s->len()].slice < 0) next++;
    double slot = next * e.step, inc = ratio(s, *s->brk) * std::pow(2.0, x.pitch / 12.0);
    int roll = std::max(1, (int)x.roll);
    if (s->fx(PF_ROLL)) roll = std::max(s->rolls(), roll);
    if (s->fx(PF_STUTTER) && s->amt(PF_STUTTER) >= 0.8f) roll = std::max(2, roll);
    if (s->fx(PF_HALF)) { slot *= 2; inc *= std::pow(0.5, s->amt(PF_HALF)); }
    if (roll > 1) slot = e.step / roll;
    // the next hit cuts this one when it comes, early or late; only a roll and a muted step need a length
    const long len = roll > 1 || !s->eff[(e.idx + next) % s->len()].vel ? (long)slot : 0;
    const float fade = roll > 1 && !s->fx(PF_ROLL) ? 0.75f + 0.25f * e.sub / (roll - 1) : 1.0f;
    const bool back = s->fx(PF_REVERSE) && (e.idx * 37 + 11) % 100 < s->v[P_FX + PF_REVERSE - 1];   // how many of the hits
    start_voice(s, x.slice, true, VEL[clampi(x.vel, 0, 3)] * fade, inc, len, (x.rev != 0) != back, x.fx, slot);
}

// Everything the pattern plays in [a, b) beats, `frames` frames from now on
void sequence(Inst *s, double a, double b, int frames) {
    if (!s->brk) return;
    const double step = 60.0 / s->bpm / 4 * SR, sw = s->v[P_SWING] / 200.0, gr = s->v[P_GROOVE] / 100.0;
    const int len = s->len();
    const bool half = s->fx(PF_HALF), stut = s->fx(PF_STUTTER);
    static const int SL[5] = {8, 4, 2, 1, 1};
    const int sl = SL[std::min(4, s->v[P_FX + PF_STUTTER - 1] / 20)], more = s->fx(PF_ROLL) ? s->rolls() : stut && s->amt(PF_STUTTER) >= 0.8f ? 2 : 1;
    const bool straight = !s->custom && s->v[P_PTN] == 0;   // ORIGINAL keeps the timing of the recording
    if (stut != s->stuton) { s->stuton = stut; s->stut = (long)std::floor(a * 4) - s->origin; }
    for (long k = (long)std::floor(a * 4) - 1; k <= (long)std::floor(b * 4) + 1; k++) {
        long q = k - s->origin;
        if (q < 0) continue;
        if (s->stuton && q >= s->stut) { const long from = s->stut / sl * sl; q = from + (q - from) % sl; }
        if (half) { if (q % 2) continue; q /= 2; }
        const int idx = (int)(q % len);
        double d = (k & 1) ? sw : 0;
        effective(s, q / len);
        const Step &x = s->eff[idx];
        if (x.slice >= 0 && x.slice < (int)s->brk->sl.size() && idx) {
            const Slice &z = s->brk->sl[x.slice];
            d += straight ? std::max(-0.45, std::min(0.45, (double)z.late)) : std::max(-0.3, std::min(0.3, (double)z.feel)) * gr;
        }
        const int roll = std::max(more, (int)x.roll);
        for (int j = 0; j < roll; j++) {
            const double t = (k + d + (double)j / roll) / 4;
            if (t < a || t >= b) continue;
            if (j == 0) {
                const long mark = k * 1000 + idx;
                if (s->fired % 1000 == idx && s->since < 900) continue;   // the loop end already played the step at the start
                s->fired = mark; s->since = 0;
                s->cur = idx;
            }
            if (x.slice < 0 || !x.vel || s->nev >= 64) continue;
            Inst::Ev e;
            e.at = clampi((int)((t - a) / (b - a) * frames), 0, frames - 1); e.idx = idx; e.sub = j; e.step = step;
            s->ev[s->nev++] = e;
        }
    }
    std::sort(s->ev, s->ev + s->nev, [](const Inst::Ev &x, const Inst::Ev &y) { return x.at < y.at; });
}

// The recording is over: whole loops go to the worker, less than one is thrown away
void rec_finish(Inst *s, bool whole) {
    if (whole) s->take.resize(s->mark);
    s->rec = REC_OFF;
    s->v[P_REC] = 0; report(s, P_REC);
    if (s->take.size() < 4410) { s->take.clear(); s->msg = "Grabacion cancelada"; return; }
    Job j;
    j.kind = 4;
    j.pcm.swap(s->take);
    j.a = s->brk ? s->brk->name + " - " + file_name(s->pname) : "Jungle";
    char t[32];
    std::snprintf(t, sizeof t, "%.4f", s->bpm);
    j.b = t;
    s->msg = "Guardando...";
    { std::lock_guard<std::mutex> l(s->mx); s->jobs.push_back(std::move(j)); }
    s->cv.notify_one();
}
void rec_press(Inst *s, bool on) {
    if (on) {
        s->take.clear(); s->take.reserve(REC_MAX);
        s->mark = 0; s->rec = REC_ARMED;
        s->msg = s->v[P_PLAY] == PLAY_PADS ? "Grabando..." : "Grabo desde el inicio de la vuelta";
    } else if (s->rec == REC_ON) { s->rec = REC_STOPPING; s->msg = "Termino al final de la vuelta"; }
    else if (s->rec == REC_ARMED) { s->rec = REC_OFF; s->msg = "Grabacion cancelada"; }
}
// Beats [a, b) are this block: does the pattern start again in it?
void rec_block(Inst *s, double a, double b, int frames) {
    if (s->rec == REC_OFF) return;
    const double len = s->len(), q = a * 4 - s->origin, n = std::max(0.0, std::ceil(q / len - 1e-9)), t = (n * len + s->origin) / 4;
    if (t >= b) return;
    const int at = clampi((int)((t - a) / (b - a) * frames), 0, frames - 1);
    if (s->rec == REC_ARMED) { s->rec = REC_ON; s->ra = at; s->mark = 0; s->msg = "Grabando..."; return; }
    const size_t here = s->take.size() + 2 * (size_t)at;
    if (here < s->mark + 4410) return;     // the same start seen twice
    s->mark = here;
    if (s->rec == REC_STOPPING || here + 2 * (size_t)(len / 4 * 60 / s->bpm * SR) > REC_MAX) s->rb = at;
}

void song_pos(void *p, double ppq, double bpm, int playing, int frames) {
    Inst *s = static_cast<Inst *>(p);
    poll(s);
    hands(s, frames);
    s->nev = 0;
    s->frame = 0;
    s->ra = s->rb = -1;
    if (bpm > 20 && bpm < 400) s->bpm = bpm;
    const double blk = frames * s->bpm / 60 / SR;
    const bool host = playing && ppq >= 0;
    const int mode = s->v[P_PLAY];
    const bool run = host && mode != PLAY_PADS && (mode == PLAY_AUTO || s->held >= 0);   // only with the machine's PLAY
    s->gatepos = ppq > 0 ? ppq : 0;
    if (!run) {
        if (s->running) { kill_voices(s, true); s->cur = -1; s->cut = true; }
        s->running = false;
        if (mode == PLAY_PADS) {           // by hand: from one press to the next
            if (s->rec == REC_ARMED) { s->rec = REC_ON; s->ra = 0; }
            else if (s->rec == REC_STOPPING || (s->rec == REC_ON && s->take.size() + 2 * (size_t)frames > REC_MAX)) rec_finish(s, false);
        } else if (s->rec >= REC_ON) rec_finish(s, true);
        return;
    }
    if (!s->running) { s->running = true; s->cut = false; s->sent = ppq; s->fired = -1; if (mode == PLAY_AUTO) s->origin = 0; }
    double a = s->sent, b = ppq + blk;
    if (std::fabs(ppq - s->sent) > 1.0 && s->rec >= REC_ON) {   // the song jumped: fine by whole loops, else the take ends
        const double k = (ppq - s->sent) * 4 / s->len();
        if (std::fabs(k - std::round(k)) > 0.02) rec_finish(s, true);
    }
    if (std::fabs(ppq - s->sent) > 1.0) a = std::max(0.0, ppq - 0.002);
    if (s->neworigin) {   // CLIP: the pattern starts with the clip's note
        s->neworigin = false;
        s->origin = (long)std::floor(ppq * 4 + 0.5);
        a = std::min(a, s->origin / 4.0);
        s->fired = -1;
        s->eff_dirty = true;
    }
    if (b > a) { rec_block(s, a, b, frames); sequence(s, a, b, frames); s->sent = b; }
}

void silence(Inst *s) {   // nothing of before the STOP is heard at the next PLAY
    for (auto &c : s->room.d) for (auto &d : c) std::fill(d.begin(), d.end(), 0.0f);
    std::memset(s->room.damp, 0, sizeof s->room.damp);
    std::memset(s->haas, 0, sizeof s->haas); std::memset(s->lp, 0, sizeof s->lp);
    s->echo.mix = 0; s->hp = s->widlp = 0; s->str.on = false; s->str.mix = 0;
}

void render(void *p, int16_t *out, int frames) {
    Inst *s = static_cast<Inst *>(p);
    const bool stop = s->fx(PF_STOP), gate = s->fx(PF_GATE), stretch = s->fx(PF_STRETCH), eco = s->fx(PF_ECHO);
    const double brake = 60.0 / s->bpm * SR * 4 * std::pow(0.14, s->amt(PF_STOP));   // from four beats to half of one
    const int times = 2 + (int)std::lround(6 * s->amt(PF_STRETCH));
    const uint32_t dotted = (uint32_t)(60.0 / s->bpm * SR * 0.75);
    float L[128], R[128];
    while (frames > 0) {
        int n = std::min(frames, 128);
        for (int i = 0; i < s->nev; i++) if (s->ev[i].at >= s->frame) {   // stop at the next hit
            if (s->ev[i].at == s->frame) { fire(s, s->ev[i]); s->ev[i].at = -1; continue; }
            n = std::min(n, s->ev[i].at - s->frame);
            break;
        }
        std::memset(L, 0, sizeof L); std::memset(R, 0, sizeof R);
        for (Voice &v : s->vo) if (v.on) run_voice(s, v, L, R, n);
        if (stop) s->tape = std::max(0.0, s->tape - n / brake); else s->tape = 1;
        // one-knob filter: left low-pass, right high-pass
        const float fc = s->v[P_FILTER] / 100.0f, dr = s->v[P_DRIVE] / 100.0f, gn = s->v[P_OUTPUT] / 100.0f * 1.1f;
        const float g1 = 1 + 24 * s->drv * s->drv, comp = 1 / std::pow(g1, 0.42f), wet = std::min(1.0f, s->drv * 8);
        s->fcut += (fc - s->fcut) * 0.15f; s->drv += (dr - s->drv) * 0.2f;
        const bool filt = std::fabs(s->fcut) > 0.01f;
        const float hz = s->fcut < 0 ? 18000 * std::pow(0.006f, -s->fcut) : 25 * std::pow(280.0f, s->fcut);
        const float g = std::tan((float)M_PI * std::min(hz, 18000.0f) / (float)SR), k = 1.1f, a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const double gp = s->bpm / 60 / SR * 4;
        const int grain = (int)(s->v[P_GRAIN] * SR / 1000);
        for (int i = 0; i < n; i++) s->str.run(L[i], R[i], stretch, (long)std::floor((s->gatepos + (s->frame + i) * gp / 4) / 2 + 1e-6), times, grain);
        for (int i = 0; i < n; i++) {
            s->gain += (gn - s->gain) * 0.002f;
            float gt = 1;
            if (gate) { double q = (s->gatepos + (s->frame + i) * gp / 4) * 4; gt = q - std::floor(q) < 0.5 ? 1 : 1 - s->amt(PF_GATE); }
            s->gate += (gt - s->gate) * 0.02f;
            float *c[2] = {&L[i], &R[i]};
            for (int h = 0; h < 2; h++) {
                float x = *c[h];
                float v3 = x - s->lp[h][1], v1 = a1 * s->lp[h][0] + a2 * v3, v2 = s->lp[h][1] + a2 * s->lp[h][0] + a3 * v3;
                s->lp[h][0] = 2 * v1 - s->lp[h][0]; s->lp[h][1] = 2 * v2 - s->lp[h][1];
                if (filt) x = s->fcut < 0 ? v2 : x - k * v1 - v2;
                if (s->drv > 0.004f) x += (std::tanh(g1 * x) * comp - x) * wet;
                *c[h] = x * s->gate;
            }
            s->echo.run(L[i], R[i], eco, dotted, s->amt(PF_ECHO));
            s->spc += (s->v[P_SPACE] / 100.0f - s->spc) * 0.002f; s->wid += (s->v[P_WIDTH] / 100.0f - s->wid) * 0.002f;
            if (s->spc > 0.002f) {   // the send has no lows, so the kick stays dry
                float m = (L[i] + R[i]) * 0.5f;
                s->hp += (m - s->hp) * 0.045f;
                m = (m - s->hp) * s->spc * 0.9f;
                L[i] += s->room.run(0, m); R[i] += s->room.run(1, m);
            }
            s->haas[s->haasat] = R[i];
            if (s->wid > 0.002f) {   // Haas: the highs of the right side 12 ms late
                float late = s->haas[(s->haasat - 530) & 1023], &z = s->widlp;
                const float dif = late - R[i];
                z += (dif - z) * 0.05f;
                R[i] += (dif - z) * s->wid;
            }
            s->haasat = (s->haasat + 1) & 1023;
            if (!s->cut) s->open = 1;
            else if (s->open > 0 && (s->open -= 1.0f / 660) <= 0) { s->open = 0; silence(s); }   // 15 ms
            for (int h = 0; h < 2; h++) {
                float x = *c[h] * s->gain * s->open;
                if (x > 0.9f) x = 0.9f + 0.1f * std::tanh((x - 0.9f) * 10); else if (x < -0.9f) x = -0.9f + 0.1f * std::tanh((x + 0.9f) * 10);
                out[2 * i + h] = (int16_t)(x * 32767);
            }
        }
        if (s->rec >= REC_ON) {
            const int lo = std::max(s->frame, s->ra), hi = s->rb >= 0 ? std::min(s->frame + n, s->rb) : s->frame + n;
            if (hi > lo && s->take.size() + 2 * (size_t)(hi - lo) <= REC_MAX) s->take.insert(s->take.end(), out + 2 * (lo - s->frame), out + 2 * (hi - s->frame));
            if (s->rb >= 0 && s->frame + n >= s->rb) { s->rb = -1; rec_finish(s, true); }
        }
        s->frame += n; s->since += n;
        out += 2 * n; frames -= n;
    }
    playhead(s);
    seqview(s);
}

void play_slice(Inst *s, int i, float g) { s->str.on = false; if (s->brk) start_voice(s, i, false, g, ratio(s, *s->brk), 0, false, 0, 0); }

void set_int(Inst *s, int i, int x);

void midi(void *p, const uint8_t *m, int len) {
    Inst *s = static_cast<Inst *>(p);
    if (len < 2) return;
    const int t = m[0] & 0xF0, n = m[1] & 127, vel = len > 2 ? m[2] & 127 : 0;
    const bool slices = s->v[P_PADS] == PADS_SLICES;
    if (t == 0xC0) {                       // Program Change: a pattern per clip (a break, while the pads play slices)
        const int i = slices ? P_BRK : P_PTN;
        if (n < (slices ? (int)s->lib.size() : ptn_count(s))) { set_int(s, i, n); report(s, i); }
        return;
    }
    if (t == 0x90 && vel) {
        if (n >= 36 && n < 36 + MAX_SLICES && slices) play_slice(s, n - 36, 0.25f + 0.75f * vel / 127);
        else if (n >= 36) {
            if (n - 36 >= ptn_count(s)) return;
            set_int(s, P_PTN, n - 36); report(s, P_PTN); s->held = n; s->neworigin = s->v[P_PLAY] == PLAY_CLIP;
        }
        else if (n >= 24 && n < 24 + NPAT) { set_int(s, P_PAT, n - 24); report(s, P_PAT); s->held = n; s->neworigin = s->v[P_PLAY] == PLAY_CLIP; }
        else if (n >= 16 && n < 16 + NFX) s->heldperf |= 1u << (n - 16);
    } else if (t == 0x80 || t == 0x90) {
        if (n == s->held) s->held = -1;
        if (n >= 16 && n < 16 + NFX) s->heldperf &= ~(1u << (n - 16));
    } else if (t == 0xB0 && (n == 123 || n == 120)) { s->held = -1; s->heldperf = 0; kill_voices(s, false); }
}

// ---- state ----
void put_steps(std::string &o, const Step *st) {
    for (int i = 0; i < STEPS; i++) {
        const Step &x = st[i];
        if (x.slice < 0) { o += '.'; continue; }
        o += (char)('0' + x.slice);                                    // '0'..'o'
        o += (char)('A' + x.vel + 4 * x.rev + 8 * (x.roll - 1));       // 'A'..'`'
        if (x.pitch || x.fx) { o += '~'; o += (char)('A' + x.pitch + 13); o += (char)('0' + x.fx); }   // from FIJAR
    }
}
std::string save_state(const Inst *s) {
    std::string o = "jungle1\n";
    char t[64];
    for (int i = 0; i < P_COUNT; i++) if (i != P_PREV && i != P_PERF && i != P_REC && i < P_FA) { std::snprintf(t, sizeof t, "%s=%d\n", DEF[i].key, s->v[i]); o += t; }
    if (s->v[P_BRK] < (int)s->lib.size()) o += "file=" + s->lib[s->v[P_BRK]].rel + "\n";
    if (s->keep) o += "roles=" + s->roles + "\n";
    else if (s->brk) { o += "roles="; for (const Slice &x : s->brk->sl) o += (char)('0' + x.role); o += "\n"; }
    o += "ptnname=" + s->pname + "\nmade=";
    for (int i = 0; i < MADE; i++) { std::snprintf(t, sizeof t, "%u:%d ", s->seeds[i], s->style[i]); o += t; }
    o += '\n';
    for (int k = 0; k < NPAT; k++) {
        std::snprintf(t, sizeof t, "p%d=%u ", k, s->pat[k].seed);
        o += t;
        put_steps(o, s->pat[k].st);
        o += '\n';
        if (!s->mid[k].hits.empty()) o += "m" + std::to_string(k) + "=" + pack(s->mid[k]) + "\n";
    }
    size_t from = s->edits.size(), room = o.size();   // edited patterns, the newest first if they did not all fit
    while (from) {
        const Edit &e = s->edits[from - 1];
        std::string q; put_steps(q, e.st);
        if ((room += q.size() + e.name.size() + e.rel.size() + 8) > STATE_ROOM) break;
        from--;
    }
    for (; from < s->edits.size(); from++) { const Edit &e = s->edits[from]; o += "edit=" + e.name + "\t" + e.rel + "\t"; put_steps(o, e.st); o += "\n"; }
    return o;
}
void get_steps(const std::string &x, size_t c, Step *st) {
    for (int i = 0; i < STEPS; i++) {
        Step &y = st[i];
        y = Step();
        if (c >= x.size()) continue;
        if (x[c] == '.') { c++; continue; }
        if (c + 1 >= x.size()) break;
        y.slice = (int8_t)clampi(x[c] - '0', 0, MAX_SLICES - 1);
        int f = clampi(x[c + 1] - 'A', 0, 31);
        y.vel = f & 3; y.rev = f >> 2 & 1; y.roll = (int8_t)((f >> 3) + 1);
        c += 2;
        if (c + 2 < x.size() && x[c] == '~') { y.pitch = (int8_t)clampi(x[c + 1] - 'A' - 13, -13, 13); y.fx = (int8_t)clampi(x[c + 2] - '0', 0, 2); c += 3; }
    }
}
void load_state(Inst *s, const std::string &st) {
    if (st.compare(0, 7, "jungle1")) return;
    std::string file;
    for (Midi &m : s->mid) m = Midi();
    s->edits.clear(); s->undo.clear(); s->sel = -1;
    s->pname.clear(); s->v[P_VARY] = 0;
    s->v[P_PADS] = PADS_SLICES;            // what the notes of a version 1 project do
    for (size_t a = 0; a < st.size();) {
        size_t e = st.find('\n', a);
        if (e == std::string::npos) e = st.size();
        std::string ln = st.substr(a, e - a);
        a = e + 1;
        size_t q = ln.find('=');
        if (q == std::string::npos) continue;
        std::string k = ln.substr(0, q), x = ln.substr(q + 1);
        if (k == "file") file = x;
        else if (k == "roles") s->roles = x;
        else if (k == "ptnname") s->pname = x;
        else if (k == "edit") {
            const size_t t1 = x.find('\t'), t2 = t1 == std::string::npos ? t1 : x.find('\t', t1 + 1);
            if (t2 == std::string::npos || s->edits.size() >= EDITS) continue;
            Edit e;
            e.name = x.substr(0, t1); e.rel = x.substr(t1 + 1, t2 - t1 - 1);
            get_steps(x, t2 + 1, e.st);
            s->edits.push_back(e);
        }
        else if (k == "made") {
            const char *c = x.c_str();
            for (int i = 0; i < MADE; i++) {
                unsigned a; int b, n = 0;
                if (std::sscanf(c, "%u:%d %n", &a, &b, &n) < 2 || !n) break;
                s->seeds[i] = a; s->style[i] = clampi(b, 0, 5); c += n;
            }
        }
        else if (k.size() == 2 && k[0] == 'p' && k[1] >= '0' && k[1] < '0' + NPAT) {
            Pattern &p = s->pat[k[1] - '0'];
            p.seed = (uint32_t)std::strtoul(x.c_str(), nullptr, 10);
            size_t c = x.find(' ');
            if (c == std::string::npos) continue;
            get_steps(x, c + 1, p.st);
        } else if (k.size() == 2 && k[0] == 'm' && k[1] >= '0' && k[1] < '0' + NPAT) s->mid[k[1] - '0'] = unpack(x);
        else for (int i = 0; i < P_COUNT; i++) if (k == DEF[i].key && i < P_FA) s->v[i] = clampi(std::atoi(x.c_str()), DEF[i].lo, DEF[i].hi);
    }
    s->v[P_PLAY] = PLAY_AUTO;              // CLIP and PADS are not on the screen any more
    bool ok = file.empty();
    { std::lock_guard<std::mutex> l(s->mx); if (s->found_new) { s->found_new = false; for (Entry &e : s->found) s->lib.push_back(e); s->found.clear(); s->mlib.insert(s->mlib.end(), s->mfound.begin(), s->mfound.end()); s->mfound.clear(); } }
    if (s->pname.empty()) { s->custom = true; s->pname = "PROYECTO"; }
    find_ptn(s);
    for (size_t i = 0; i < s->lib.size() && !ok; i++) if (s->lib[i].rel == file) { s->v[P_BRK] = (int)i; ok = true; }
    for (size_t i = 0; i < s->lib.size() && !ok; i++) if (base_name(s->lib[i].rel) == base_name(file)) { s->v[P_BRK] = (int)i; ok = true; }   // moved
    s->keep = true;
    if (ok) request(s); else s->msg = "No encuentro el break: " + base_name(file);
    dirty(s);
}

// ---- export: the pattern as it sounds now, one MIDI file (notes 36 + slice) and one WAV loop with its tempo ----
void put32(std::string &o, uint32_t x) { for (int i = 0; i < 4; i++) o += (char)(x >> (8 * i)); }
void put16(std::string &o, int x) { o += (char)x; o += (char)(x >> 8); }
bool write_file(const std::string &p, const std::string &d) {
    FILE *f = std::fopen(p.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(d.data(), 1, d.size(), f) == d.size();
    return !std::fclose(f) && ok;
}
std::string midi_file(const Step *st, int len, double bpm, int swing) {
    struct E { int t; uint8_t a, b, c; };
    std::vector<E> ev;
    for (int i = 0; i < len; i++) {
        const Step &x = st[i];
        if (x.slice < 0 || !x.vel) continue;
        int next = 1;
        while (i + next < len && st[i + next].slice < 0) next++;
        for (int j = 0; j < x.roll; j++) {
            int t = i * 120 + (i & 1 ? swing * 120 / 200 : 0) + j * 120 / x.roll, d = x.roll > 1 ? 120 / x.roll : next * 120 - (i & 1 ? swing * 120 / 200 : 0);
            ev.push_back({t, 0x90, (uint8_t)(36 + x.slice), (uint8_t)(x.vel == 3 ? 120 : x.vel == 2 ? 80 : 40)});
            ev.push_back({t + std::max(10, d - 2), 0x80, (uint8_t)(36 + x.slice), 0});
        }
    }
    std::stable_sort(ev.begin(), ev.end(), [](const E &x, const E &y) { return x.t != y.t ? x.t < y.t : x.a < y.a; });
    std::string k;
    auto var = [&k](int x) { if (x >= 16384) k += (char)(x >> 14 | 128); if (x >= 128) k += (char)((x >> 7 & 127) | 128); k += (char)(x & 127); };
    const int us = (int)(60e6 / bpm + 0.5);
    k.append("\0\xFF\x03\x0EJungle Machine", 18);   // tells read_midi() that note 36 is slice 1
    var(0); k += "\xFF\x51\x03"; k += (char)(us >> 16); k += (char)(us >> 8); k += (char)us;
    int last = 0;
    for (const E &e : ev) { var(e.t - last); last = e.t; k += (char)e.a; k += (char)e.b; k += (char)e.c; }
    var(std::max(0, len * 120 - last)); k += "\xFF\x2F"; k += '\0';
    std::string o("MThd\0\0\0\6\0\0\0\1\1\xE0MTrk", 18);   // format 0, 480 ticks a beat
    for (int i = 3; i >= 0; i--) o += (char)(k.size() >> (8 * i));
    return o + k;
}

std::string wav_file(const std::vector<int16_t> &pcm, double bpm, int beats) {
    std::string w = "RIFF";
    const uint32_t data = (uint32_t)pcm.size() * 2;
    put32(w, 4 + 24 + 8 + data + 32); w += "WAVEfmt "; put32(w, 16); put16(w, 1); put16(w, 2); put32(w, 44100); put32(w, 176400); put16(w, 4); put16(w, 16);
    w += "data"; put32(w, data);
    for (int16_t x : pcm) put16(w, x);
    float tempo = (float)bpm; uint32_t tb; std::memcpy(&tb, &tempo, 4);
    w += "acid"; put32(w, 24); put32(w, 0); put16(w, 60); put16(w, (int)0x8000); put32(w, 0); put32(w, (uint32_t)beats); put16(w, 4); put16(w, 4); put32(w, tb);
    return w;
}
// "<folder>/<name> <tempo> BPM <tag>01", the first number that is free
std::string free_name(const std::string &d, const std::string &name, double bpm, const std::string &tag) {
    mkdir(d.c_str(), 0775);
    std::string base;
    struct stat st;
    for (int k = 1; k < 1000; k++) {
        char q[48];
        std::snprintf(q, sizeof q, " %d BPM %s%02d", (int)(bpm + 0.5), tag.c_str(), k);
        base = name + q;
        if (stat((d + "/" + base + ".wav").c_str(), &st)) break;
    }
    return base;
}
void write_take(const std::string &dir, const Job &j, std::string &msg) {
    const double bpm = std::atof(j.b.c_str());
    const std::string d = export_dir(dir), base = free_name(d, j.a, bpm, "REC");
    msg = write_file(d + "/" + base + ".wav", wav_file(j.pcm, bpm, std::max(1, (int)std::lround(j.pcm.size() / 2 / SR * bpm / 60)))) ? "Grabado: " + base : "No se pudo escribir en Jungle Export";
}

void *create_sync(const std::string &dir);
void destroy(void *p);
void run_export(const std::string &dir, const Job &j, std::string &msg) {
    Inst *t = static_cast<Inst *>(create_sync(dir));
    if (!t) return;
    load_state(t, j.a);
    poll(t);
    t->bpm = std::atof(j.b.c_str());
    if (!t->brk) { msg = "No se pudo exportar"; destroy(t); return; }
    // the variation layer is already written into the pattern (export_now)
    t->v[P_PLAY] = PLAY_AUTO;
    const int len = t->len(), frames = (int)(len / 4 * 60 / t->bpm * SR + 0.5);
    std::vector<int16_t> pcm;
    int16_t buf[256];
    for (int pass = 0, n = 0; pass < 2; pass++) {   // the second time round, so the loop's tail is in its start
        for (; n < frames * (pass + 1); n += 128) {
            song_pos(t, n * t->bpm / 60 / SR, t->bpm, 1, 128);
            render(t, buf, 128);
            for (int i = 0; i < 128; i++) if (n + i >= frames && n + i < 2 * frames) { pcm.push_back(buf[2 * i]); pcm.push_back(buf[2 * i + 1]); }
        }
    }
    const std::string d = export_dir(dir), base = free_name(d, t->brk->name + " - " + file_name(t->pname), t->bpm, "");
    const bool ok = write_file(d + "/" + base + ".wav", wav_file(pcm, t->bpm, len / 4)) && write_file(d + "/" + base + ".mid", midi_file(t->pat[t->v[P_PAT]].st, len, t->bpm, t->v[P_SWING]));
    msg = ok ? "Exportado: " + base : "No se pudo escribir en Jungle Export";
    destroy(t);
}

void commit(Inst *s) {   // FIJAR: what sounds now becomes the pattern; the variation knobs go to 0
    if (!s->brk) return;
    effective(s, s->eff_loop < 0 ? 0 : s->eff_loop);
    std::memcpy((void *)s->pat[s->v[P_PAT]].st, (const void *)s->eff, sizeof s->eff);
    for (int i : {(int)P_MUTATE, (int)P_GHOST, (int)P_ROLL, (int)P_REVERSE, (int)P_FILL, (int)P_CHAOS, (int)P_VARY}) { s->v[i] = 0; report(s, i); }
    dirty(s);
}
void export_now(Inst *s) {
    if (!s->brk) { s->msg = "Primero elige un break"; return; }
    effective(s, s->eff_loop < 0 ? 0 : s->eff_loop);
    const int k = s->v[P_PAT];
    Pattern keep = s->pat[k];
    int sv[P_COUNT];
    std::memcpy(sv, s->v, sizeof sv);
    std::memcpy((void *)s->pat[k].st, (const void *)s->eff, sizeof s->eff);
    for (int i : {(int)P_MUTATE, (int)P_GHOST, (int)P_ROLL, (int)P_REVERSE, (int)P_FILL, (int)P_CHAOS, (int)P_VARY}) s->v[i] = 0;
    Job j;
    j.kind = 2;
    j.a = save_state(s);
    char t[32];
    std::snprintf(t, sizeof t, "%.4f", s->bpm);
    j.b = t;
    s->pat[k] = keep;
    std::memcpy(s->v, sv, sizeof sv);
    s->msg = "Exportando...";
    { std::lock_guard<std::mutex> l(s->mx); s->jobs.push_back(j); }
    s->cv.notify_one();
}

void set_int(Inst *s, int i, int x) {
    x = clampi(x, DEF[i].lo, DEF[i].hi);
    if (i == P_BRK) {
        s->slot = x >= (int)s->lib.size() ? x : -1;
        if (s->slot >= 0) return;
    }
    if (i == P_PTN) { s->ptnslot = x >= ptn_count(s) ? x : -1; if (s->v[i] != x || s->custom) choose(s, x); return; }
    if (s->v[i] == x) return;
    s->v[i] = x;
    if (i >= P_FX && i < P_FA) turned(s, i - P_FX);
    if (i >= P_FA) s->turn[i - P_FA] = 0;
    switch (i) {
        case P_BRK: s->keep = false; if (s->v[P_PART] != 1) { s->v[P_PART] = 1; report(s, P_PART); } request(s); break;
        case P_BEATS: case P_PART: case P_SENS: s->keep = false; request(s); break;
        case P_CHOP: case P_VARIETY: case P_REPEAT: if (s->v[P_PTN] >= 1 && s->v[P_PTN] <= MADE) apply_ptn(s); break;
        case P_REC: rec_press(s, x != 0); break;
        case P_PAT: case P_BARS: dirty(s); break;
        case P_MUTATE: case P_GHOST: case P_ROLL: case P_REVERSE: case P_FILL: case P_CHAOS: case P_LOCK: case P_VARY: s->eff_dirty = true; break;
        default: break;
    }
}

void tap_step(Inst *s, int i) {
    if (!s->brk || i < 0 || i >= s->len()) return;
    Step &x = s->pat[s->v[P_PAT]].st[i];
    const int n = (int)s->brk->sl.size();
    const bool empty = x.slice < 0;
    if (empty) { x = Step(); x.slice = (int8_t)std::max(0, s->brk->at[i % s->brk->steps]); }   // a tap on a hole puts a hit there
    switch (s->v[P_TOOL]) {
        case 0: if (!empty) x.vel = x.vel ? 0 : 3; break;
        case 1: if (!empty) { x.slice = (int8_t)((x.slice + 1) % n); x.vel = 3; } play_slice(s, x.slice, 1); break;
        case 2: if (!empty) x.roll = (int8_t)(x.roll % 4 + 1); break;
        case 3: if (!empty) x.rev = !x.rev; break;
        case 5: {   // semitones, in the order jungle uses them most
            static const int8_t P[9] = {0, 3, 5, 7, 12, -12, -7, -5, -3};
            int at = 0;
            for (int j = 0; j < 9; j++) if (P[j] == x.pitch) at = j;
            if (!empty) x.pitch = P[(at + 1) % 9];
            if (s->brk) start_voice(s, x.slice, false, 1, ratio(s, *s->brk) * std::pow(2.0, x.pitch / 12.0), 0, x.rev != 0, 0, 0);
            break;
        }
        default: if (!empty) x.vel = x.vel > 1 ? x.vel - 1 : 3; break;
    }
    dirty(s);
}

void lib_pick(Inst *s, int slot) {
    int i = s->libpage * LIB + slot;
    if (i < (int)s->lib.size()) { set_int(s, P_BRK, i); report(s, P_BRK); }
}
int lib_pages(const Inst *s) { return std::max(1, ((int)s->lib.size() + LIB - 1) / LIB); }

int ptn_pages(const Inst *s) { return (ptn_count(s) + LIB - 1) / LIB; }

int suffix(const char *k) { return std::atoi(k + 3) - 1; }   // "st_12" -> 11

void set_param(void *p, const char *k, const char *val) {
    Inst *s = static_cast<Inst *>(p);
    poll(s);
    if (!std::strcmp(k, "state")) { load_state(s, val); return; }
    if (!std::strncmp(k, "st_", 3)) { tap_step(s, suffix(k)); return; }
    if (!std::strncmp(k, "tint_", 5)) return;
    if (!std::strncmp(k, "sl_", 3)) {
        int i = suffix(k);
        if (!s->brk || i < 0 || i >= (int)s->brk->sl.size()) return;
        if (s->v[P_STOOL]) { int &r = s->brk->sl[i].role; r = r % 5 + 1; dirty(s); }
        play_slice(s, i, 1);
        return;
    }
    const int x = (int)std::lrint(std::atof(val));
    if (!std::strncmp(k, "lb_", 3)) { if (x) lib_pick(s, suffix(k)); return; }
    if (!std::strncmp(k, "pl_", 3)) { const int i = s->ptnpage * LIB + suffix(k); if (x && i < ptn_count(s)) { set_int(s, P_PTN, i); report(s, P_PTN); } return; }
    if (!std::strncmp(k, "wv_", 3) || !std::strncmp(k, "ph_", 3) || !std::strncmp(k, "mb_", 3)) return;
    if (!std::strcmp(k, "q_x") || !std::strcmp(k, "q_y")) { finger(s, k[2] == 'x', x); return; }
    if (!std::strcmp(k, "q_page")) { if (s->touch != Inst::HELD) { s->page = clampi(x, 0, 1); seqview(s); } return; }
    if (!std::strncmp(k, "gr_", 3) || !std::strncmp(k, "ln_", 3) || !std::strncmp(k, "sn_", 3)) return;
    for (int i = 0; i < P_COUNT; i++) if (!std::strcmp(k, DEF[i].key)) { set_int(s, i, x); return; }
    if (!x) return;   // buttons
    if (!std::strcmp(k, "q_pprev") || !std::strcmp(k, "q_pnext")) {
        const int n = ptn_count(s);
        set_int(s, P_PTN, s->custom ? 0 : (s->v[P_PTN] + (k[3] == 'n' ? 1 : n - 1)) % n); report(s, P_PTN);
    } else if (!std::strncmp(k, "q_", 2)) note_button(s, k + 2);
    else if (!std::strcmp(k, "gen")) make_new(s);
    else if (!std::strcmp(k, "commit")) commit(s);
    else if (!std::strcmp(k, "export")) export_now(s);
    else if (!std::strcmp(k, "pg_prev")) s->libpage = std::max(0, s->libpage - 1);
    else if (!std::strcmp(k, "pg_next")) s->libpage = std::min(lib_pages(s) - 1, s->libpage + 1);
    else if (!std::strcmp(k, "pt_prev")) s->ptnpage = (s->ptnpage + ptn_pages(s) - 1) % ptn_pages(s);
    else if (!std::strcmp(k, "pt_next")) s->ptnpage = (s->ptnpage + 1) % ptn_pages(s);
}

int get_param(void *p, const char *k, char *b, int n) {
    Inst *s = static_cast<Inst *>(p);
    // read many times a second; the 0.02 keeps a host that rounds down on the right frame
    if (k[0] == 'w' && k[1] == 'v' && k[2] == '_') { const int i = suffix(k); return std::snprintf(b, n, "%d.02", i >= 0 && i < WAVE ? s->wv[i] : 0); }
    if (k[0] == 'p' && k[1] == 'h' && k[2] == '_') { const int i = suffix(k); return std::snprintf(b, n, "%d.02", i >= 0 && i < HEADS ? s->ph[i] : 0); }
    if ((k[0] == 'g' && k[1] == 'r' && k[2] == '_') || (k[0] == 'l' && k[1] == 'n' && k[2] == '_')) {
        const int i = suffix(k);
        return std::snprintf(b, n, "%d.02", i < 0 || i >= SHOWN ? 0 : k[0] == 'g' ? s->grid[i] : s->lane[i]);
    }
    if (k[0] == 's' && k[1] == 'n' && k[2] == '_') {
        const int i = s->page * SHOWN + suffix(k);
        const Step *st = s->pat[s->v[P_PAT]].st;
        return i >= 0 && i < s->len() && note_at(s, st[i]) ? std::snprintf(b, n, "%d", st[i].slice + 1) : std::snprintf(b, n, " ");
    }
    if (k[0] == 'q' && k[1] == '_') {
        const char *q = k + 2;
        if (!std::strcmp(q, "x") || !std::strcmp(q, "y")) return std::snprintf(b, n, "%d", q[0] == 'x' ? s->gx : s->gy);
        if (!std::strcmp(q, "page")) return std::snprintf(b, n, "%d", s->page);
        const Step *st = s->pat[s->v[P_PAT]].st;
        const Step *x = s->sel >= 0 && s->sel < s->len() && note_at(s, st[s->sel]) ? &st[s->sel] : nullptr;
        if (!std::strcmp(q, "name")) return std::snprintf(b, n, "%s%s", s->pname.c_str(), !s->custom && find_edit(s, s->pname) ? "  (EDITADO)" : "");
        if (!std::strcmp(q, "info")) {
            if (s->none) return std::snprintf(b, n, "ESTE BREAK NO TIENE GOLPES DE %s", ROLE[s->none]);
            if (!x) return std::snprintf(b, n, "TOCA UNA NOTA PARA ELEGIRLA");
            char r[32] = "";
            if (x->roll > 1) std::snprintf(r, sizeof r, "   ROLL x%d", x->roll);
            return std::snprintf(b, n, "%s   COMPAS %d, PASO %d%s%s%s", ROLE[s->brk->sl[x->slice].role], s->sel / 16 + 1, s->sel % 16 + 1, x->vel ? "" : "   MUTEADA", r, x->rev ? "   REVERSA" : "");
        }
        if (!std::strcmp(q, "slice")) return x ? std::snprintf(b, n, "%d", x->slice + 1) : std::snprintf(b, n, "-");
        if (!std::strcmp(q, "tone")) return x ? std::snprintf(b, n, x->pitch ? "%+d" : "%d", x->pitch) : std::snprintf(b, n, "-");
        return 0;
    }
    if (!std::strcmp(k, "display_rev")) return std::snprintf(b, n, "%u", s->rev);
    if (k[0] == 's' && k[1] == 't' && k[2] == '_') {
        const int i = suffix(k);
        if (std::strstr(k, "_on")) return std::snprintf(b, n, "%d", s->running && s->cur == i ? 1 : 0);
        if (i < 0 || i >= s->len() || !s->brk) return std::snprintf(b, n, " ");
        const Step &x = s->pat[s->v[P_PAT]].st[i];
        if (x.slice < 0) return std::snprintf(b, n, " ");
        char r[24] = "";
        if (x.pitch) std::snprintf(r, sizeof r, "%+d", x.pitch);
        if (x.roll > 1) std::snprintf(r + std::strlen(r), sizeof r - std::strlen(r), "x%d", x.roll);
        return std::snprintf(b, n, "%s%s%d%s", !x.vel ? "M" : x.vel == 1 ? "." : "", x.rev ? "<" : "", x.slice + 1, r);
    }
    if (!std::strncmp(k, "tint_", 5)) { int i = std::atoi(k + 5) - 1; return std::snprintf(b, n, "%d", i >= 0 && i < STEPS ? s->tint[i] : 0); }
    if (k[0] == 's' && k[1] == 'l' && k[2] == '_') {
        if (std::strstr(k, "_on")) return 0;
        const int i = suffix(k);
        if (!s->brk || i < 0 || i >= (int)s->brk->sl.size()) return std::snprintf(b, n, " ");
        return std::snprintf(b, n, "%d %s", i + 1, ROLE[s->brk->sl[i].role]);
    }
    if (k[0] == 'l' && k[1] == 'b' && k[2] == '_') {
        const int i = s->libpage * LIB + suffix(k);
        if (std::strstr(k, "_on")) return std::snprintf(b, n, "%d", i == s->v[P_BRK] && !s->lib.empty() ? 1 : 0);
        return std::snprintf(b, n, "%s", i >= 0 && i < (int)s->lib.size() ? base_name(s->lib[i].rel).c_str() : " ");
    }
    if (!std::strncmp(k, "pl_", 3)) {
        const int i = s->ptnpage * LIB + suffix(k);
        if (std::strstr(k, "_on")) return std::snprintf(b, n, "%d", i == s->v[P_PTN] && !s->custom ? 1 : 0);
        return std::snprintf(b, n, "%s", i < ptn_count(s) ? (ptn_name(s, i) + (find_edit(s, ptn_name(s, i)) ? " *" : "")).c_str() : " ");
    }
    if (!std::strncmp(k, "ptn:", 4)) { const std::string x = ptn_name(s, std::atoi(k + 4)); return std::snprintf(b, n, "%s", x.empty() ? "-" : x.c_str()); }
    if (!std::strcmp(k, "ptname")) return std::snprintf(b, n, "%s", s->pname.c_str());
    if (!std::strcmp(k, "ptinfo")) return std::snprintf(b, n, "%d / %d", s->ptnpage + 1, ptn_pages(s));
    if (!std::strncmp(k, "mb_", 3)) return std::strstr(k, "_on") ? 0 : std::snprintf(b, n, " ");
    for (int i = 0; i < P_COUNT; i++) if (!std::strcmp(k, DEF[i].key)) return std::snprintf(b, n, "%d", i == P_BRK && s->slot >= 0 ? s->slot : i == P_PTN && s->ptnslot >= 0 ? s->ptnslot : s->v[i]);
    if (!std::strncmp(k, "brk:", 4)) { size_t i = (size_t)std::atoi(k + 4); return std::snprintf(b, n, "%s", i < s->lib.size() ? base_name(s->lib[i].rel).c_str() : "-"); }
    if (!std::strcmp(k, "bname")) return std::snprintf(b, n, "%s", s->v[P_BRK] < (int)s->lib.size() ? base_name(s->lib[s->v[P_BRK]].rel).c_str() : "SIN BREAKS");
    if (!std::strcmp(k, "binfo")) {
        if (!s->brk) return std::snprintf(b, n, "-");
        char pt[40] = "";
        if (s->brk->parts > 1) std::snprintf(pt, sizeof pt, "   PARTE %d/%d", s->brk->part + 1, s->brk->parts);
        return std::snprintf(b, n, "%.1f BPM   %d SLICES   %d/%d%s", s->brk->bpm, (int)s->brk->sl.size(), s->v[P_BRK] + 1, (int)s->lib.size(), pt);
    }
    if (const char *u = std::strstr(k, "_v")) {   // the little displays: "tune_v" -> "+3"
        for (int i : {(int)P_CHOP, (int)P_SWING, (int)P_TUNE, (int)P_LENGTH, (int)P_FILTER, (int)P_DRIVE, (int)P_VARY, (int)P_SPACE, (int)P_OUTPUT})
            if (!u[2] && std::strlen(DEF[i].key) == (size_t)(u - k) && !std::strncmp(k, DEF[i].key, u - k))
                return std::snprintf(b, n, i == P_TUNE || i == P_FILTER ? "%+d" : "%d%%", s->v[i]);
    }
    if (!std::strcmp(k, "msg")) return std::snprintf(b, n, "%s", s->msg.c_str());
    if (!std::strcmp(k, "pginfo")) return std::snprintf(b, n, "PAG %d / %d   (%d)", s->libpage + 1, lib_pages(s), (int)s->lib.size());
    if (!std::strcmp(k, "state")) { std::string o = save_state(s); if ((int)o.size() >= n) return 0; std::memcpy(b, o.c_str(), o.size() + 1); return (int)o.size(); }
    return 0;
}

Inst *make(const std::string &dir) {
    Inst *s = new (std::nothrow) Inst();
    if (!s) return nullptr;
    s->dir = dir;
    if (!dir.empty()) scan(dir, "", s->lib);
    // the amens come first
    std::stable_partition(s->lib.begin(), s->lib.end(), [](const Entry &e) { return strcasestr(e.rel.c_str(), "amen") != nullptr; });
    s->pname = ptn_name(s, 0);
    s->rnd = (uint32_t)std::chrono::steady_clock::now().time_since_epoch().count() | 1;
    return s;
}
void *create_sync(const std::string &dir) {
    Inst *s = make(dir);
    if (s) { s->sync = true; std::vector<Entry> m; scan_drives(s->lib, m); }
    return s;
}
void *create(const char *dir) {
    Inst *s = make(dir ? dir : "");
    if (!s) return nullptr;
    try { s->th = std::thread(worker, s); } catch (...) { s->sync = true; }
    request(s);
    s->hands = true;
    touch::open();
    return s;
}
void destroy(void *p) {
    Inst *s = static_cast<Inst *>(p);
    { std::lock_guard<std::mutex> l(s->mx); s->quit = true; }
    s->cv.notify_all();
    if (s->th.joinable()) s->th.join();
    if (s->hands) touch::close();
    delete s;
}

const mpc_engine_t ENGINE = {create, destroy, midi, set_param, get_param, render, nullptr, song_pos};
}  // namespace

extern "C" const mpc_engine_t *mpc_engine(void) { return &ENGINE; }

// What the engine changed itself (step colours, FIJAR, a pattern picked by MIDI), so the screen follows
extern "C" int mpc_engine_changed(void *inst, char *key, int len) {
    Inst *s = static_cast<Inst *>(inst);
    for (int i = 0; i < P_COUNT; i++) if (s->ch_par >> i & 1) { s->ch_par &= ~(1ull << i); std::snprintf(key, len, "%s", DEF[i].key); return 1; }
    if (s->ch_tint) { int i = __builtin_ctzll(s->ch_tint); s->ch_tint &= s->ch_tint - 1; std::snprintf(key, len, "tint_%d", i + 1); return 1; }
    return 0;
}

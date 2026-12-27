// Pattern generator (which slice plays on each 16th) and the live variation layer (mutate, ghost, roll, reverse, fills, chaos).
#pragma once
#include "brk.hpp"
#include <cstdint>

namespace jb {
const int STEPS = 64;
enum { FX_NONE = 0, FX_STOP = 1, FX_CHOKE = 2 };   // tape stop inside the step, very short stab

struct Step {
    int8_t slice = -1;      // -1: nothing new, the last slice rings on
    int8_t roll = 1;        // 1..4 hits inside the step
    int8_t rev = 0;
    int8_t vel = 3;         // 0 (muted) .. 3 (full)
    int8_t pitch = 0;       // semitones
    int8_t fx = 0;
};
struct Pattern { uint32_t seed = 1; Step st[STEPS]; };

struct GenCfg { int chop = 50, variety = 35, repeat = 50, style = 0; };
struct VarCfg { int mutate = 0, ghost = 0, roll = 0, reverse = 0, fill = 0, chaos = 0, bars = 4; bool lock = true; };

struct Rng {
    uint32_t s;
    explicit Rng(uint32_t x) : s(x * 2654435761u ^ 0x9E3779B9u) { if (!s) s = 1; for (int i = 0; i < 4; i++) next(); }
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    int n(int k) { return (int)((next() >> 8) % (uint32_t)k); }
    float f() { return (next() >> 8) / 16777216.0f; }
};

void generate(Pattern &p, const Break &b, const GenCfg &c);
void vary(const Step *in, Step *out, const Break &b, const VarCfg &v, uint32_t seed, bool always_fill);
}  // namespace jb

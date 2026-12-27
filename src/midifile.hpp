// MIDI files as patterns: reads the first four bars and fits their notes to the slices of any break.
#pragma once
#include "pattern.hpp"
#include <string>
#include <vector>

namespace jb {
struct Hit { uint8_t step, note, vel, roll; };   // vel 1..3
struct Midi {
    std::string name;
    int map = 0;                // MAP_*
    std::vector<Hit> hits;      // at most one a step, in order
};
enum { MAP_SLICES, MAP_AMEN, MAP_DRUMS, MAP_SOURCE };
// note 36 = slice 1 | note 48 = first of the 46 hits of the 4-bar amen | GM drums | a break played straight through, one note after another

bool read_midi(const std::string &path, Midi &m);
void to_pattern(const Midi &m, const Break &b, Pattern &p);
std::string pack(const Midi &m);
Midi unpack(const std::string &s);
}  // namespace jb

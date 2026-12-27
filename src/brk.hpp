// Break loading and analysis: WAV reader, tempo from the loop length, onset slices on a 16th grid, drum role of each slice.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace jb {
enum Role { R_NONE = 0, R_KICK = 1, R_SNARE = 2, R_HAT = 3, R_GHOST = 4, R_PERC = 5 };
const int MAX_SLICES = 64;
const int WAVE = 124;             // columns of the waveform on the screen

// The amen as it was played, four bars of 16ths: kick, snare, hat, ghost snare
const char AMEN[] = "K.K.S.hshsKKS.hs" "K.K.S.hshsKKS.hs" "K.K.S.hshsK.h.S." "hsKKS.hshsK.h.S.";

struct Slice {
    int start = 0, end = 0;     // frames
    int step = 0;               // 16th of the source loop
    float late = 0;             // how far behind the grid the hit is, in 16ths (-0.5..0.5)
    float feel = 0;             // the same against its own bar, so a drummer who drifts does not drag every pattern
    int role = R_HAT;
    float level = 0;            // peak rms, 0..1 of the loudest slice
};

struct Break {
    std::string rel, name;
    std::vector<int16_t> pcm;   // interleaved stereo
    int frames = 0, rate = 44100;
    double bpm = 170;           // tempo of the source
    int steps = 32;             // 16ths used (at most 64)
    int parts = 1, part = 0;    // 4-bar sections in a longer file
    int first = 0;              // first frame of the section
    std::vector<Slice> sl;
    int last = 0;               // where the section ends
    uint8_t wave[WAVE];         // peak of each column, 0..15
    uint8_t wsl[WAVE];          // the slice in each column
    bool wst[WAVE];             // a slice starts in this column
    int at[64];                 // slice that starts on source step n, or -1
};

// beats: 0 = from the length (and a tempo in the file name), else the loop's number of beats. sens 0..100. nullptr when unreadable.
std::shared_ptr<Break> load_break(const std::string &path, const std::string &rel, int beats, int part, int sens);
}  // namespace jb

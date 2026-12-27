// Which Q-Links of an Akai Force are being touched, and whether the knobs show our effects (Q-Links 9-16).
//
// MPC tells a plugin that a parameter moved, never that a knob was touched or let go. The Force's own control surface is a USB
// device inside the box, and the kernel's USB monitor (/dev/usbmonN, read only) shows what it and MPC say to each other:
//   surface -> MPC   note 0x53 + k on / off          knob k (0-7) touched / let go
//   MPC -> surface   F0 47 7F 40 0B ... F7           pixels of the small display over knob k
// The displays hold the name of what each knob moves now, so they tell bank 1 (Q-Links 1-8) from bank 2 (9-16), and this plugin
// from another. Our effects are the parameters called "FX ...".
// Nothing is written anywhere. Without the monitor, or on another MPC, seen() stays false.
#pragma once
#include <cstddef>
#include <cstdint>

namespace touch {
enum { KNOBS = 8 };

// What the two streams say. One thread feeds it; no locks.
struct Surface {
    uint32_t down = 0;                     // knobs touched now
    uint32_t fx = 0;                       // displays whose name starts with "FX"
    bool any = false;                      // a touch has been seen: this can be trusted
    uint32_t redraw = 0;                   // moves when the name of a knob nobody is touching is drawn again
    void in(const uint8_t *d, size_t n, long ms);    // USB-MIDI packets from the surface
    void out(const uint8_t *d, size_t n, long ms);   // ... and to it
private:
    void pixels(long ms);
    uint8_t px[KNOBS][4][128] = {};        // a byte is 8 rows, the lowest bit on top
    long last[KNOBS] = {-9999, -9999, -9999, -9999, -9999, -9999, -9999, -9999};
    uint8_t sx[16][1024];
    size_t sn[16] = {};
    const uint8_t *msg = nullptr; size_t mlen = 0;
};
bool starts_fx(const uint8_t *page0, const uint8_t *page1);   // the name in rows 0-15

void open();                               // one reader for all the instances
void close();
bool seen();
uint32_t held();                           // the effects whose knob is touched now (bit k = Q-Link 9 + k)
uint32_t down();                           // the knobs touched now, whatever they move
uint32_t names();                          // displays that say "FX ..."
uint32_t seen_events(); uint32_t lost_events();   // for tools/touchprobe.cpp
void moved(int k);                         // effect k was turned: if its knob is touched, the knobs show the effects
}

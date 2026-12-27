# Jungle Machine

A jungle break plugin for Akai Force and MPC standalone (VST2, Gen1 armv7 and Gen2 aarch64). It slices a break, plays
it back in new patterns and lets you edit every hit. The screen is in Spanish. Instructions in Spanish: [LEEME.txt](LEEME.txt).

![Main page](docs/screenshot.png)

## Features
- The break drawn with its slices (kick, snare, hats and ghosts in different colours) and a moving playhead.
- 15 generated patterns, NUEVO to make another one, VARIAR to drift from the pattern on every pass, and your own `.mid` files.
- SECUENCIA: a note editor. Move, mute, delete, roll, reverse and set the volume, pitch and slice of each hit.
- Eight effects on Q-Links 9 to 16 that sound while you touch the knob: roll, stutter, reverse, tape stop, half, gate, stretch, echo.
- Record what sounds to WAV and export the pattern as WAV and MIDI.
- Plays only while the MPC plays. Patterns can be picked with notes or Program Change.

| Note editor | Effects |
|---|---|
| ![](docs/sequencer.png) | ![](docs/effects.png) |

## No samples included
Bring your own break: put a WAV named `Amen.wav` in a folder called `breaks` inside the plugin folder, or any WAVs in a
folder called `Breaks` at the root of a drive. MIDI patterns go in a folder whose name starts with `Patrones` at the root of a drive.

## Install
Download the zip for your machine from [Releases](../../releases): `armv7` for Gen1 (Force, MPC Live / Live II, One, X, Key 61),
`aarch64` for Gen2. Copy the folder inside `portable/` into `VST2 Plugins` on the device's drive, with External Plugin
Support on (MPC OS 3.10.1 or later). `INSTALL.md` in the zip has the details. The Gen2 build has not been tried on hardware.

## How it knows you touch a Q-Link
MPC does not tell plugins when a knob is touched. On the Force, Jungle Machine reads it from the USB traffic between
the Force and its own panel (`/dev/usbmonN`), read-only: it changes nothing. This is in [src/touch.cpp](src/touch.cpp).
Where it cannot be read, an effect sounds while you turn the knob and stops 0.4 s later. With two Jungle Machines in a
project, a touch triggers both.

## Build
With the [Open MPC](https://github.com/open-mpc/mpc-vst-plugins) tools (Docker and qemu). Use `tools/shadow_skin.py` from this repo in place of theirs:
```
<mpc-vst-plugins>/tools/build_port.sh vst/vst.json
```

## Licence and credits
GPL-3.0-only (see `LICENSE`). By 35tr4m0n10.
- `tools/shadow_skin.py` is a modified file of open-mpc/mpc-vst-plugins (MIT, `tools/shadow_skin-LICENSE.txt`), which also provides the VST2 wrapper.
- Lettering: Barlow Condensed (SIL Open Font License, `tools/BarlowCondensed-LICENSE.txt`).

Not an official product of Akai or inMusic.

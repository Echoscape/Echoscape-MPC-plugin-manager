# FM1 Remote for MPC (ECHOSCAPE)

An instrument plugin for Akai MPC standalones that runs FM-1 firmwares on the MPC itself. It loads the same `.rfm1`
files the RemoteFM1 apps and remotefm1.com play (a firmware's host build compiled to WebAssembly) and runs them with
the [wasm3](https://github.com/wasm3/wasm3) interpreter, at the FM-1's 44.1 kHz, resampled to the MPC's rate.

**Status:** used on an MPC Live III; other models have not been tried. CPU on the MPC is not measured yet. Get the
installable zip from the [ECHOSCAPE Plugin Store](https://echoscape.github.io/Echoscape-MPC-plugin-manager/).

## What it does

- **Firmwares**: every `.rfm1` file in the plugin's `Content/firmware/` folder, listed by file name. The
  build ships Felucca 1.8.4, ChoralRoot 0.46 and Chipbox 1.5.5; copy more `.rfm1` files from
  [RemoteFM1FW's releases](https://github.com/Quixotic7/RemoteFM1FW/releases/latest) into
  `Content/firmware/` on the MPC to add them.
- **Presets**: every firmware is also a preset, so it can be picked by name. Felucca comes first, then the files named
  in `Content/preset-order.txt` (they sounded from a played chord in a test on a computer), then the rest: sequencers,
  games and firmwares that need more CPU.
- **Playing**: the track's MIDI (the MPC's pads and keys, or an FM-1 / SMK-37 used as a USB or Bluetooth MIDI
  keyboard routed to this track) plays the FM-1's 27 keys, F3 to G5; notes outside fold in by octaves. **MIDI To**
  sends the MIDI to the keys, to the firmware's own MIDI input (for firmwares that read MIDI), or both.
- **Controls**: the FM-1's 7 encoders and MASTER on the PANEL page and the Q-Links, its 14 buttons on the BUTTONS page.
  An encoder shows the firmware's own name and value for that knob where the firmware publishes them. A button is
  pressed once each time its switch changes.
- **Projects**: the firmware and its flash (its saved patches and settings) are kept in the MPC project.
- **The firmware's screen (opt-in, off by default)**: on the SCREEN page, see below.

## The screen (opt-in)

The MPC Plugin SDK gives a plugin no way to draw: its pages are knobs and labels from a JSON skin. FM1 Remote can still
show the firmware's 240 x 240 screen on its SCREEN page, the way FM1EXXL does, **but only if you switch it on**, because
it goes outside what Akai supports:

- It looks inside MPC's own process for MPC's display, finds the SCREEN page on it by marker pixels in the page's
  picture, and paints the firmware's screen into the picture MPC is about to show (on newer MPC OS), or onto a spare
  display plane (older MPC OS). It reads MPC's display calls and passes every one on unchanged.
- Akai does not support this, an MPC OS update can break it, and if it goes wrong it can make the MPC's screen
  flicker or the MPC software crash. Your projects and the plugin's sound do not depend on it.
- **Experimental.** FM1EXXL's copy of this code was tested on a Gen2 MPC (FM1EXXL 0.1.13, 2026-12-07); this
  plugin's use of it has only been run on a computer, where it finds no display and stops.

To switch it on: put an empty file named `screen-on.txt` in the plugin's `Content` folder
(`VST2 Plugins/ECHOSCAPE - VST - FM1 Remote/Content/screen-on.txt`) and restart the MPC. To switch it off: delete the
file and restart. It writes what it does to `Content/screens.log`. The screen's place on the page is in
`Content/screens.txt` and must match the hole in the page picture (`make_screen_art.py`).

Don't switch it on in FM1 Remote while FM1EXXL also draws its screens in the same session: only one plugin should
paint into MPC's picture. With the screen off, nothing of this code runs, and the SCREEN page shows an empty frame.

## What it cannot do

These are limits of the MPC's plugin host (MPC Plugin SDK `docs/host-contract.md`, `docs/faq-and-legal.md`):

- **No FM-1 screen through the SDK.** Plugin screens are knobs, faders and labels from a JSON skin; code cannot draw
  on them. The opt-in screen above works around this outside the SDK.
- **It cannot control a real FM-1.** The MPC discards MIDI a plugin sends. To play the FM-1 hardware from the MPC,
  use an ordinary MIDI track whose output is the FM-1.
- No held buttons or two-button combinations yet (a button is one press), no live audio input, and no Fantasy CFW
  file access (`.rfm1` files that need `fs1` are refused).
- Firmwares that only exist as `.fwsc` flash images (stock M-VAVE, closed-source firmwares) cannot run: there is no
  `.rfm1` for them.

## Install

1. MPC OS 3.10.1 or later. On the MPC: **Preferences → Enhancements (Beta)** → turn on **Enable Enhancements** and
   **External Plugin Support**.
2. Copy the folder `ECHOSCAPE - VST - FM1 Remote` (from the zip, or `build/`) into a folder named `VST2 Plugins` on a
   USB drive or SD card, or the MPC's internal drive.
3. Restart the MPC. FM1 Remote is listed under External Plugins as an instrument.

It does not run on the MPC Sample, which loads effects only.

## Build

    python fetch_firmware.py                       # downloads the default firmwares into Content/firmware/
    python <mpc-plugin-builder-sdk>/tools/build.py fm1-remote
    <mpc-plugin-builder-sdk>/.sdk-tools/host_sim fm1-remote/build/native/fm1-remote.so test

Built with the MPC Plugin SDK 1.2 (inMusic, MIT). The SDK is not copied in: point at your checkout of it.

## Code

| File | What |
|---|---|
| `src/FM1Remote.cpp` | the plugin: parameters, MIDI to keys, the loader thread, resampling, state |
| `src/rfm1_engine.h` | one `.rfm1` firmware under wasm3: module checks, boot, the device clock, panel, labels, flash |
| `src/wasm3_unity.cpp` | compiles wasm3's C sources (the SDK builds `src/*.cpp` only) |
| `third_party/wasm3/` | wasm3 `source/` at `28ecb9af`, unchanged (MIT) |
| `src/screen/`, `src/screen_unity.cpp` | the opt-in screen: FM1EXXL's `screens_ovl.c`, `frame_hook.c` (GPL-3.0, with XYZ's and VADER's overlay code, MIT), with casts so they compile as C++ |
| `third_party/stb/stb_image.h` | stb_image 2.34 (public domain / MIT), which the screen code includes |
| `assets/screen_page.png`, `make_screen_art.py` | the SCREEN page's picture: its markers and the screen's hole |

Firmware loading never runs on the audio thread: the first firmware and a project's firmware load on the MPC's UI
thread as the plugin opens; a change of the Firmware parameter loads on the plugin's own loader thread, and the new
engine is handed to the audio thread through an atomic pointer.

## Licence

GPL-3.0-only (`src/rfm1_engine.h` is a port of RemoteFM1's GPL-3.0-only browser engine). wasm3 is MIT. Each firmware
is its authors' work under its own licence; every `.rfm1` file carries its licence texts and the source commit it
was built from. Every source and commit is listed in [SOURCES.txt](SOURCES.txt).

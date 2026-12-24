<p align="center"><img src="docs/img/module/canvas.png" alt="ilanaModule's canvas: a wavetable box into a split WEST block (folder, vactrol, low-pass gate), with a split LFO and a five-stage split envelope underneath" width="920"></p>

<h1 align="center">ilanaModule</h1>

<p align="center"><b>A lab for broken, beautiful sounds</b></p>

<p align="center">
  <img alt="Status: in development" src="https://img.shields.io/badge/status-in%20development-ff6a3d">
  <img alt="Formats: VST3, AU, standalone" src="https://img.shields.io/badge/VST3%20%C2%B7%20AU%20%C2%B7%20standalone-2b2f36">
  <img alt="Built with JUCE C++ and Faust" src="https://img.shields.io/badge/JUCE%20C%2B%2B20%20%C2%B7%20Faust-2b2f36">
  <a href="https://github.com/orth4x0r/ilanaSynth"><img alt="Sister plugin: ilanaSynth" src="https://img.shields.io/badge/sister-ilanaSynth-8a8f98"></a>
</p>

ilanaModule is a modular synth and effect in one plugin: every part of [**ilanaSynth**](https://github.com/orth4x0r/ilanaSynth) (its oscillators, physical and modal instruments, filters, envelopes, LFOs, sequencers and its whole effects rack) as boxes on a canvas you cable together, in the spirit of Bitwig's Grid. Audio, notes and modulation all travel on cables, every knob is a modulation target, and any box can run once or once per note. Blocks you want to take apart split open into smaller parts that compile into one native block while the plugin plays.

A patch opens pre-wired, like an ilanaSynth patch, so a normal sound takes no longer to make than in ilanaSynth. Going deeper is there when you want it: split a box, write a few lines of Faust in a CODE box, or ask Claude to build the patch for you.

ilanaModule is a personal project, built for one person's music. It is not packaged or licensed for redistribution (see [Licence and credits](#licence-and-credits)).

---

## Where it is (10 December 2026)

- **The roadmap is built:** the canvas, the box library, full ilanaSynth parity and preset import, the runtime compiler, the CODE box and MCP server, the split blocks, all eight identity features, and the Mac build.
- **Windows first.** Built and installed on Windows (VST3 + standalone) and checked in Ableton Live. The first build on an Apple Silicon Mac (VST3, AU, standalone) was done by Leo.
- **Since then:** three rounds of bug fixing, three rounds of UX review, DAW automation that Live can record, a preset system with all 779 ilanaSynth factory presets, and a CLAUDE side tab.
- **Shares its DSP with ilanaSynth.** This repository is a copy of ilanaSynth with its full history; shared code is fixed in ilanaSynth and pulled in here, so the two never drift apart.

<p align="center"><img src="docs/img/module/patch.png" alt="The factory preset Upright Balanced on the canvas: NOTES IN into a Physical oscillator box on Modal Upright, into FILTER 1, with the preset bar in the header" width="920"></p>

---

## What it is

- **More than 100 box kinds** in a right-click library with search: wavetable, FM / DX7, physical, modal, sample, granular and live-input oscillators; the 39 ilanaSynth filters; envelopes, LFOs, MSEG, the step and probability sequencers, arpeggiator, Euclid and note spray; all 42 effect types with their own live pictures; and a toolbox of small parts (VCA, mix, math, crossfade, slew, comparator, logic, delay line, sample and hold and more).
- **Boxes snap together.** Boxes that touch are connected: sound runs to the right and down, and an envelope or LFO under a box moves the knob named on it. Cables are only drawn for the rest.
- **Cables for everything.** Audio (stereo), notes and modulation each have their own colour. Drag from a port to cable, drop a box on a cable to insert it, right-click a knob to add modulation and drag it to a target or pick one from a menu. Signals move along the cables while you play.
- **Per note or once.** Right-click a box to choose PER NOTE or ONCE: run it once per voice, or once for the whole patch.
- **Split blocks.** The wavetable oscillator, FM / DX7, envelope, LFO, MSEG, sequencer, WEST (folder, vactrol, low-pass gate) and the Modal Engine (string, body, room) split open into their parts. Rewire them, chain three spectral warps, or put a filter between the string and its body. A split block sounds the same as the box it came from until you change it.
- **A compiler inside.** Split blocks and CODE boxes are Faust programs. They play at once through Faust's interpreter, and a native LLVM build replaces it in the background a moment later without stopping held notes. Native builds are cached on disk.
- **CODE box.** Write Faust in the box (`freq`, `gate`, `vel` and eight knobs are ready to use, and `stdfaust.lib` works). A mistake keeps the patch running and shows Faust's message on the card.
- **Notes and songs.** MIDI on cables, voice groups for each note source, MIDI out on channels 1-16 for driving other instruments, and scenes that chain sequencer patterns into a whole song inside one plugin.
- **Outputs.** A main out plus OUT 2-8 for multi-out in the DAW, and an Audio In box for using it as an effect.
- **16 macros** and 47 knob slots for DAW automation: touch a knob on the canvas and Live can record it. Velocity, key, mod wheel, pressure, expression and bend come out of NOTES IN as cables.
- **Groups** you can fold, name, save to the library and reuse, plus zoom that shows less detail as you pull back.

## The eight identity features

| | |
|---|---|
| ![PERFORM page](docs/img/module/perform.png) | ![Split Modal Engine](docs/img/module/split-modal.png) |
| **PERFORM:** a page built from the patch, with the macros, a button per scene and the Throw pads. Patches that use them open here. | **Bodies on anything:** the Modal Engine split into STRING, BODY and ROOM, and its 14 bodies also as a **Modal Body** box you can put on any sound. |
| ![Cable tools](docs/img/module/cables.png) | ![MUTATE](docs/img/module/mutate.png) |
| **Cable tools:** shape a cable on the wire, without a box: invert, unipolar or bipolar, curve, quantize to semitones or steps, slew and delay. | **MUTATE:** eight nearby versions of the patch to audition, BACK to undo, locks for knobs you like, and DRIFT to make knobs wander while you play. Cables never change. |

1. **Scenes.** Store knob and cable settings as scenes and morph between them from a macro, or play them along a timeline in bars, with glides.
2. **Capture.** Record any cable into one of eight slots, then play the take back in a sampler, granular or wavetable box (resampling inside the patch).
3. **Throw.** Six performance pads on any cable: stutter, stutter 2, reverse, dive (tape stop), freeze and crush, quantized to sixteenths.
4. **Tuned FX.** Comb, delays, ring mod, EQ and filter boxes can follow the notes you play.
5. **Bodies on anything,** as above.
6. **PERFORM,** as above.
7. **MUTATE,** as above.
8. **Cable tools,** as above.

---

## Presets and ilanaSynth parity

<p align="center"><img src="docs/img/module/browser.png" alt="The preset browser: ALL, MY PATCHES, ILANASYNTH PRESETS and FACTORY by category, search, SAVE, SAVE AS, DELETE and IMPORT FILE" width="920"></p>

- **Everything ilanaSynth does, ilanaModule does.** Every ilanaSynth factory preset imports as boxes and cables, including physical unison, the arpeggiator, vector pad, drift, note spray, routing and the FX patcher. Measured against ilanaSynth's own renders, a factory sample lands at a median of about 1.8 dB.
- **779 factory presets built in**, browsed by category with search over names, categories and tags.
- **MY PATCHES** saved to `Documents/ilanaModule Patches`, and your own ilanaSynth presets listed straight from `Documents/ilanaSynth Presets`. Drop an `.ilanapreset` on the window to import it.

## Claude in the plugin

- **MCP server.** Turn on **MCP** in the ••• menu at the top right and ilanaModule serves its patch to Claude Code on `127.0.0.1:7737` (local only). Fifteen tools let Claude list and describe box kinds, read and write the patch, add and cable boxes, set knobs, shape cables, write CODE boxes, make and save groups, and render a preview to check the level. Each edit is one undo step.
- **CLAUDE side tab.** A slim tab on the canvas's right edge (closed by default) opens a chat that edits the patch through Claude Code on your own computer and sign-in, with no API key. If Claude Code is not installed, the tab shows the one-line install.

---

## Building and installing

### Windows
```
powershell -ExecutionPolicy Bypass -File tools\build-module.ps1 -Install
```
Builds the VST3 and standalone in Release and, with `-Install` (from an administrator PowerShell), copies `ilanaModule.vst3` into `C:\Program Files\Common Files\VST3`. The first run fetches Faust 2.95.5 (about 140 MB) for the compiler.

### macOS
```
tools/build-module-mac.sh --install
```
Fetches Faust's macOS package, builds VST3, AU and standalone for the Mac's chip, runs the tests and installs into `~/Library/Audio/Plug-Ins`.

### Linux
Needs LLVM 18 development files and JUCE's usual X11 / ALSA packages; `tools/module-proof/build-libfaust.sh` builds libfaust. Then configure with `-DILANA_FAUST_DIR=<libfaust>` and build the `ilanaModule` target.

## Project docs

- [HANDOFF.md](HANDOFF.md): the current state, rules and how to run the tests
- [THIRD-PARTY.md](THIRD-PARTY.md): code from other projects and its licences
- [module/proof/README.md](module/proof/README.md): step 0, the Windows proof (runtime compiler, MIDI out, multi-out)
- The sister plugin and the source of the shared DSP: [ilanaSynth](https://github.com/orth4x0r/ilanaSynth)

## Licence and credits

ilanaModule is a personal project with **no licence file**: it is not offered for redistribution or reuse, and no open-source licence is granted.

Third-party parts keep their own licences:
- [Faust](https://faust.grame.fr) (libfaust, LGPL-2.1+, fetched at build time) with LLVM (Apache-2.0 with LLVM exception)
- Everything ilanaModule inherits from ilanaSynth, listed in [ilanaSynth's credits](https://github.com/orth4x0r/ilanaSynth#licence-and-credits): JUCE, Airwindows (MIT), MTS-ESP, zstd, pffft, AKWF and VCSL (CC0), the Surge XT third-party wavetable packs, the msfa DX7 engine and Manrope (OFL)

---

*ilanaModule, page updated 10 December 2026. Made with ilanaSynth's parts, for sounds that ilanaSynth can't make alone.*

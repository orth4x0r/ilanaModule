<p align="center"><img src="docs/img/social-preview.png" alt="ilanaSynth RC 1.0: El Sinte de Big Ilana Da GOAT" width="720"></p>

<h1 align="center">ilanaSynth</h1>

<p align="center"><b>El Sinte de Big Ilana Da GOAT</b></p>

<p align="center">
  <img alt="Version: 1.1" src="https://img.shields.io/badge/version-1.1-ff6a3d">
  <img alt="Next: 1.2" src="https://img.shields.io/badge/next-1.2-8a8f98">
  <img alt="Formats: VST3, CLAP, AU, standalone" src="https://img.shields.io/badge/VST3%20%C2%B7%20CLAP%20%C2%B7%20AU%20%C2%B7%20standalone-2b2f36">
  <img alt="Built with JUCE C++" src="https://img.shields.io/badge/JUCE-C%2B%2B20-2b2f36">
  <a href="https://github.com/orth4x0r/ilanaModule"><img alt="Sister plugin: ilanaModule" src="https://img.shields.io/badge/sister-ilanaModule-8a8f98"></a>
</p>

A physical-hybrid synthesizer: a grand and an upright piano, a nylon and a steel guitar, and a violin, viola, cello and double bass rebuilt mode by mode from real recordings, with bodies you can stretch from a toy to a cistern; a **Modal Engine** that builds new instruments from an exciter, a string, a body and a room; plus plucked, bowed and hammered strings, electric pianos and resonant bodies you can break, all wired into wavetable, FM / DX7, granular and sample engines, through two routable filters and a 42-type effects rack. VST3, CLAP, AU and standalone, built with [JUCE](https://juce.com).

**This is 1.1**, as of **10 December 2026**. Release candidate 1.0 was tagged on 4 December (`v1.0.0-rc1`, Windows and Linux). Since then the 1.1 roadmap has added the **Modal Engine**, Vital and Serum 2 preset import, a steel guitar, an upright piano and two more bowed strings, a fitted **Natural** reverb and 31 new presets. See [What's new in 1.1](#whats-new-in-11-4-to-10-december).

**Sister plugin: [ilanaModule](https://github.com/orth4x0r/ilanaModule).** Every part of ilanaSynth as a box on a modular canvas you cable together, with split blocks, a built-in compiler and all of ilanaSynth's presets. [More below](#ilanamodule).

<p align="center"><img src="docs/img/play.png" alt="The PLAY page in 1.0 RC: Cathedral Guitar, a Physical card on the Modal Guitar with the body at x4.0 (BIG GUITARRON), a wavetable card, the FILTER, STRINGS and BODY bands, and the dock" width="920"></p>

ilanaSynth is a personal project, built for one person's music. It is not packaged or licensed for redistribution (see [Licence and credits](#licence-and-credits)).

---

## What it is

A complete sound design machine on one page, and the same engine as an effect plugin.

- **Oscillators:** six full oscillators, each in wavetable, FM / DX7, physical-model, sample, granular or live-input mode, plus a dedicated sub and noise layer. New patches open with two; OSC 3–6 are one click away. Sample mode also plays SoundFont (SF2) and SFZ multisamples.
- **Wavetables:** 447 built in (120 factory tables and 327 hand-made tables from Surge XT's third-party packs), a built-in wavetable editor (draw, harmonics, formulas, morphs, Serum / Vital-compatible import and export), a LIBRARY menu for your own folders and 256 patch tables saved inside the patch. **FRAME BLEND** moves between frames by crossfade, by spectral glide or in steps. Eleven spectral warps, classic warp modes (Sync, Bend, PWM, Mirror, Asym, Quantize, FM, Ring, FM from Noise) and the Casio CZ's phase distortion.
- **Unison:** up to 16 voices per oscillator, detune up to 200 cents, with eleven stack modes (Classic, Hypersaw, Octaves, Fifths, Center Drop, 2x Octaves, Power Chord, Major, Minor, Harmonics, Odd Harmonics).
- **Modal instruments:** a grand piano (Spitfire), an upright piano (Ableton's Upright Piano, five characters), a nylon guitar, a steel guitar (Ample Guitar M) and a bowed violin, viola, cello and double bass (Spitfire's string quartet and Solo Strings, bowed and pizzicato), each played back as its measured partials and body modes, not as samples, and fitted in plain dB against the recordings. **SIZE** and **SCALE** reshape the body and neck physically, snapping to real instruments (ukulele to guitarrón, pochette to double bass, upright to concert grand) and going past them into giant ringing bodies. ADVANCED opens an editor that stretches, tilts and re-bodies the measured partials.
- **Modal Engine:** build an instrument from parts: an exciter (bow, pluck, hammer, mallet, breath, and the fitted grand hammer and nylon pluck), a string (gut, steel, piano wire, bar, plate, bell and the fitted ones), one of 14 bodies (violin to glass, the fitted grand board and guitar box) and a room. MORPH glides between two bodies and EXC MORPH between two exciters, HOWL feeds the body back into the string, and ADVANCED edits every mode. Drop any sound file on it and it becomes a body made from that sound's modes.
- **Physical models:** plucked, bowed and hammered strings, a nylon string fitted to real guitar recordings (with a second string direction for its beating and a CLICK knob for a clean or slappy pluck), a felt-hammer piano exciter on a dense soundboard, Rhodes- and Wurlitzer-style electric pianos (Tine, Reed), a feedback-guitar exciter, material and guitar bodies tuned to semitones, sympathetic strings, a west-coast wavefolder with a vactrol low-pass gate, and a live picture of the string, hammer or bow. Seven exciter types (PIANO, GUITAR, BOWED, E-PIANO, DRIVEN, FEEDBACK and the Modal Engine) on an icon picker, each with a MODAL or classic engine switch.
- **FM and DX7:** a 6×6 operator matrix with 16 one-click algorithms and all 32 DX7 algorithms, three FM styles, the DX7's own Operator Envelope, key scaling, a pitch EG and LFO, a noise operator, 288 DX7 ROM and Dexed voices built in and `.syx` import for the rest.
- **Filters:** two routable filters (serial or parallel) with 39 models: zero-delay ladders, diode, OTA, SEM, MS-20, Steiner-Parker, 303 Acid, combs, vowel filters, Airwindows' Y filters and nine Airwindows character filters, and a tuneable Disperser.
- **Modulation:** 16 LFOs (including chaos and physics shapes), 16 tension envelopes, a step sequencer, an MSEG, 8 macros and a 64-slot matrix with per-route response curves. Drag any source onto any knob; at 100 % a route sweeps that knob's whole range. Per-note sources (velocity, key, RANDOM, envelopes) drive each voice's own engine knobs, so every note of a chord can have its own body size or bow.
- **Effects:** a 10-slot rack with 42 module types in series or parallel, including a trance gate with classic chop patterns, a filter with all 39 models, a channel vocoder, a **Natural** reverb fitted to a real room, and 54 Airwindows algorithms (their delays tempo-synced). Any slot can work on one band (low, mid, high, mid or side). The PATCH page cables oscillators, filters, BODY, WEST and effects in any order.
- **Generative tools:** an arpeggiator, a Euclidean sequencer, a probability sequencer, a clip sequencer with a piano roll and MIDI import / export, note spray, strum and scale snapping.
- **Presets:** 779 factory presets (491 sound-design presets and 288 DX7 voices), near-duplicates left out, plus ilana's own, in a tagged and searchable browser with favourites and a dockable side panel. **Vital** (`.vital`) and **Serum 2** (`.SerumPreset`) presets import or drop straight in, converted to ilanaSynth patches.
- **ilanaSynth FX:** a second plugin built from the same sources. Audio coming in rings the bodies and strings, is granulated live, or plays as an oscillator through the filters and effects.
- **Efficient:** SIMD in the hot paths, control-rate modulation and real-time multi-core voice rendering; the heaviest presets run in roughly half the CPU they once did, and a modal note costs about 1 % of a core.
- **Drawn with Vulkan** on Windows and Linux (Direct2D or OpenGL as fallback), with scopes and live displays at the screen's refresh rate.

---

## A look around

| | |
|---|---|
| ![PLAY, other views](docs/img/play-views.png) | ![The compact EDIT pop-up](docs/img/popup.png) |
| **PLAY, other views**: the band's view pills swap FILTER 1 / 2 (here two in parallel on Vowel Morph, BALANCE under the graph) and STRINGS / KEYS / BODY / BOARD in place; a dot marks a view that is switched on. | **EDIT pop-ups**: any LFO or envelope opens as a compact floating editor holding every setting, here a simulated Pendulum LFO. |
| ![PLAY engines](docs/img/engines.png) | ![FM](docs/img/fm.png) |
| **One card per oscillator**: a Physical card with the six-type exciter picker and its engine switch, and a Sample card, the same cards at any oscillator count. | **FM**: the operator matrix with thin, sagging cables, DX7 algorithms and the Operator Envelope. |
| ![MATRIX](docs/img/matrix.png) | ![FX](docs/img/fx.png) |
| **MATRIX**: 64 numbered, sortable slots with curves, Via sources and stereo amounts. | **FX**: a vertical signal rail with a live row and display per effect. |
| ![PATCH](docs/img/patch.png) | ![SEQ](docs/img/seq.png) |
| **PATCH**: cable the signal path by hand, BODY included, and drop effects in from the carousel underneath. | **SEQ**: arpeggiator, clips with a piano roll, Euclid and the probability sequencer. |

---

## ilanaModule

<p align="center"><a href="https://github.com/orth4x0r/ilanaModule"><img src="docs/img/ilanamodule.png" alt="ilanaModule's canvas: a wavetable box into a split WEST block, with a split LFO and a five-stage split envelope" width="920"></a></p>

[**ilanaModule**](https://github.com/orth4x0r/ilanaModule) is ilanaSynth taken apart: its oscillators, modal instruments, filters, modulators, sequencers and all 42 effects as boxes on a canvas, cabled together with audio, notes and modulation, in the spirit of Bitwig's Grid. Blocks split open into parts that compile into native code while it plays, a CODE box takes Faust, and Claude can build patches through its MCP server or a side-tab chat. It imports every ilanaSynth preset, and the two plugins share one DSP codebase: fixes land here first and are pulled into ilanaModule.

---

## What's new in 1.1 (4 to 10 December)

The 1.1 roadmap, built after RC 1.0 (#312 to #337). Old patches and presets load and sound as before, apart from bug fixes that were allowed to change the sound.

### Highlights
- **Modal Engine.** A seventh exciter type that builds an instrument from parts: EXCITER, STRING, BODY and ROOM, each from a menu, on its own Physical card. MORPH TO glides between two bodies mode by mode, EXC MORPH crossfades two exciters, and HOWL feeds the body back into the string until it sings (it now settles at a ceiling instead of clipping into a drone). The fitted kit parts (grand hammer, nylon pluck, grand string, nylon string, grand board, guitar box) were fitted to the Modal Piano and Modal Guitar, and the kit guitar was refitted with a pluck burst and body knock.

<p align="center"><img src="docs/img/modal-engine.png" alt="The Modal Piano with ADVANCED on: the EDIT row with the recorded grand's partials, the BODY Cello morph drawn dashed, and STRETCH, RING, TILT, ODD/EVEN, HARDNESS, ATTACK, MORPH and SIZE" width="920"></p>

- **ADVANCED editor.** The Modal Engine, Modal Piano and Modal Guitar cards gain an ADVANCED switch: an EDIT row that draws every partial and mode, with STRETCH, RING, TILT, ODD/EVEN, HARDNESS and ATTACK, a BODY swap with MORPH, and SAVE BODY to keep your own parts.
- **A body from any sound.** Drop a WAV, AIFF, FLAC, OGG or MP3 on the Modal Engine and it finds the modes ringing in it and opens them as a new body. Only the numbers are kept, never the audio.
- **New modal instruments.** **Modal Steel** (fitted to Ample Guitar M), **Modal Upright** (Ableton's Upright Piano, with the key-off thump and five character presets), and the bowed strings refitted to Spitfire Solo Strings over four rounds: measured **viola** and **double bass** tables beside the violin and cello, pizzicato tables, the pluck's own hall and per-note layers.
- **Fits measured in plain dB.** Every modal fit is now scored as the dB error at each instant against the recording (the upright went from 3.9 to 3.4 dB, the steel from 5.0 to 4.0).
- **Vital and Serum 2 import.** Load, import or drop `.vital` and `.SerumPreset` files; each lands in its own folder with a note on what could not be carried over. Serum 2's wavetables are read from your own Serum install.
- **Natural reverb.** A new reverb type modelled on a room fitted to the upright piano's recordings, with its own BASS and PRE-DELAY.
- **31 new presets:** a 24-preset 1.1 pack in ilana's taste (Arca, Crystal Castles, jane remover / underscores, trance, dnb, Modal Engine showcases), Modal Steel, Modal Upright and the five Upright characters.
- **Clean SIZE sweeps** on every modal engine while a note rings, and browser picks and SoundFonts load in the background.

<details>
<summary><b>RC 1.0 and beta 1.4</b> (to 4 December)</summary>

### RC 1.0 (18 November to 4 December)
- **Release candidate 1.0**, tagged `v1.0.0-rc1` on 4 December after the unit tests passed on Windows and Linux.
- **Modal pack:** 18 presets for the Modal Guitar, Bowed and Piano; 23 factory preset levels trimmed.
- **Bug round 3** (MPE master channel, All Sound Off, One Shot, delay taps, Freeze hold and more), a broad sweep in two rounds, and every finding from two outside code and UI reviews.
- **Interface:** in-window dropdowns and submenus, every on/off switch lit in the accent colour, knobs and pictures no longer stepping back from Live's echo, the host told when a preset load changes the patch, and a code-health pass.

### Beta 1.4: late October to 17 November


Everything merged since this page was last updated (#170 to #284). Old patches and presets load and sound as before: parameter IDs and choice indices are only ever appended, and each sound change is checked against the fingerprints of all 769 presets the tests render.

### Highlights
- **Modal Piano.** A Physical exciter that plays a grand piano as its measured partials: every key from A0 to C8 at three dynamics, each partial's pitch and level over time, the board's resonances, the noise between them and the hammer's first moments. Rebuilt from a Spitfire grand render, in stereo as its microphones heard it, and it stacks in UNISON into detuned, spread pianos.
- **Modal Guitar.** The same engine on a nylon guitar: a modelled pluck, steady transients, clean tails, and a guitar body you hear on every note.
- **Modal Bowed: violin, viola, cello.** Up to 64 string modes, a friction bow and a 36-resonator body per instrument, refitted over fifteen rounds against Spitfire's string quartet: vibrato across the body's fine ripple, slow wander, bow lift on release, chords that share their bow noise, WOLF and PIZZ. Three new presets: **Modal Violin**, **Modal Viola** and **Modal Cello**.
- **SIZE and SCALE, physically.** Every modal engine has a body SIZE and a neck SCALE that move the body's modes the way a real bigger or smaller instrument would. The knobs snap to real instruments (soprano ukulele to guitarrón, pochette to double bass, upright to concert grand; hold Alt to move freely), the string picture names the one you are on, and past x2 the body leaves physics for a dense, reverb-like giant (up to x4, the "cistern").
- **Six exciter types.** The Physical card's icon picker shows PIANO, GUITAR, BOWED, E-PIANO, DRIVEN and FEEDBACK, with a minilogue-style switch for each type's engine (MODAL or the classic hammer, pluck, bow, tine, reed or saw).
- **Per-voice knobs everywhere.** A route from velocity, key, RANDOM, an envelope or a retriggered LFO into any of about 220 engine knobs (string, bow, hammer, pickup, SIZE, SCALE, WOLF, grain, sample fades, WARP 2, BODY, WEST and more) is worked out by each voice at note-on, so every note of a chord gets its own value and a held note keeps its RANDOM.
- **Trance gate that chops.** A **LENGTH** knob opens only the first part of each step, so steps next to each other retrigger, and seven classic patterns: 16ths, 8ths, Offbeat 8ths, Classic 1101, Trance x.xx, 3-3-2 and Stutter. The gate grid draws LENGTH as bar width.
- **Vulkan interface** on Windows and Linux, checked page by page against the software renderer, with Direct2D or OpenGL as the fallback (Settings > Vulkan rendering). Game overlays (Steam, OBS, Fossilize) are kept out of its device so menus stay open.

<p align="center"><img src="docs/img/modal.png" alt="Modal Cello on PLAY: the Physical card with the BOWED exciter on MODAL, SIZE x2.1, and the string picture naming CELLO, body x2.1, neck x1.0" width="920"></p>

### Interface
- **FX cards are one size,** whatever the rack holds: the size they have at four or five effects. Long racks scroll instead of squeezing.
- **UI review 30 and 31 (50 items):** FX cards with Duplicate / Copy / Paste / Reset, OUTPUT in the FX top bar; a MATRIX laid out around the dock with click-to-assign and Alt-drag to create routes; bend and mod wheels on the keyboard strip; menus in the STRINGS, BODY and BOARD headers; draggable SUB, NOISE, STRINGS, KEYS, BODY and BOARD pictures; FX chain chips in the tab row; a CPU bar; keyboard shortcuts Ctrl+F / B / N / L / R; a fifth skin, **Neon to Ice**; the body and neck of the string picture drawn from SIZE and SCALE.
- **Usability flair:** tab badges show where a hovered source routes; undo names what it changed ("Undid RESO 60 % -> 65 %", with SHOW for a closed tab); a notch marks each knob's default; FINE lights during a fine drag; a mod ring shows its depth and source while hovered; tabs get a dot when their knobs moved; A|B marks every knob that differs; the arc flashes at a knob's end; typed values read in the knob's own unit (99000 on CUTOFF sets 20 kHz).
- **Polarity from the knob:** a knob's right-click menu lists each route into it, with Unipolar / Negative / Bipolar, Stereo, a typed amount, Bypass and Remove, so the matrix is not needed for that.
- **MATRIX:** a click anywhere on a row shows its curve.
- **Workflow:** A|B slots survive closing the editor; in the preset browser Space plays and Ctrl+L marks a favourite straight from the search box, and its details list the macros and route count; **PRINT TO CLIP** renders the arp / generator chain for the held chord into a clip; the FX chain menu copies, pastes and saves whole chains, and **KEEP FX** keeps the rack while you browse presets.
- **WARP on the wave display:** every warp of both stages is drawn on the wave, frame trace, waterfall and spectrum; WARP 2 gained FM, Ring and FM Noise.
- **VECTOR** follows the oscillator count (slider, triangle, square, pentagon, hexagon), with PATH shapes and tempo sync.
- **Smoother:** animations and folds slide on the frame clock instead of stepping at 20 fps; scopes, FX meters and live pictures redraw every frame; knobs no longer jump back a frame in Live, and the filter graph follows the knob you hold instead of stuttering.
- **Polish passes:** a UI / UX audit (26 of 29 items) and three visual passes from 175 % pictures of every page: even gaps, labels off the curves, nothing clipped, natural widths.

### Sound
- **Modal engines** as above, plus a faster first load (the bowed tables build on several cores, the noise filters once per sample rate) at bit-identical output.
- **GLIDE** takes the knob's time (it was 16 times longer; old patches keep theirs), drift, strings and the resonator stay the same at every sample rate, Diode and 303 Acid open to the top.
- **Dense soundboard MIX** reaches as far as Classic's, and MIX at 0 % leaves the sound untouched on both boards.
- **Bodies:** the Guitar body is heard on every note, COUPLE 0 no longer mutes a string's body, and plucks keep their level at high DECAY.
- **Stereo physical strings** (a twin string per side, computed together so they cost little more than one) and **stereo modulation amounts** everywhere.
- **Spectral warp sweeps glide** instead of stepping.
- **Presets:** Deep Grit 808 (ilana's own), seven from ilana's recipe pack, fourteen showcase presets, Solo Cello and the three modal strings.

### Fixes and hardening
- Bug-hunt rounds: held notes that went silent, a spectral fade crash, a preset voicing use-after-free, Filter 2 clicks, presets that droned after release, a mono Operator EG that did not restart, the Granular / Sample SOURCE box that stopped opening, and more.
- Hostile files are refused safely (oversized or deeply nested XML, runaway wavetable formulas, huge `.kbm`, SFZ, SF2 and `.syx` files); host quirks are handled (over-long blocks, bypass releasing notes, MIDI dropped under a busy lock replayed, a per-voice LFO rate that could hang the audio thread).
- Real-time priority for the multi-core voice workers, an oversampling lock and a bounce renderer race fixed, saved sets kept safe when they cannot be read.

<details>
<summary><b>Beta 1.4, first half: the one-tab PLAY</b> (to 26 October)</summary>

### What's new in beta 1.4

Everything since the v1.3.0 release. Old patches and presets load and sound as before: every change is appended, parameter IDs and choice indices are never renumbered, and each sound change was checked against the fingerprints of all 703 factory presets.

### Highlights
- **One-tab PLAY.** OSC, FILTER and MOD are no longer separate pages: PLAY holds the oscillators, a FILTER / STRINGS / WEST COAST band and an ENVELOPE / LFO / BODY band, and the tab row is just PLAY, MATRIX, FM, SEQ, FX and PATCH.
- **Compact EDIT pop-ups.** EDIT on an envelope or LFO (or a click on its dock chip) opens a small floating editor with every setting of that source, on any page.
- **FRAME BLEND** per wavetable oscillator: Crossfade (as before), Spectral (the harmonics glide from frame to frame) or Stepped (no in-betweens).
- **100 % means 100 %.** A modulation route at full depth now spans the knob's whole range (a filter envelope at +100 % sweeps all ten octaves of cutoff). Old routes were rescaled, so they sound the same.
- **A string fitted to a real guitar.** Nylon String is fitted to recordings, with a guitar body, a second string direction (SPLIT) for the beating, a **CLICK** knob (0 = a clean pluck, 1 = the old slap) and **LOOSE** tuning: a random per-note detune of up to 40 cents, sharp and flat or flat only.
- **447 wavetables** and **a library of presets picked by ear**: 327 Surge XT pack tables join the factory set, near-duplicates are gone, and 28 search-pack presets were chosen in blind listening votes.

### Interface
- **One-tab PLAY** (built from ilana's own layout designer and mockup v3, then PLAY v4's review fixes):
  - **Oscillator cards:** PLAY and the old OSC page draw one and the same card, in every mode. Wavetable cards have a big wave picture you can drop a mod source on to route FRAME; routes show as bands with a handle to drag the depth. Physical, Sample and Granular cards follow ilana's v2 designs; the exciter is an icon picker. Cards keep one size whatever the oscillator count and scroll smoothly (with a little bounce) past three; **+ ADD OSC** waits under the last card.
  - **FILTER band:** F1 / F2 pills, one display drawing both filters, SERIAL / PARALLEL with a BALANCE slider, MORPH and SLOPE where the model has them. Beside it **STRINGS / KEYS** (sympathetic strings with AUTO or MANUAL tuning and their six notes; or stretch, pedal RING, key, damper and pedal noises) and **WEST COAST** (fold, symmetry, stages, the low-pass gate and what strikes it), which dims when off.
  - **ENVELOPE / LFO / BODY band:** big graphs with their DRIVES list, and BODY / BOARD with a response picture of the soundboard's modes.
  - **The dock:** VOICE (mode, voices, bend, glide, legato) lives in the dock, the macros come as two pages of four with a sliding switch, and STEREO opens a pop-up with SPREAD, PHASE, DRIFT and LOOSE.
- **Compact EDIT pop-ups:** an envelope's card (attack, decay, sustain, release over delay, hold, velocity, key rate) and an LFO's (shape, switches, a simulated shape's TRIGGER, AXIS and FIRE, knobs four to a row). FM's OP PITCH and OP LFO open their own DX7 editors the same way.
- **PATCH editing:** pick several boxes at once (drag a box over empty space, Shift-click, Ctrl+A), then move them together, or copy (Ctrl+C) and duplicate (Ctrl+D) them.
- **PLAY folds:** the lower bands (FILTER and ENVELOPE / LFO / BODY) fold away to give the oscillator cards the room; the fold state is remembered between sessions (`playBandsFolded` in the settings file).
- **PATCH:** a carousel of every effect under the canvas, with a category picker: click to add, or drag one into a cable. **BODY** is a cable stage too, so a string's body can sit before, between or after the filters and WEST. Effect windows dim with their rack card.
- **Text stays readable when zoomed:** small text keeps its 100 % size at every zoom above it, as in the approved pictures.
- **Reviews 21 to 25:** off oscillators dim instead of folding, a new patch opens with two oscillators, the WARP 2 row is always there, slice and sample-display fixes, preset details, FX suggestions and many layout fixes.
- **Fewer, clearer knobs:** filter ENV AMOUNT, AUDIO FM, OSC FRAME, WARP ENV and envelope TENSION left the interface. Their saved values become ordinary matrix routes (or segment curves) when a patch loads, so nothing changes in the sound. The filter envelope's VELOCITY knob is back.

### Sound
- **FRAME BLEND** (Crossfade, Spectral, Stepped) in every wavetable card's header. Spectral builds about 128 in-between frames whose harmonics glide; Stepped also steps the unison FRAME spread.
- **Full-range modulation:** every destination's 100 % is its knob's whole range (cutoff, LFO rates, envelope times, pan, detune and the rest). Presets and saved patches are migrated, so old routes show a smaller percentage for the same sweep.
- **Physical overhaul:** every physical knob retuned so a sweep is easy to hear; Nylon String fitted to the University of Iowa guitar recordings; a sixth body type, **Guitar**; body **SIZE** snaps to semitones, so a shell rings in tune; a second string direction (**SPLIT**) for the slow beating of a real string, at almost no CPU cost (both directions share SIMD lanes).
- **CLICK** on plucked exciters (after PICKUP): from a clean pluck to the old slap. **LOOSE** (0–40 cents) in the STEREO pop-up gives every note its own random tuning, like a real instrument.
- **FM from Noise:** a warp mode that frequency-modulates any oscillator with the NOISE card's generator (its type and colour), even with the noise layer off.
- **Unison DETUNE** now reaches 200 cents (was 50), with fine travel kept at the bottom.
- **Lorenz LFO** goes round once per cycle of RATE, so it no longer runs about four times too fast.
- **Granular:** POSITION, SCAN (the cloud travels through the sample, forwards or backwards) and FREEZE; notes now release when the key is let go.
- **Sampler:** independent loop points with crossfade and zero-crossing snap, ROOT note with pitch DETECT, Gate / One Shot / Sustain Loop playback, ping-pong, random start (on onsets), Linear / Cubic / Sinc interpolation, a ZONES editor, EXPORT, zoom and audition, and clear messages when a file only partly loads. Drop audio on a wavetable oscillator to load it as a wavetable.
- **Effects:** the Airwindows delays sync to tempo; the FX LFO has SMOOTH, RETRIG and drawn shapes; swapping an effect while playing crossfades instead of clicking.

### Wavetables and presets
- **327 Surge XT pack tables** (A.Liv, Art of Sound, Damon Armani, Emu, Emu VSCO, Layzer, Ocean Swift Synthesis, Philippe Favre, Qonundrai, TNMG and Venus Theory) are built-in factory tables, cut from 568 by a sound-based duplicate check.
- **256 patch table slots** (was 16) and a **LIBRARY** menu in the table browser for `Documents/ilanaSynth Wavetables`.
- **Quality over quantity:** 40 near-duplicate factory presets left the browser (compared by how they sound, CLAP embeddings).
- **Search pack:** 28 new presets found by a quality-diversity search over ilana's own presets and kept by her blind votes.
- **ilana's presets** ship in `content/user-presets` (23 now), and the preset generator learned eight recipes and a few tricks from them.

### Fixes
- Adding a second Delay in the patch bay no longer crashes.
- Granular notes stop ringing after the key is released.
- OSC 2 starts at 0 cents fine tuning (was −7).

<details>
<summary><b>Also in beta 1.4: the work from early October</b> (PLAY redesign, MODULATION card, Airwindows, Vital parity, CPU)</summary>

Earlier beta 1.4 work, from before the one-tab PLAY. Some of it has since been reworked again (noted where it matters).

**Interface**
- **PLAY redesign:** a 52 px header, a tab bar carrying the BPM, voice and CPU readouts, and a dock of pill chips with a six-octave keyboard. PLAY is one 10 px grid of full-size oscillator strips (a big wave, menus and six knobs each, FM / DX7 operators with their own knobs and an envelope menu) that scroll past three.
- **MODULATION card:** one card with a tab per source (LFOs, envelopes, macros, performance sources), the selected source's graph and controls, and a DRIVES list of every route with a depth bar you can drag. **Dock chips** show their route count and a live trace, and a click opens that source's editor as a floating pop-out on any page.
- **Design pass on every page:** OSC, FILTER, ENV / LFO, FM and FX follow one set of mockups; text is about 10% larger; no page leaves empty space (benchmarked against Vital and Serum 2).
- **Fifteen UI reviews** against Vital and Serum 2: undo for every gesture, MIDI learn on every control, a confirm before replacing an edited patch, draggable depth rings on every knob, a one-name-per-source colour scheme, a numbered and sortable matrix, SAVE in place and a themed SAVE AS, a dockable preset browser, wavetable browser with audition, clip editor selection and velocity lane.
- **Named macros:** every factory preset's macros are named for what they audibly do.

**Sound**
- **DX7 folded into FM:** there is no separate DX7 mode. **Operator EG** is an ENVELOPE choice any oscillator can use; **FM / DX7** is an oscillator type. The 8 ROM banks and Dexed voices are factory presets, and the preset menu imports any `.syx` file.
- **Airwindows:** the Low / Band / High Pass and Notch models are Airwindows' Y filters; nine character filters and a tuneable Disperser join them. In the rack, ten category modules (Tape, Saturation, Reverb, Delay, Modulation, Dynamics, EQ, Console, Lo-Fi, Stereo) pick from 54 ported algorithms.
- **Spectral warps, unison and drive (Vital parity):** Low Pass, High Pass, Phase Disperse, Random Amps and Skew spectral warps; Formant and Squeeze warp modes; seven new unison stack modes; **FRM SPR** and **WRP SPR** spread each unison voice's wavetable frame and warp amount; **Hard Clip** (and Soft Clip) drive modes and a **Sine Fold**; and a per-oscillator **scale quantize** (scale and root, semitone tuning).
- **Vocoder, splitters and more:** a channel vocoder (audio input or a built-in Talk modulator), FX band splitters (low / mid / high, mid / side), parallel FX routing, SF2 / SFZ multisamples, Scala microtuning and MTS-ESP.
- **Modulation curves:** any matrix route can carry a drawn response curve; LFO shapes are drawable; MIDI CCs drive all 8 macros.
- **Spectral morph, per voice:** a route from a per-note source (an envelope, velocity, key track, random, or a retriggered LFO) into SPEC AMT now gives every voice its own morph position, so held chords can sweep through the table voice by voice. Spectral warps also work on your own patch tables.
- **Stereo modulation amounts:** each matrix row has an **ST** toggle; on a filter cutoff it opens one filter side and closes the other, for wide, moving filters.
- **Audio import:** two more ways to turn a recording into a wavetable, **Vocode** (harmonic levels from the audio's spectrum) and **Time Slice** (the audio cut into cycles), in the wavetable editor's IMPORT menu.
- **Physical oscillator card:** the PHYSICAL tab is gone. Its string and exciter controls moved into the oscillator's own card; **BODY** opens the body (today on PLAY's BODY view).
- **Smoother and steadier:** master gain, effect mixes and amounts are smoothed (no zipper noise), effect state clears on patch change, A/B switching eases, and a stolen voice fades out instead of cutting.
- **Presets:** a diversity pass using the new filters and effects, more distinct archetypes per category, and ilana's own presets in `content/user-presets`.

**Performance and platforms**
- **CPU:** SSE2 / AVX paths for the wavefolder, Y filters, unison strings, soundboard and reverb; Vital-style control-rate modulation; release-silence freeing; block-wise FM operators; and optional **multi-core voice rendering** (`multi_core`, on by default). Output is byte-identical to single-threaded rendering.
- **GPU UI** (OpenGL) on macOS and Linux; Windows keeps Direct2D.
- **Self-hosted CI runner** for the Windows PC (`docs/SELF-HOSTED-RUNNER.md`); `tools/verify.sh` and `tools/verify.ps1` run the whole gate locally.

</details>

</details>

</details>

---

## Earlier versions

<details>
<summary><b>Release notes for v1.3, v1.2 and v1.1</b></summary>

### What's new in 1.3

- **Generative card**: Euclidean rhythms, a probability sequencer and strum (M7.1).
- **BODY section**: bar, plate, bell and shell bodies with a MATERIAL knob, and string/body coupling (M7.2).
- **Electric pianos**: two new Physical exciters, **Tine** (Rhodes-style: a struck tine and tone bar read by a magnetic pickup) and **Reed** (Wurlitzer-style: a struck reed read by an electrostatic pickup, through its preamp). Pickup **DISTANCE** and **OFFSET** set how hard hard notes bark or growl; the display draws the pickup curve and the swing. The models are fitted to the default sounds of Arturia's Stage-73 V2 and Wurli V2. Presets: Tine Keys and Reed Keys.
- **Wavetable editor**: **EDIT** on any wavetable oscillator opens it. A frame list (add, duplicate, delete, reorder, up to 256 frames), **DRAW** with snap and smoothing, **SPECTRUM** bars for each harmonic's level and phase, **FORMULA** (for example `sin(2*pi*x) * (1 - f)`), basic **SHAPES**, **MORPH** between frames (crossfade or spectral), **IMPORT** (Serum, Vital and other tables, or any recording by resynthesis), **EXPORT** as a `.wav` Serum and Vital read, and a **LIBRARY** in `Documents/ilanaSynth Wavetables`.
  - Patches now keep **16 patch tables** (was 4 user slots), and store every edited or loaded table inside the patch, so a patch keeps its tables when the `.wav` moves or on another computer. Old patches load as before and embed their tables the next time they are saved.
- **ilanaSynth FX**, a second plugin (VST3 effect) with the same engine and presets, and an **INPUT** page:
  - an oscillator in **Live** mode plays the input through the filters, FM and effects
  - **LIVE** grains granulate the last three seconds of the input
  - **TO BODY** rings the BODY section; **TO STRINGS** drives Physical strings, tines and reeds
  - **TRIGGER**: Gate plays a note while the input is loud, Drone holds one down (no MIDI needed); MIDI notes work too
  - **Input Env**, the input's envelope, is a new modulation source (the INPUT chip)
  - input **GAIN** and **DRY**
  - quick starts: Live Body, Live Wah, Live Grains and Live Strings. The effect opens on Live Body.
- **Simulated LFO shapes** (M8.1): random family (Random Hold, Sine Random, Perlin, Drunk Walk), chaotic attractors and maps (Lorenz, Rössler, Duffing, Logistic, Hénon, Double Pendulum) and physics (Bounce, Pendulum, Spring, Friction), each with its own named knobs, SMOOTH, a second output (**LFO n B**, a new mod source) and FIRE to kick it.
- **Felt Hammer Board** (M8.2, formerly Grand Piano: it is a hammered string on a soundboard, not a piano): a new **Piano** exciter (a nonlinear felt hammer on a stiff, two-polarisation string with tension modulation) and a **Dense** soundboard, fitted note by note to the Salamander Grand (a Yamaha C5) across the keyboard at three dynamics. Preset: Grand Piano.
- **WEST** (M8.3): a west-coast card on the FILTER page, after the filters or in place of Filter 2: a wavefolder (FOLD, SYMMETRY, 1–4 stages) into a vactrol **low-pass gate** struck by each note or by any mod source (try LFO B with the Bounce shape).
- **13 more filter models** (M8.4), on a second page of the type grid: Ladder BP and Drive, SEM, OTA LP and BP, MS-20 HP, Steiner-Parker, Phaser Notch, damped and morphing combs, Vowel, Talking and Twin Peak.
- **Filter overhaul**: the analog models are rebuilt as zero-delay circuits solved every sample (the ladders, the MS-20 pair and Steiner-Parker at twice the sample rate), so full resonance self-oscillates exactly at the cutoff and plays in tune with key tracking; the Diode LP is a real diode ladder, the combs ring at their pitch. Old presets keep their level. Four new models: **303 Acid** (the TB-303's diode ladder with its feedback high-pass: resonance keeps the bass), **Moog Drive** (the ladder driven from inside), **Vowel Morph** (a five-formant vocal tract, A-E-I-O-U on MORPH, male to female voice with the cutoff) and **Comb Body** (a comb ringing a chime's modes). DRIVE goes inside the loop on 303 Acid and Moog Drive.
- **Feedback** exciter (M8.5): an amp and speaker in the string's loop, so a held note blooms into a harmonic; AMP GAIN and DISTANCE pick how and which.
- **VECTOR** page (M8.5): an XY pad mixing up to six oscillators (shapes: slider, triangle, square, pentagon, hexagon; switching VECTOR on fits the shape to the oscillators in use), moved by hand, by a drawn path, by drift or by modulation (Vector X / Y are mod sources), and **EVOLVE**: each macro drifts within a range, with FREEZE.
- **BOUNCE** (M8.6) on every oscillator card: renders the patch (one note, with or without its effects) in the background and puts it on that oscillator as a tuned sample or cut into a wavetable. The bounce is saved inside the patch; from there granulate it, warp it, or drive a string with it (Osc In).
- **PHYSICAL** page (M8.7; since folded into the oscillator card): an animated view of a Physical oscillator's string, its hammer, pick, bow or amp, and the body, with that string's controls and the body and soundboard switches.
- **Preset pack** (M10): 114 new presets across all of the above (strings, six-oscillator layers, chaos and physics modulation, acoustic and electric keys, deep FM, phase distortion, generative, bodies, west coast and the new filters, feedback guitar, vector and Evolve, resampled sources, and ten for ilanaSynth FX), and **80 new wavetables** (120 in all, with new Keys and Bass categories).
- **Formats and platforms** (M9): **CLAP** versions of both plugins, **AU** on macOS, Linux VST3/CLAP/standalone builds, and CI that builds and tests every change on Windows, macOS and Linux (including the pluginval and CLAP validators).
- Old patches and sessions load and sound as before.


### What's new in 1.2

- **Six full oscillators**: OSC 4–6 join the first three, each with every mode. They're added with **+ ADD OSCILLATOR** and cost nothing while off. Each picks its filter route and its own amp envelope.
- **PHYSICAL mode** replaces String mode (old patches convert and sound the same):
  - a stiff string with damping, pickup and excitation positions
  - pluck, **bow** (a stick-slip friction model; MPE pressure and aftertouch press harder) and **hammer** exciters, or any oscillator driving the string
  - sitar **bridge buzz** and velocity-driven **fret rattle**
  - **sympathetic strings**: up to six shared drone strings that follow the scale
- **Acoustic keys**: 1–3 coupled strings per note, a soundboard, stretch tuning, sustain-pedal resonance, a register map and mechanical noises. The engine is fitted towards a real grand.
- **Deep FM**:
  - **16 algorithms** in one click, from a 2-operator stack to DX7 layouts
  - operators tuned by ratio (snapping to harmonic, inharmonic or bell ratios) or at a fixed frequency
  - level and rate key scaling
  - Plain, Smooth, Cross Pair or DX7 feedback
  - the **Operator EG**: the DX7's own envelope generator for any oscillator (4 rates and 4 levels, break-point keyboard scaling, velocity and rate scaling, a pitch envelope and LFO), so the DX7 ROM banks and imported .syx voices are ordinary, editable patches
  - a **noise operator**
- **Phase distortion**: the Casio CZ's Saw, Square, Pulse and Resonance I–III waves as warp modes, a second warp stage (the PD chain), and a warp envelope like the CZ's DCW. The wave display draws the warped cycle.
- **16 envelopes**, now DAHDSR (delay and hold), with key-rate scaling. Any oscillator can also use the MSEG as its envelope.
- **16 LFOs**, including the physics shapes **Bounce, Pendulum, Spring and Friction**. Their two controls adapt to the shape, Pendulum has a note kick, and RETRIG restarts the motion on each note.
- **64-slot modulation matrix** (was 32).
- **QUALITY**: Eco, Normal or High, to trade detail for CPU.
- Old patches and sessions load and sound as before.

### What's new in 1.1

- **Filter page redesign**:
  - both filters side by side, each with a type grid and slope switch
  - a live signal-flow diagram
  - a balance control for parallel filters
  - the resonator
  - The XTRA page is gone: its controls live where you'd look for them.
- **MAIN is the hub**:
  - oscillator cards that follow each oscillator's mode
  - F1/F2 filter tabs
  - AMP / FLT 1 / FLT 2 / MOD / ENV 4 envelope tabs
  - LFO cards you can drag straight onto knobs
  - Each card's open button jumps to the full page.
- **OSC 3 is a full oscillator**, identical to OSC 1 and 2. The sub moved to its own section: sine, square or saw, one or two octaves down, with its own level and filter route.
- **FM page**: a 3-operator matrix.
  - Every oscillator can modulate every other oscillator and itself.
  - Three FM styles: Phase, Through-Zero and Exponential.
  - Each operator has an OUT switch, so it can be a silent modulator.
  - There's a draggable operator diagram.
- **40 wavetables in eight categories**, chosen from a visual table browser.
- **Spectral warps**: reshape a wavetable's harmonics per oscillator.
  - Modes: Stretch, Shift, Odd/Even, Formant, Smear, Harmonic Cut, Low Pass, High Pass, Phase Disperse, Random Amps and Skew.
  - Built in the background, and exact in offline bounces.
- **Granular oscillator mode**: a cloud of grains read from any sample, with position, size, density, spray, pitch spray and stereo spread. The display animates the grains; drag it to move the position.
- **Chaos LFOs**:
  - Smooth Random, Drunk (random walk) and Chaos (Lorenz attractor) shapes.
  - A **KEY** switch runs an LFO per voice at the note's own pitch, for audio-rate modulation.
- **Trance gate** with up to 16 editable steps (level per step), swing, smoothing and host sync.
- **Generative MIDI** (SEQ tab):
  - snap played notes to one of 16 scales
  - **note spray** adds random scale notes around every note you play (count, range, direction, strum spread, chance, velocity randomness)
  - the arp gets a **Scale Random** mode and a **chance** control
- **Envelope and LFO editing**:
  - The ADSR graph follows the mouse exactly.
  - The LFO section has been redesigned.
  - The envelope cards and LFO cards select in place.
- **FX rack**:
  - coloured, scrollable stacked modules (like Vital or Serum)
  - one-click effect buttons in an empty rack
  - an OUTPUT strip with the soft clipper
- **Scope** shows the waveform, spectrum, or both.
- **35 new factory presets** that show off the new features: drums (kick, FM snare, metal hat, granular clap, tom, rim), FM bells and growls, spectral keys and pads, granular choirs and swarms, chaos patches, trance-gated chords, generative patches, and FX.
- Fixed: tape stop no longer leaves latency behind after it's released.

---

</details>

---

## Features

### Oscillators (6)

Oscillators work like Phase Plant modules, one full-size card each on PLAY. A new patch shows OSC 1 and 2; **+ ADD OSC** under the last card adds the next one, switched on, and **×** removes one (switches it off and hides it). Cards keep one size at any count and scroll smoothly past three; a switched-off oscillator is dimmed, not folded. An oscillator that is on is always shown. The FM page's diagram and matrix show only the added oscillators.
- Six modes per oscillator (Wavetable, Physical, Sample, Granular, Live and FM / DX7, the operator type):
  - **Wavetable**: 447 built-in tables: 120 factory tables in categories (Basic, Analog, Digital, Vocal, Spectral, Harsh, Organic, Chaos, Keys, Bass and more) and 327 from Surge XT's third-party packs, plus 256 patch tables (User 1–256) saved inside the patch.
    - Click the TABLE box for the visual browser (with audition); **LIBRARY** loads from your own `Documents/ilanaSynth Wavetables` folders.
    - **FRAME BLEND** in the card header: Crossfade between frames, Spectral (the harmonics glide) or Stepped.
    - Drop a mod source on the wave picture to route FRAME; each route shows as a band with a handle that sets its depth.
    - Load your own `.wav` with LOAD (as frames, or resynthesised from any recording), or drop audio onto the wave picture. Tables from Serum, Vital and other tools load with their frame size.
    - **EDIT** opens the wavetable editor (see the v1.3 notes). Editing a factory table copies it into a free patch table first; factory tables never change.
  - **Physical**: plucked, bowed, hammered or oscillator-driven string with adjustable stiffness (sharp upper partials), damping, pickup and excitation positions, pick hardness and a slap attack. Every knob is tuned so a sweep is easy to hear.
    - **Exciter picker**: six types, PIANO, GUITAR, BOWED, E-PIANO, DRIVEN and FEEDBACK, and a position switch above them for each type's engine: PIANO is MODAL, HAMMER or BRIGHT; GUITAR is MODAL, BURST or NOISE; BOWED is MODAL or LEGACY; E-PIANO is TINE or REED; DRIVEN is SAW, PULSE or OSC IN.
    - **Modal Piano, Modal Guitar and Modal Bowed**: real instruments played as their measured partials and body modes (a grand from a Spitfire render, a nylon guitar, a violin / viola / cello fitted to Spitfire's string quartet). The card's string knobs shape them (on the piano DECAY, DAMP, STIFF, HAMMER and DAMPER); aftertouch is the bow's grip, and Modal Bowed has WOLF and PIZZ. **SIZE** (x0.25 to x4) and **SCALE** move the body and neck physically, snap to real instruments with a named tick for each (hold Alt for in-betweens), and past x2 turn the body into a dense, ringing giant.
    - **CLICK** (plucked exciters, after PICKUP): 1 is the classic pluck with its slap of noise, 0 a clean pluck. Nylon String, fitted to real guitar recordings, uses 0 and a second string direction for its slow beating.
    - **Bow**: a stick-slip friction bow (two waveguides either side of the bow) with pressure and speed; MPE pressure and channel aftertouch increase bow pressure.
    - **Hammer**: a felt hammer whose contact gets shorter (brighter) with velocity and HAMMER hardness. EXCITE POS is the strike point (1/8 by default).
    - **Osc In**: the string is driven by what the FM matrix feeds this oscillator, so any oscillator can strike or bow it.
    - **COUPLING**: with UNISON 2–3 and a small DETUNE, a note's strings share the bridge, giving a piano's fast first decay and long beating aftersound.
    - **DAMPER** stops the string once the key (and sustain pedal) is up; **REGISTER** makes treble strings stiffer and brighter and bass strings longer.
    - Bridge buzz and velocity-sensitive fret rattle are optional.
    - **Tine** and **Reed**: electric pianos in place of the string, with DECAY, DAMP (tone), pickup DISTANCE and OFFSET, HAMMER and DAMPER.
  - **Sample**: any `.wav` up to 120 s, SF2 / SFZ multisamples (with a ZONES editor), or a **BOUNCE** of the patch itself (saved inside the patch).
    - Tuned or untuned playback, reverse, start and end points, fades, and independent loop points with crossfade and zero-crossing snap.
    - **PLAYBACK**: Gate, One Shot or Sustain Loop, ping-pong, a random start (it can land on the sample's onsets) and Linear, Cubic or Sinc interpolation.
    - **ROOT** note, with **DETECT** to find the recorded pitch; tempo-synced stretching (TIME); zoom, audition and **EXPORT** of the played range.
    - Five factory samples are built in: Metal Hit, Vocal Ah, Sub Tone, Vinyl Loop and Noise Rise. Right-click the display to pick one.
  - **Granular**: grains from the oscillator's sample (a vocal until you load your own).
    - Controls: POSITION, SCAN (the cloud travels through the sample, either way), FREEZE, SIZE (10–500 ms), DENSITY, SPRAY, PITCH RND and STEREO.
    - In ilanaSynth FX, **LIVE** reads the grains from the incoming audio instead.
  - **Live** (ilanaSynth FX): the incoming audio, with LEVEL and PAN, into the filters, FM and effects.
- **Spectral warp** (wavetable mode): Stretch, Shift, Odd/Even, Formant, Smear, Harmonic Cut, Low Pass, High Pass, Phase Disperse, Random Amps or Skew, with an amount. The display shows the warped wave.
- **Warp modes**: Sync, Bend +, Bend −, PWM, Mirror, Asym, Quantize, Formant, Squeeze, FM, Ring and **FM from Noise** (the NOISE card's generator as the modulator), and the Casio CZ's phase distortion: PD Saw, PD Square, PD Pulse and the resonant PD Res I–III (try them on the Sine table).
  - The **WARP 2** row is a second warp stage after the first (it also has FM, Ring and FM Noise); route an envelope to both for the CZ's DCW.
  - The wave display, frame trace, waterfall and spectrum draw every warp of both stages.
- **Unison** up to 16 voices (8 in physical, sample and granular modes), with detune up to 200 cents, stereo spread, stack mode (Classic, Hypersaw, Octaves, Fifths, Center Drop, 2x Octaves, Power, Major and Minor Chord, Harmonics, Odd Harmonics) and blend.
- **Per-oscillator controls**: level, pan, semitone and fine tuning, a filter route, chord modes, and an amp envelope picker (ENV 1–16, or the MSEG as a one-shot envelope).
- **SUB** and **NOISE**: a dedicated sub oscillator (sine, square or saw, −1 or −2 octaves, with COLOUR) and a noise layer in six colours (White, Pink, Brown, Blue, Violet, Grey), each with its own switch, sharing a filter route.
- **STEREO** (the dock's pop-up): voice SPREAD, unison PHASE randomisation, analogue DRIFT and **LOOSE**, a random per-note tuning of up to 40 cents (sharp and flat, or flat only).
- **QUALITY** beside oversampling: Eco caps each oscillator at four unison voices; Normal keeps the original rendering; High uses two half-step wavetable reads per output sample.
- **ACOUSTIC KEYS** on PLAY's KEYS and BOARD views, shared by every voice: a **soundboard** body (mix, tone for lid and mic position, size), **stretch tuning**, **pedal resonance** (with the sustain pedal, CC64, down the keyboard's strings ring in sympathy, with a bloom as the dampers lift) and **mechanical noises** (key release, damper felt, pedal), each with a level. Presets: Hammered Strings, Pedal Bloom, Honky Hammers, Bolted Strings, Bowed Board and Osc-Struck Strings (a hammered-string engine fitted towards a real grand, not yet a convincing piano, so the names do not claim one).
- **SYMPATHETIC STRINGS** on PLAY's STRINGS view: one to six shared drone strings ring from the mixed voices before effects. Choose amount and decay (a quarter second to 12 s ring time); tuning follows the GENERATE scale and root (AUTO), or MANUAL opens six notes of your own.

### FM
- A 6×6 matrix: rows modulate columns, and the diagonal is feedback.
- Only wavetable oscillators take FM as carriers. A Physical string takes it only with its Excite set to **Osc In**, where the incoming signal drives the string. Sample and Granular oscillators ignore it. Columns for oscillators that ignore FM are greyed out, and the diagram marks them **NO FM IN**. Every mode can still modulate the others.
- Styles: Phase, Through-Zero or Exponential.
- Each oscillator has an OUT switch; turn it off to make that oscillator a pure modulator.
- The operator diagram:
  - Drag from one oscillator to another to add or remove a route.
  - Drag onto an oscillator itself for feedback.
  - Click an oscillator to toggle its output.
- **Algorithms**: 16 one-click routings, from a 2-operator stack to seven DX7 algorithms. Click one to route the operators (it adds the ones it needs); the amounts stay editable, and the one the patch matches is lit.
- **Operator panel** (OP 1–6):
  - **TUNING**: Semitones, Ratio (with **SNAP** to harmonic, inharmonic or bell ratios) or Fixed Hz.
  - **FB TYPE**: Plain, Smooth (averaged and filtered: calm even at high amounts), Cross Pair (between the pairs 1-2, 3-4, 5-6) or DX7 (the DX7's own two-sample average).
  - **ENVELOPE** (any of the 16, the MSEG, or Op EG: the Operator EG), LEVEL and **KEY LVL** (level key scaling).
  - With **Op EG**, the card adds the envelope's graph, R1-R4 and L1-L4, OUTPUT, the keyboard scaling (BREAK, L/R DEPTH, L/R CURVE), RATE KEY, VEL and AMS; the **PITCH / LFO** tab holds the pitch envelope and the LFO they share.
- **Noise operator**: a NOISE row that frequency-modulates any oscillator with noise, with a colour control.
- Ring mod and hard sync (1 > 2).
- Every route is a modulation destination.

### Filters (2)
- 39 models in two pages of a type grid:
  - **BASIC**: Low, Band and High Pass and Notch (Airwindows' Y filters, 12 or 24 dB), Ladder LP and HP, Diode LP, MS-20 LP, Comb + and Comb −, Formant, Morph
  - **ANALOG, SHAPES and VOICE**: Ladder BP and Drive, SEM, OTA LP and BP, MS-20 HP, Steiner-Parker, Phaser Notch, damped and morphing combs, Vowel, Talking, Twin Peak, 303 Acid, Moog Drive, Vowel Morph, Comb Body
  - **AIRWINDOWS**: Z Low / High / Band Pass, Acid, X Low Pass, YNot, Holt, Angle, Pear, and a tuneable **Disperser** (an all-pass chain at the cutoff, key-tracked)
  - The analog models are zero-delay circuits solved every sample, so full resonance self-oscillates exactly at the cutoff and plays in tune with key tracking.
- Controls: cutoff, resonance (self-oscillating at the top), drive, key tracking, morph and slope. The filter envelope is an ordinary route (FILTER ENV to cutoff), so its depth sits on the cutoff's ring.
- **Routing:**
  - **Serial** (F1 into F2) or **parallel**, with a BALANCE control between the two filters in parallel.
  - Each source can go to Filter 1, Filter 2, both filters in parallel, or skip the filters.
- Drag the markers on the response display to set cutoff and resonance.
- **BODY**: a tuned resonator or a material body (bar, plate, bell, shell, guitar) with amount, decay, size (snapped to semitones), offset and key tracking. On PATCH it is a cable stage like the filters.
- **WEST COAST**: a wavefolder into a vactrol low-pass gate, after the filters or as Filter 2, struck by each note or any mod source.

### Envelopes & LFOs
- **16 tension envelopes**: AMP, FILTER 1, FILTER 2, MOD, ENV 5 and ENV 6–16. The five original parameter sets keep their saved IDs.
  - On PLAY, the **ENVELOPE** card shows the patch's envelopes as pills (each one drags onto a knob), the selected one's graph and its DRIVES list. The arrows step through them, **+** adds the next one to the patch, and **EDIT** (or the title) opens its compact pop-up editor with every setting. The dock's chips open any source's editor the same way, on any page.
  - Drag the graph's handles for A / D / S / R; the value shows beside the handle. **CURVE** bends the attack, decay and release together, and the dot on each segment curves that segment alone. Double-click a handle or a dot to reset it. The time ruler sits under the graph.
  - Each is a DAHDSR: **DELAY** and **HOLD** knobs, plus **KEY RATE**, which shortens every stage up the keyboard.
- **16 LFOs**, in PLAY's **LFO** card the same way (pills, graph, DRIVES, **+** and **EDIT**):
  - Shapes, grouped in the SHAPE menu: Basic (Sine, Triangle, Saw up, Saw down, Square), Drawn (Draw, Steps, Curve), Random, Chaos and Physics. The older takes on some of these (the first S&H, Smooth Random, Drunk, Chaos and the classic physics shapes) sit under Legacy while a patch uses one.
  - **Steps** is a shape: the LFO's graph becomes 16 bars to drag.
  - Simulated shapes have two outputs: drag the **A** or **B** tag on the graph (or the card's **B**) onto a knob.
  - LFO 5–16 cost nothing until a mod slot uses them.
  - Free rate or host-synced divisions, and a start phase.
  - **RETRIG** runs the LFO per voice.
  - **KEY** runs it per voice at the note's pitch × RATE / 4 Hz.
- **The Curve editor**:
  - Click to add a point, drag to move it, drag a segment to bend it, and double-click a point to delete it.
  - Right-click for presets, grid, flip and reverse.

### SEQ, MSEG and the clocked S&H
- **MSEG**: a 4-stage looping shape, edited in its pop-up from the dock (drag a point; right-click for shapes). It is also an oscillator ENVELOPE choice.
- **Clocked S&H**: a random value on every step of its DIVISION. It joins the sources once a mod slot uses it.
- **Arpeggiator**: 9 modes (Up, Down, UpDown, Random, DownUp, Converge, Walk, Chord, Scale Random), 1–4 octaves, host-synced rate, gate and step chance, with a live pattern display.
  - While the host plays, steps lock to its beat grid. Notes start and stop on the exact sample they arrive.
  - It stops on All Notes Off, All Sound Off or when the host transport stops, so a clip whose note-offs go missing can't leave it running.
- **The Generative card** has three tabs:
  - **ARP**: the arpeggiator above.
  - **CLIP**: the clip sequencer: choose a clip (1–8), draw notes in the piano roll or import a .mid file. Double-click adds a note on the GRID (1/4 to 1/32, straight or triplet) at the last velocity set; click selects (shift adds), a drag on empty space selects a group; drag to move or resize, right-click or Delete removes; Ctrl+A / C / V / D select all, copy, paste (at the playhead, else after the selection) and duplicate; arrows nudge (shift: octave / bar). The lane under the roll sets velocities, Ctrl+wheel zooms in time, and a placed or picked note plays briefly (except in KEY TRANSPOSE while the clip is on). KEY TRANSPOSE plays it while a key is held, transposed from C3; HOST PLAY runs it with the host's transport.
  - **EUCLID**: a Euclidean rhythm. STEPS (2–32), HITS spread as evenly as possible over them, ROTATE, RATE and GATE. The ring shows the pattern and the step playing; drag on it to change the hits (up/down) or rotate (sideways). TARGET picks what it drives:
    - **Notes**: rests the arp's steps between hits. With the arp off, it plays the held chord on each hit.
    - **Exciter**: re-strikes the Physical strings of the notes held, on each hit, sample-accurately.
    - **Trance Gate**: the Trance Gate effect plays the rhythm (add the effect in FX).
  - **PROB SEQ**: a probability sequencer. Hold keys and it plays them through up to 16 steps. Each step has a CHANCE, a RANGE (how far above the key it may land, snapped to the scale) and a RATCHET (1–4 quick repeats). Drag in the lanes to draw; double-click a step to reset it. While on, it takes over from the arp.
  - While the host plays, all three lock to its bar.
- **Generate**:
  - Scale and root, with optional snapping of played notes.
  - **Note spray** adds random notes from the scale around each note you play:
    - 1–8 notes, up to 24 semitones away
    - upward, downward or both
  - **Strum** (Up or Down, with STRUM TIME): notes that start together, played chords and sprayed notes alike, come out one after another in pitch order.
    - a strum spread in ms
    - chance and velocity randomness

### Modulation
- **Matrix** (its own tab): 64 numbered, sortable slots with ENV 6–16 as additional sources and OSC 4–6 as additional destinations. At 100 % a route sweeps its knob's whole range.
  - Each slot has depth, a response curve, polarity (Natural, Unipolar, Bipolar), a **Via** source that scales the routing, and bypass.
  - An empty matrix offers six one-click starters: LFO 1 > Cutoff, Mod Env > Frame, Wheel > Vibrato, Velocity > Cutoff, LFO 2 > Pan and Macro 1 > Drive.
  - Every FM cell, including those to and from OSC 4–6, is modulated per note, so envelopes and velocity shape each note's FM on their own.
- **Sources**:
  - LFO 1–16 and the MSEG
  - the MOD / FILTER 1 / FILTER 2 / AMP / ENV 5 envelopes, plus ENV 6–16
  - velocity, key track and random
  - mod wheel, aftertouch and expression
  - 8 macros and a clocked sample & hold
- **Drag a source chip or card onto any knob** to assign it.
  - Drag the coloured dot next to the knob to set the depth, or double-click the dot to remove the routing.
  - Hovering a source highlights everything it modulates.
- **Right-click any knob** for quick modulation, reset, copy/paste and MIDI learn. Each route into the knob has its own submenu: Unipolar, Negative, Bipolar, Stereo, a typed amount, Bypass or Remove.
- **Per-voice routes**: a per-note source (velocity, key track, random, an envelope or a retriggered LFO) on an engine knob (string, bow, hammer, pickup, SIZE, SCALE, grain, sample fades, WARP 2, BODY, WEST and the rest) gives each voice its own value, set at note-on.
- **Eight macros** with editable names (double-click a name), in the dock as two pages of four (a dot marks a page with a macro in use). Every factory preset names its macros for what they do, and EVOLVE can drift them.

### Effects rack (10 slots, 42 module types)
**Modules:**
- **Drive and dynamics**: Drive (tube / fuzz / clean), Bit Crusher, Amp, Compressor, OTT, Limiter, Utility
- **Modulation**: Chorus, Phaser, Flanger, Dimension, Tremolo, Comb
- **Delay and time**: Delay (with tape pitch and wow), Multi-Tap delay with a drawable tap grid, Feedback, Tape Stop
- **Space and texture**: Reverb (Room, Hall, Plate, Shimmer, Spring, Gated, and user IR loading), Smear, Freeze, Granular Stutter (reverse and pitch)
- **Vocoder**: a channel vocoder (8–24 bands) driven by the audio input or a built-in Talk modulator
- **Trance Gate**: up to 16 custom steps or patterns, among them seven classic chops (16ths, 8ths, Offbeat 8ths, Classic 1101, Trance x.xx, 3-3-2, Stutter), with swing and **LENGTH**, how much of each step stays open so neighbouring steps retrigger
- **Tone**: Tilt EQ, 3-band parametric EQ, and **Filter**: any of the 39 filter models on the rack, so a PATCH loop can run through one
- **Stereo and pitch**: Haas, Stereo Width, Frequency Shifter, Ring Mod, Octaver, Vowel filter
- **Airwindows**: 54 of Chris Johnson's Airwindows algorithms (MIT), in one all-in-one module and in ten category modules (Tape, Saturation, Reverb, Delay, Modulation, Dynamics, EQ, Console, Lo-Fi, Stereo), picked from a menu by family: tape and saturation (ToTape6, IronOxide5, Density, Spiral2, Tube2, Mojo...), consoles (Console7, Channel9), EQ (Air, Capacitor2, Baxandall2, Isolator2, Holt2), dynamics (Pressure5, ButterComp2, Logical4, Pop2), space (Galactic, kCathedral, Verbity2, Chamber, MatrixVerb), stereo (Wider, Srsly2, ToVinyl4), lo-fi (DeRez2, Deckwrecka, BitShiftGain) and character (DrumSlam, Inflamer, Flutter, ChorusEnsemble); the knobs take each algorithm's own names

**Rack controls:**
- Modules are coloured by family, every card the same size, stacked in a scrollable view. Cards can be duplicated, copied, pasted and reset.
- Every slot has bypass, blend, solo and a per-slot CPU readout.
- Drag rows to reorder them; bypass, solo and blend move with the effect.
- An empty rack offers one-click Reverb, Delay, Chorus, Drive, OTT, Trance Gate, Phaser and EQ.
- **A/B chains**, with copy A to B, copy and paste of whole chains, saved chains in the CHAIN menu, and **KEEP FX** to keep the rack while you load presets.
- The OUTPUT strip has the soft clipper and clip gain.

### Voice & global
- **Voices**: 32-voice polyphony with a voice limit, Poly, Mono and Legato modes, and multi-core rendering on real-time threads (settings menu) that is byte-identical to single-threaded.
- **VOICE in the dock**: voice mode, voices, pitch-bend range, glide and LEGATO (glide only between held notes).
- **MPE mode** in the settings menu.
- **Microtuning**: Scala scales (.scl) with optional keyboard mappings (.kbm) from the settings menu (Tuning); saved inside the patch, STRETCH still applies on top.
- **Oversampling**: 2x or 4x for the voice engine (settings menu or the scope panel).
- **Output**: master volume, and 8 macros with MIDI learn.

### Scope
- A panel that floats over any page (SCOPE at the right of the tab row), or expands to fill it.
- Waveform, spectrum or split view, with HOLD and PEAK hold.
- Stereo meters with click-to-solo.

### Interface
- **Design**: calm flat graphite with one accent colour (5 skins: Ember, Ice, Acid, Neon and Neon to Ice), Manrope type with fixed-width digits, and glowing, animated controls: knob arcs flare as they move, switches slide, lit buttons breathe. Resize it from the corner (75–200%) or from the settings menu. On Windows and Linux it is drawn with **Vulkan** (Settings > Vulkan rendering), falling back to Direct2D or OpenGL.
- **Tabs**: **PLAY** (oscillators, filters, strings and keys, WEST COAST, envelopes, LFOs, BODY, sub and noise on one page, plus the VECTOR pad), **MATRIX**, **FM**, **SEQ**, **FX** and **PATCH**; tabs with several pages switch them at the right of the tab row. Ctrl / Cmd + 1–6 switch tabs. Switched-off oscillators are dimmed, and the FX rack lists only the slots in use plus one to add to.
- **Header**:
  - preset name with category and an EDITED marker
  - previous / next and favourite
  - SAVE
  - undo / redo with history
  - COMPARE: flip between two versions of the patch (A and B)
  - DICE: randomise or mutate the patch, or one section of it
  - settings
- **The dock**: the modulation source chips (each shows its route count and a live trace; click one to open its editor, drag it onto a knob), VOICE, STEREO, the macros in two pages of four, master and an output meter (it lights red after a clip; click to reset). The on-screen keyboard opens with KEYS.
  - A source chip glows with its source's live value while that source modulates something.
- **Help**: tooltips on hover, and a welcome tour (re-open it with the `?` button).
- **Presets**: 730 factory presets: 442 sound-design presets in Bass, Lead, Pluck, Pad, Keys, Chords, Arp, Drone, Drums, Generative and FX, and 288 DX7 voices (the ROM banks and Dexed) filed by bank. The browser has search (names, categories and tags), favourites, user presets (including `.syx` import) and can dock as a side panel.

---

## Installing

### Windows: build and install from source (one click)
Double-click **`build-and-install.cmd`** in the repository folder.

**What it does:**
- Asks for administrator rights and builds the Release VST3 and standalone.
- Copies the VST3 to `C:\Program Files\Common Files\VST3\ilanaSynth.vst3`.
- Puts the standalone in `C:\Program Files\ilanaSynth`, with a desktop shortcut.
- Tells you what went wrong if a tool is missing.

**You need:**
- Visual Studio 2022 (Community or Build Tools) with *Desktop development with C++*
- Git
- internet access the first time (JUCE is downloaded)

Close your DAW first, then rescan plugins once it finishes. To update, pull the changes and run it again:

```powershell
git checkout main
git pull origin main
.\build-and-install.cmd
```

The script also installs **ilanaSynth FX** (`C:\Program Files\Common Files\VST3\ilanaSynth FX.vst3`). In Ableton Live it appears under Audio Effects: put it on an audio track (or after an instrument) and play into it. It needs no MIDI (use TRIGGER on the INPUT page); to play it from a MIDI track, set that track's MIDI To the FX track.

### Windows: installer
1. Run `ilanaSynth-1.1-Windows-Setup.exe`, which installs both plugins (VST3 and CLAP) and the standalone. Or copy the `ilanaSynth.vst3` folder to `C:\Program Files\Common Files\VST3\`.
2. Rescan your plugin folder in your DAW.
3. The standalone `ilanaSynth.exe` needs no DAW at all.

### macOS
RC 1.0 is tested on Windows and Linux. The macOS build is there but may need testing.

Release builds (VST3, AU, CLAP and the standalone, universal) come from the Release workflow; they are signed and notarised when the repository has the Apple signing secrets (see `.github/workflows/release.yml`). To build it yourself (about ten minutes, and internet the first time for JUCE):

```bash
xcode-select --install   # Apple compilers, once
brew install cmake       # or the .pkg from cmake.org
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Copy the built `ilanaSynth.vst3` to `/Library/Audio/Plug-Ins/VST3/` (or `~/Library/Audio/Plug-Ins/VST3/`), the `.component` to `/Library/Audio/Plug-Ins/Components/` and the `.clap` to `/Library/Audio/Plug-Ins/CLAP/`, then rescan in your DAW. Copy the `.component`, don't symlink it: the Audio Unit registrar doesn't follow links (`auval -v aumu Ilns Ilan` checks the synth, `auval -v aumf Ilnf Ilan` the FX).

On macOS the interface draws with CoreGraphics by default; the settings menu's GPU rendering (OpenGL) is there to try, but measured on an M4 it is slower. `tools/verify.sh` runs the whole gate on a Mac too (it uses an installed `/Applications/pluginval.app`, `brew install --cask pluginval`).

The standalone app is in `build/ilanaSynth_artefacts/Release/Standalone/`. If macOS refuses to open it, run `xattr -dr com.apple.quarantine <path to ilanaSynth.app>`.

### Linux
Install the build packages once (Debian/Ubuntu: `sudo apt install build-essential cmake ninja-build libasound2-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxext-dev libfreetype-dev libfontconfig1-dev libgl1-mesa-dev`; Arch: `sudo pacman -S --needed base-devel cmake ninja git alsa-lib libx11 libxrandr libxinerama libxcursor libxext freetype2 fontconfig libglvnd`), then:

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Copy `build/ilanaSynth_artefacts/Release/VST3/ilanaSynth.vst3` to `~/.vst3/` and `build/ilanaSynth_artefacts/Release/CLAP/ilanaSynth.clap` to `~/.clap/` (the same for ilanaSynth FX). `-DILANA_CLAP=OFF` skips CLAP.

The settings are in `~/.config/ilanaSynth/`. With a compiler other than the one the test renders were pinned with (GCC 16, for one), run the gate as `ILANA_OTHER_COMPILER=1 tools/verify.sh`.

---

## Using it

- **Hover any control** for a description and its value.
- **Right-click a knob** to assign a modulation source, clear modulation, reset to default or copy/paste the value.
- **Drag a source chip or LFO/envelope card** onto a knob to modulate it.
- **Drag a `.wav`** onto an oscillator's waveform display to load it as a sample. This switches the oscillator to Sample mode, or keeps Granular.
- **Click the TABLE box** to browse wavetables visually.
- **SAVE** asks for a name, category and tags, and stores the preset in `Documents/ilanaSynth Presets`.
  - The FOLDER button in the preset browser opens that directory.
  - Use the `…` menu to export a preset file anywhere.
- **The preset browser** (click the preset name) drops down under the name, with every category (and Favourites and User) on the left, and search.
  - Click a preset to hear it. The browser stays open, so you can audition a few.
  - Up/Down step through the list, loading as you go. Enter or a double-click keeps the preset and closes the browser. Esc or a click outside also closes it.
  - Click the star on a row to make it a favourite. Right-click a row for more options.
  - **SURPRISE ME** loads a random preset from the list shown.

### Good to know
- The FX rack is empty on INIT: click any effect in the grouped list (Space, Drive, Motion, Rhythm, Tone & Level), or click any of the 10 rows.
- Spectral warps work on every wavetable, factory, built-in and your own patch tables.
  - Changing a warp's amount rebuilds the table in the background, so it isn't a modulation target.
  - To move the tone over time, modulate FRAME instead.
- Note spray and scale-random arps are random by design, so each playthrough differs.
- **Old patches:**
  - String mode loads as Physical at the same mode index. The new controls default to the old string sound.
  - OSC 3 was a sub-style oscillator before 1.1. Old patches are converted automatically on load, including the user wavetable slots, which moved to positions 41–44.
  - Older patches that used the XTRA page keep their settings; the controls now live on PLAY and FM.
  - Patches that used the removed knobs (filter ENV AMOUNT, AUDIO FM, OSC FRAME, WARP ENV, TENSION) get the same sound back as matrix routes or segment curves, and routes saved before beta 1.4 are rescaled to the new full-range depth.

### Windows high-DPI displays
If the interface looks soft on a display scaled to 125–200%:
- In Live: **Preferences → Look/Feel → enable HiDPI mode**.
- Right-click the plugin's title bar (or its entry in Live's browser) and disable **Auto-Scale Plug-In Window**. Live upscales plugin windows, which softens everything; with it off, the interface is drawn 1:1.
- Choose a size from the settings (gear) menu, or drag the window's corner, so the window is a comfortable size while still rendering at native resolution.

---

## Building from source

**Requirements:** CMake 3.22+, a C++20 compiler, and internet access for JUCE (fetched automatically).

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release      # Windows: cmake -B build
cmake --build build --config Release
```

**Targets:**
- `ilanaSynth_VST3` and `ilanaSynth_Standalone`
- `ilanaTableTest`: the offline regression suite
- `ilanaSnapshot` and `ilanaFingerprint`

**Tools:**
- `ilanaSnapshot snapshots/out [factory preset index]` renders every tab, sub-tab and FX module panel to PNGs, without a DAW or display.
- `ilanaSnapshot --uitest` drives the editor and checks its wiring.
- `ilanaFingerprint out.csv` records loudness, brightness and width for every factory preset.
- `python3 tools/compare_fingerprints.py before.csv after.csv` flags presets whose sound changed.
- `ctest --test-dir build` runs the regression suite and the UI test.

---

## Project docs

- [HANDOFF.md](HANDOFF.md): current state, rules and open issues (read first)
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): code map, tests and tools
- [docs/DECISIONS.md](docs/DECISIONS.md): why things are the way they are
- [docs/REVIEW-PLAN.md](docs/REVIEW-PLAN.md): the roadmap and what is done
- [docs/UI-CONVENTIONS.md](docs/UI-CONVENTIONS.md): the interface's shared rules
- [docs/SELF-HOSTED-RUNNER.md](docs/SELF-HOSTED-RUNNER.md): running the gate on a Windows PC
- [ilanaModule](https://github.com/orth4x0r/ilanaModule): the modular sister plugin built from these sources

---

## Licence and credits

ilanaSynth is a personal project with **no licence file**: it is not offered for redistribution or reuse, and no open-source licence is granted. Some features are modelled on what Vital, Serum, the Yamaha DX7 and other synths do; they are reimplemented from their behaviour, and HANDOFF.md keeps a list of anything derived from third-party code.

Third-party parts keep their own licences:
- [JUCE](https://juce.com) (fetched at build time) and clap-juce-extensions
- [Airwindows](https://github.com/airwindows/airwindows) algorithms by Chris Johnson (MIT)
- MTS-ESP client by ODDSound (ISC-style permissive licence, `src/thirdparty/mts-esp/LICENSE`)
- [zstd](https://github.com/facebook/zstd) 1.5.7 decoder (BSD), fetched at build time, for reading Serum 2 presets
- AKWF wavetables and VCSL samples (CC0), Manrope typeface (OFL)
- The built-in Surge pack wavetables are the third-party packs that ship with [Surge XT](https://surge-synthesizer.github.io), by their authors (listed in `content/wavetables/Surge Packs/SOURCES.md`); they are here for personal use only
- The DX7 operator engine is a port of the open-source msfa engine (as used in Dexed); the ROM and Dexed voice banks are Yamaha factory voices

---

*ilanaSynth 1.1, page updated 10 December 2026: El Sinte de Big Ilana Da GOAT. Para un sonido más bruto.*

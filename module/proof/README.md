# ilanaModule step 0: the proof plugin

Plan: https://claude.ai/artifact/NV7wQLHnk6HCdMwHEH7QGh · mockups:
https://claude.ai/artifact/8EWXHhE9pUk6tqvYDwpzoN · identity and features:
https://claude.ai/artifact/QGmc5QSySAAdUdr2gJ5vtB · open-source borrowing:
https://claude.ai/artifact/VBYAHboF5MhatN341yRxAc

Step 0 of the approved ilanaModule plan: before building the canvas, prove on
ilana's Windows PC, in Live, the three things the design leans on.

1. **A patch compiles while the plugin runs.** The plugin holds a Faust patch
   (two-operator FM). COMPILE builds it with libfaust's interpreter first
   (plays at once), then with libfaust's LLVM JIT (native speed) on the same
   background thread, and swaps each in without stopping held notes. A broken
   patch shows its error and the last good one keeps playing.
2. **Live takes MIDI from a VST3 instrument.** MIDI OUT echo sends every played
   note an octave up on channel 2; MIDI OUT generator sends eighth notes on
   channel 3 (follows Live's transport, its own 120 BPM when stopped).
3. **Multi-out shows up.** Main out = the FM carrier; OUT 2 = the modulator alone.

## Compiler pick: libfaust (not Cmajor)

- One library has both halves of the plan's "instant interpreter + compiled
  code moments later": libfaust's interpreter backend and its LLVM backend
  take the same source. Cmajor's engine is an LLVM JIT only (no interpreter
  to fall back on) and is loaded as a separate `CmajPerformer` library, GPLv3.
- Windows is ready-made: the official Faust package ships
  `libfaustwithllvm.lib`, static with LLVM inside, built /MD Release like JUCE
  (checked object by object), so the plugin is one self-contained VST3.
- Faust is a pure DSP language with a big library of filters, oscillators and
  physical models, which suits the CODE module (step 2b) too; it can also emit
  Cmajor source, so nothing is locked out.
- Cmajor was not measured: its prebuilt LLVM isn't reachable from the cloud.

## Numbers (cloud, Linux, 4 cores, 48 kHz, 8 voices)

`ilanaModuleProofBench`, median of 7 forced compiles:

| backend | first compile | compile | make 8 voices | speed | CPU, the 8-note phrase |
|---|---|---|---|---|---|
| interpreter | 4.7 ms | 4.5 ms | 0.2 ms | 54x real time | 1.8 % of a core |
| LLVM JIT | 19.8 ms | 17.1 ms | 0.5 ms | 257x real time | 0.39 % of a core |

Interpreter vs LLVM, same phrase: largest difference -132.5 dB (plan target:
below -120 dB). The interpreter is about 5x slower than compiled code, so it
is the stop-gap the plan meant, not something to run a big patch on.

Found on the way: libfaust can't run two compiles at once (two instances in
one set crashed its parser). Every factory create/delete in the process
takes one lock (`faustLock()` in FaustEngine.h); the host test runs six
instances compiling together.

## Build and test

Linux (cloud):
```
tools/module-proof/build-libfaust.sh
cmake -B build-proof -G Ninja -DCMAKE_BUILD_TYPE=Release -DILANA_MODULE_PROOF=ON -DILANA_FAUST_DIR=$PWD/ext/faust
cmake --build build-proof --target ilanaModuleProof_VST3 ilanaModuleProofBench ilanaModuleProofTest
build-proof/module/proof/ilanaModuleProofBench
xvfb-run -a build-proof/module/proof/ilanaModuleProofTest_artefacts/Release/ilanaModuleProofTest [shot.png]
```
Windows (ilana's PC, administrator PowerShell for -Install):
```
powershell -ExecutionPolicy Bypass -File tools\module-proof\build-proof.ps1 -Install
```
Downloads the Faust package (~140 MB, once), builds Release, runs the bench,
installs `C:\Program Files\Common Files\VST3\ilanaModule Proof.vst3`.

## The Live check (ilana's PC)

1. Rescan plugins; put **ilanaModule Proof** on a MIDI track; play: FM sound.
   The readout says LLVM JIT and shows both compile times.
2. Hold a chord, change `0.9997` to `0.99995` in the code, Ctrl+Enter: the
   chord keeps playing with a longer release. Type junk, Ctrl+Enter: an
   error shows, sound keeps going.
3. New MIDI track with an instrument, **MIDI From** = the proof track
   (choose "ilanaModule Proof" in the second box), monitor In. Play the
   proof track: the second track plays an octave up. Tick the generator
   switch: it plays eighths on its own while Live runs.
4. New audio track, **Audio From** = the proof track, choose "Out 2":
   you hear the modulator alone.
5. Two or three proof instances at once, compile in each: no crash.

# Current handoff

Updated 2026-12-26. The source tree is the source of truth.

**This repo is ilanaModule** (public since 2026-12-10, `orth4x0r/ilanaModule`): a copy of ilanaSynth with its full history, made 2026-12-06 for the Grid-style modular plugin (plan, mockups and ilana's calls: the links in `module/proof/README.md` and project memory). Remote `upstream` = `orth4x0r/ilanaSynth`. **Shared DSP is fixed only in ilanaSynth, then pulled here** (`git fetch upstream main && git merge upstream/main`); never fix ilanaSynth code in this repo. Third-party code: [THIRD-PARTY.md](THIRD-PARTY.md). Work on a branch and open a PR; the owner merges. Cloud sessions work on their assigned branch.

**Keep this file short** (under about 80 lines): current state, next step, open issues, the rules and the gate command. Every session reads it first, so each long note costs every later session. Put a finished piece of work here as ONE line (what, PR, where its notes are); the full write-up goes at the top of [docs/MODULE-HISTORY.md](docs/MODULE-HISTORY.md), and State bullets older than the last three move there too.

## State
- **Patch browser, menus and windows (2026-12-26, PR 55; ilana's tap on "Build all of it, both synths"):** the browser stands over the page like ilanaSynth's (lists with counts, tags, the chosen patch as a small map with what is in it); menus open with what was clicked and its value; Scenes, Mutate, Cable tools, the box library, the code window, renaming and every question share `module/plugin/PanelLook.h` and ilanaSynth's `src/gui/WindowParts.h`. No sound change. Notes at the top of docs/MODULE-HISTORY.md.
- **Compiler back in the plugin (2026-12-26):** the installed ilanaModule plugins lacked libfaust (CODE boxes and split blocks silent) while the tests had it: an `include_guard (GLOBAL)` in `cmake/IlmFaust.cmake`. Now a configure with `ILANA_FAUST_DIR` that would leave the plugin without it stops, and `ilanaModulePluginTest <vst3>` plays a CODE box in the finished plugin (verify.sh, the build scripts, GitHub on Linux and Windows).
- **Improvements 2 to 7 (2026-12-25, branch `claude/project-thread-lokt71`; ilana: "do al that"):** a 0 dBFS ceiling on the outputs, idle CPU nearly halved, tidier cards, an automatic Linux check on GitHub, this file cut from 69 KB. ilanaSynth's half: preset files are one undo step, long echoes, counted "+ n more".
- Everything before that (roadmap steps 0-5, the eight identity features, preset import, the CLAUDE tab, bug rounds): [docs/MODULE-HISTORY.md](docs/MODULE-HISTORY.md), one entry each, with its files and tests.

## Where things are
- `module/engine`: the sound. `Catalog` (every box kind), `Patch` (boxes, cables, groups, scenes; JSON), `Engine` (plans, voices, the audio loop), `*Boxes.cpp` (the boxes), `Snap` (which boxes touch, first arrangement), `ImportIlana` (ilanaSynth presets), `compiler/` (Faust: split boxes, the CODE box).
- `module/plugin`: the window. `ModuleProcessor` / `ModuleEditor`, `Canvas` + `SnapCanvas` (the patch), `BoxView` + `BoxFiles` + `BoxPictures` + `CardPlan` (a card), `PerformView`, `PresetBar` / `PresetBrowser`, `McpServer`, `ClaudeChat`.
- `src`, `tests`, `tools`: ilanaSynth's, pulled from upstream.

## Demos
`ILANA_RENDER_DEMO=build/demo ilanaTableTest` writes the keys demos, `build/demo/fm-pd/` and one folder per M8 milestone (`m81/`...); `ILANA_DEMO_ONLY=m81` renders one milestone's. `ILANA_RENDER_DEMO=build/demo/fx ilanaFxTest` writes the FX presets over drums, plucks and a voice. The EP references are in `build/reference/ep/` and the fitted notes in `build/fit-ep/<model>/base/`.

## Rules that still apply
- ilanaModule's "Snap together" canvas and ilanaSynth's "Side by side" pages are ilana's own picks: polish, never undo. UI reviews score against Vital and Serum 2; no unused space is the top priority.
- **Old presets must not change.** Check with `ilanaFingerprint` before and after, then `python3 tools/compare_fingerprints.py before.csv after.csv`. The only baseline is `tests/fingerprints-linux.csv` (committed; `tools/verify.sh` compares against it; a row per filter model; Live Body and Live Wah always differ run to run, everything else is identical run to run). New presets are appended at the end of the list. The release polish changed fingerprints on purpose, each explained in ROADMAP: debug 1 (38: continuous knobs; a patch load resets tails and modulators), debug 2 (21: voice state cleared on load), debug 5 (14 strings: tuning fix); the Linux baseline was updated for them. Windows has no fingerprint baseline: use the Linux one plus the Windows syntax check below.
- **Parameter IDs and choice indices are never renumbered.** New choices, destinations and sources are appended.
  - Mod destinations: the 115 legacy parameter destinations are fixed at 96..210; OSC 4â€“6 start at 211; newer parameters are appended after `Destination::Count` (`paramDestinationFor`), in list order (M4's 89, then M5/M6's 52). `maxDestinations` is 2048 (989 used: M7.3's pickup and M7.5's input parameters came after M7.2's BODY; review 7 appended 534 more so every ring-drawing knob takes a source).
  - LFO 5â€“16 and ENV 6â€“16 are appended sources. Mod slots 33â€“64 are appended parameters.
  - Appended choices: warp modes PD Saw..PD Res III are 10â€“15; amp envelope MSEG is 16; excite Tine 7, Reed 8, Modal Guitar 12, Modal Bowed 13; oscillator mode Live 4; wavetable choices User 5â€“16 after User 4; mod source Input Env after LFO 16, then LFO 1 B..16 B; LFO shapes 16â€“29 (M8.1).
- **Randomness:** new features get their own random generators (as `lfoPoolRandom` and the FM noise operator's `fmNoiseRandom` do), so existing presets' random sequences don't shift. Physical string banks have explicit seeds for the same reason.
- **Per-block parameter reads** use a `ParamRef` member (resolved once), not a string built each block (CPU pass).
- **New features default to the old behaviour** and skip their code while unused (feedback type, noise, key scaling, PD chain), so old presets render bit-identically.
- **Sounds are fitted to a reference before they count as done** (ROADMAP, "When a milestone is done"). Tools: `tools/analyse_note.py`, `tools/fit_piano.py`, `tools/fit_ep.py`, `ilanaRefHost`, `ILANA_NOTE_DEBUG`, `ILANA_RENDER_DEMO`, `ILANA_PRESET_OVERRIDES`. Reference recordings go in `build/reference/` (not committed).
- **UI work: ilana's aesthetic checklist (2026-10-19: "apply them to all redesigns and ui work before telling me its Done").** Self-check every picture against it and report each as pass or fail before showing it: matches the mock element by element (sizes, positions, wording, graphics; "can't fit" and "existing style" are not reasons); no dead space, empty tails, empty cells or half-empty sections; even knob gaps and even left/right margins; labels share one left edge and toggles sit in one column; controls centred in their section; no clipped labels; values keep about 3 px clearance from rings and are one size (no shrink-to-fit); no stretched menus; pictures and graphs big and readable; nothing smaller than in the mock. Compare mock and real at full size and measure, do not eyeball.
- **Each milestone ends with** all targets building, `ilanaTableTest` and `ilanaSnapshot --uitest` at 0 failures, the fingerprint check and a commit.

## Verify
```
tools/verify.sh           # the gate: build, ilanaModule engine + canvas tests, unit + FX tests, --uitest, fingerprints vs the Linux baseline, pluginval
tools/verify.sh --quick   # same without pluginval
XWIN=/path/to/xwin-splat tools/win-syntax-check.sh <files>   # Windows-only compile errors (clang-cl, syntax only)
```
The split and CODE boxes need libfaust: `sudo apt-get install llvm-18-dev`, `tools/module-proof/build-libfaust.sh`, then configure with `-DILANA_FAUST_DIR=$PWD/ext/faust`. Run `ilanaModuleEngineTest` from `build/`. GitHub runs the module's half on every pull request, on Linux and Windows (`.github/workflows/module.yml`).
`tools/verify.sh --all` also builds the dev tools. On Windows: `tools/verify.ps1`. `ILANA_TEST_ONLY=fm ilanaTableTest` runs only the M5/M6/M6b tests (about a minute); `ILANA_TEST_ONLY=modulators` only M8.1's (likewise `piano`, `west`, `filtermodels`, `feedback`, `resample`); several groups: `ILANA_TEST_ONLY=sweep,oldstate` (all keys: `docs/ARCHITECTURE.md`, or give a wrong one to list them). `ILANA_TEST_ONLY=sampler` the sampler steps (`tests/SamplerTests.inc`), `ILANA_TEST_ONLY=polish` runs the release-polish regressions, `ILANA_TEST_ONLY=library` the factory library check (`ILANA_LIBRARY_LEVELS=1` prints each preset's level against the median), `ILANA_LEVEL_PROBE="A|B"` renders presets fresh and prints their levels, `ILANA_PARAM_TEXT=1` prints every parameter's help and its text at min/default/max, `ILANA_TEST_ONLY=ks` the string tests.

## Open issues
Reviewed 2026-11-26 for RC 1.0 (ilana: "a lot of these issues are old and not up to date"). The MAIN LFO relayout note was stale (shape changes relayout at once through a parameter listener) and BODY now follows bend and the lead oscillator's fine tune and pitch modulation. What is left are gaps, not bugs (RC checklist: ilana accepts them or not):
- **EP fit gap:** tine 124, reed 135 (both from about 2000; listening round passed 2026-09-27); the rest is mostly the onset spectrum and between-partial noise (see the history file).
- **Piano realism:** the hammered-string piano engine is kept for sound design, not as a piano. The Modal Piano (Spitfire-fitted) is the piano; further refits plateaued and wait until after 1.0.
- **CPU timing tests are noisy** on a busy box (the Resample timing test fails when run beside the UI test or pluginval, passes alone). Compare builds by alternating runs (`ILANA_BENCH=1`) against a baseline worktree.
- **Vital provenance:** features derived from Vital's behaviour are allowed (personal use); the list of Vital files read per feature is in the history file ("Vital study and FastMath", under "Open-issue notes moved from HANDOFF.md"). Add to it there.
- **Routing CPU guide** (steps A, 16 and 17 are built): [docs/ROUTING-CPU.md](docs/ROUTING-CPU.md) holds the budgets and measurements; re-run `ilanaFxCpuBench` when touching the FX graph.

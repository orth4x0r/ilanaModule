# RC 1.0 exit criteria

Features are frozen until RC 1.0 (HANDOFF.md). RC 1.0 is reached when every box below is ticked, on one commit. RC 1.0 targets Windows and Linux; macOS builds but may need testing (ilana, 2026-12-03). Owner in brackets.

- [ ] Gates green on the RC commit: Linux `tools/verify.sh`; Windows `tools/verify.ps1`; unit tests, FX tests, `--uitest`, pluginval. Fingerprints: 0 unintended changes against the Linux baseline `tests/fingerprints-linux.csv`; Windows is covered by `tools/win-syntax-check.sh` on the changed files (there is no Windows fingerprint baseline). [agent]
- [x] Installed on ilana's PC with `build-and-install.cmd`, loads and plays in Ableton Live 12 (VST3 instrument and FX). [ilana] (2026-12-03, main 162882e then fd35a51; RC checks by computer use, pictures in `/mnt/project-files/ilanasynth/rc-checks-2026-12-03/`.)
- [x] An old Live set (saved with an earlier install) opens, sounds as before and re-saves (ilana, 2026-11-26, on the 24 Nov install: "works no problem"). Includes any set using Toy Grand or Dense Board Piano with BOARD macro or MIX routes (see the Dense Board note in HANDOFF). [ilana]
- [ ] No known HIGH bug in HANDOFF "Open issues" (fixed, or written down as accepted by ilana). [agent, ilana]
- [x] Build label visible: the short git hash and date shown in the plugin and printed by `build-and-install.cmd` (`build\build-label.txt`), so she can tell which build runs. [agent]
- [x] Presets level check: no factory preset silent, clipping or wildly quieter than its category (`ILANA_TEST_ONLY=library`, `tools/tune_presets.py`). [agent] (2026-11-27, PR #305: 23 trims.)
- [x] CPU test: 8 instances in Live playing a dense preset, MULTI-CORE on and off, no dropouts at her usual buffer size. Note the CPU % for both. [ilana, agent] (2026-12-03: 8 Modal Grand, 4-note chords, ASIO 2048: MULTI-CORE on 7-9 %, off 12-18 %.)
- [x] ~~Mac build by Leo~~ Not an RC blocker (ilana, 2026-12-03): RC 1.0 is for Windows and Linux. Leo checks the Mac build on his own; macOS support may need testing.
- [x] Listening rounds in ROADMAP.md closed or waived by ilana. [ilana] (Waived, 2026-11-27.)
- [ ] Version bump in every place (`src/PluginEditor.h` `appVersion`, `TutorialOverlay.h` `whatsNewVersion`, `CMakeLists.txt`, `installer/ilanaSynth.iss`, README badges) and a git tag. [agent]

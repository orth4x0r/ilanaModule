# Review plan: state and what's next

Updated 2026-12-04 (refreshed at the start of 1.1; the first eleven decisions are from 2026-09-30, the rest dated). Live state and open issues: [HANDOFF.md](../HANDOFF.md); what is left before RC 1.0: [RC-1.0-CHECKLIST.md](RC-1.0-CHECKLIST.md).
Review: claude.ai/artifact/LAbrHT1KnLVEiv8Yd3SjHS. Projected "potential" review
(what the synth should be once this plan ships): claude.ai/artifact/XecerytfKfBKdepvZLxKZt.

## The user's decisions (standing)
- Personal use only. Commercial work (licensing, store, installer polish) is parked and forgotten.
- Downloads of samples, wavetables, reference presets: allowed.
- Presets are made by automated pipelines only (no hired people). The user A/B-tests by ear.
- Positioning: "physical hybrid" synth.
- Old presets may change in sound, but must never break level-wise (no silent, clipping or wildly quieter presets).
- Filters: replace the old ones, improve them massively, make warps and the other spectral stuff modulatable.
  The user also suggests reusing Airwindows filters where they fit (there are good ones: e.g. Air, Baxandall,
  Capacitor, Isolator, Pop, Coils, and the uncoded Airwindows filter set).
- Everything from the review except scripting, plus SoundFont (SF2/SFZ) support.
- AI agents maintain the synth for years: keep docs short, current and machine-readable.
- 32 voices, 8 macros. Keep Grand Piano but rename it (it's "not a piano").
- The user has no host automation in sets (choice params made non-automatable).
- At most 2 agents in parallel (weekly usage). For 1.1: at most 2 roadmap steps at once (2026-12-03).
- Bug fixes may change the sound ("fix everything even if it changes the sound", 2026-11-22); each PR still needs her "go" to merge.
- Never touch her own presets (Documents\ilanaSynth Presets). Strings and modal engines stay modelled: never play back recorded audio.
- Listening rounds skipped (2026-11-27); she judges by A/B clips per PR instead.
- RC 1.0 is Windows + Linux (2026-12-03); Leo checks the Mac on his own. The RC 1.0 tag goes on 5b85d0b.
- 1.1 is the roadmap at claude.ai/artifact/DfA6s9nu2HnEfSuowm7NY1, all of it ("do alllll the roadmap", 2026-12-03). Vital preset import first; Serum 2 only if its format can be read reliably.
- Modal Engine (2026-12-03): that name; its editor is an ADVANCED switch inside the Physical card, same style, no pop-up; copies of the fitted parts may be loaded; exciter morph in 1.1; unstable settings may howl (only an output safety limit).

## Next
The old "Next, in order" list (steps 1-51) is done; its record is in [REVIEW-PLAN-HISTORY.md](REVIEW-PLAN-HISTORY.md). Live state and open issues: [HANDOFF.md](../HANDOFF.md).

RC 1.0 ([RC-1.0-CHECKLIST.md](RC-1.0-CHECKLIST.md); its file still shows the gates, HIGH-bug and version/tag boxes open): as of 2026-12-03 only the unit-test rerun on her PC and the git tag on 5b85d0b are left (main has moved on since; the tag still goes there).

1.1 roadmap, state on 2026-12-04:
- Done: V Vital preset import (#312), Serum 2 preset import (format read; branch claude/project-thread-l7zu2h), 3a mid-note SIZE sweeps (#314), the leftovers (sample browser and SoundFont loads off the window's thread, the SOURCE race: #315), Modal Engine K1-K3 (#313). K3b (knobs on the piano and guitar measurements) is in review.
- Open, in roadmap order:
  - 2: a bug round from her play list, plus the Windows self-hosted runner ([SELF-HOSTED-RUNNER.md](SELF-HOSTED-RUNNER.md); needs about 15 minutes of her time on her PC).
  - 3b: a second fitted anchor for guitar and piano. Needs reference renders from her.
  - K4 (body from a dropped WAV), K6 (fitted piano and guitar parts, ends in a blind vote), K5 + 5 (preset pack in her taste, 20-30 presets).
  - 4: strings round 2 on a close-mic reference, at most 2 rounds: round 1 done 2026-12-06 on her Spitfire Solo Strings renders (violin, viola, cello, double bass; long and pizzicato; HANDOFF.md). Round 2 (the last) done 2026-12-07 after her "we gonna need like 6 rounds more?" (my answer: one more, not 6): the note scalars and a room under the pluck (README round 17). Item 4 closed. 2026-12-07 ilana reopened it ("keep on fitting", "build the new engine parts"): round 3 = the pluck's own hall (README round 18); the cap is lifted, more rounds as she asks. Round 4: fits reported in plain dB per instant (her "lets measure in db"), `tools/db_error.py` (README round 19).
  - Serum 2 import: a stretch goal only.
- Settled by the modal engines: the old physical-modelling overhaul's Phases 2 (fits to real recordings) and 3 (real-instrument behaviour) were done as Modal Piano, Modal Guitar and Modal Bowed; the kit (K1-K6) replaces roadmap item 3c.

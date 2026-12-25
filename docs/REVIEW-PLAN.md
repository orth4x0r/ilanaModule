# Review plan: state and what's next

Updated 2026-12-25 (the first eleven decisions are from 2026-09-30, the rest dated). Live state and open issues: [HANDOFF.md](../HANDOFF.md); what is left before RC 1.0: [RC-1.0-CHECKLIST.md](RC-1.0-CHECKLIST.md).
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
Nothing is queued: RC 1.0 is tagged (v1.0.0-rc1 on 5b85d0b, 2026-12-04) and the 1.1 roadmap is built (version 1.1, installed since 2026-12-10). New work comes from ilana's asks; live state and open issues are in [HANDOFF.md](../HANDOFF.md). Records: steps 1-51 in [REVIEW-PLAN-HISTORY.md](REVIEW-PLAN-HISTORY.md), the 1.1 items in [HANDOFF-HISTORY.md](HANDOFF-HISTORY.md).

Still open from 1.1, only if she asks: the Windows self-hosted runner ([SELF-HOSTED-RUNNER.md](SELF-HOSTED-RUNNER.md), about 15 minutes of her time on her PC); more fitting rounds for the strings, pianos and guitars (measured in dB per instant, `tools/db_error.py`; no round cap since 2026-12-07).

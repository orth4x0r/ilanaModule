# dB fit (2026-12-07)

ilana: "lets measure in db", "db means in one instant". Every fit is now
reported as how many dB ours is from the reference at each instant, band by
band, not the old picture score (which ADDED four mean-dB terms: its
"7.7 floor" was about 2.4 dB per term).

- `db_error.py`  the metric (same rules as the strings thread's
  `tools/db_error.py`): onset-aligned, 1/6-octave bands 30 Hz-16 kHz, the two
  channels' power averaged, one gain offset per note taken out and reported
  apart, clamp 60 dB under the ref's peak, cells where both sides sit on the
  floor don't count. Windows: attack 0-80 ms (512-point frames), held,
  after key-up. Mean and 90th percentile.
- `sets.py`     the references: steel (Ample Guitar M, both round-robin
  takes), upright (Ableton Upright dry), grand (Spitfire, `piano test
  spitfire.wav`), their MIDI layouts and our render knobs.
- `render.py SET TAG [knobs]`, `measure.py SET TAG [--take 1] [--json]`
  (TAG `takes`: take 1 against take 2, the floor), `detail.py SET TAG lo hi
  [vel]` (signed error per band and window).
- `table.py`    reads/writes the IMPT table (versions 4-6) bit-exactly.
- `correct.py SET TABLE_IN TAG TABLE_OUT [--train-vels ..]`  measure and
  correct: every partial's, mode's and noise band's level at each table time
  moves against the band error there (noise read between the partials), each
  key's loudness against the median, the version-6 drop after key-up; aims at
  the mean of all takes; `--train-vels` leaves velocities out to check for
  overfitting; `--smooth` mixes in the neighbouring keys.
- `add_release.py`  turns a version-5 table built from per-note files into
  version 6 (measured after key-up) without the hours-long rebuild.
- Trial tables: `ILANA_MODAL_GRAND_TABLE`, `ILANA_MODAL_UPRIGHT_TABLE`,
  `ILANA_MODAL_STEEL_TABLE`.

Loop used (3-4 passes, step 0.7, smooth 0.25): render, correct, render.

Results (overall mean dB; attack / held / after key-up):
| | before | after |
|---|---|---|
| grand vs Spitfire | 2.44 (2.5/2.2/2.2) | not shipped (see below) |
| upright vs Ableton | 3.91 (3.9/2.7/5.2) | 3.43 (3.0/2.4/4.9) |
| steel vs Ample | 5.01 (3.7/2.9/8.5) | 3.98 (3.0/2.7/6.3) |
| Ample take vs take (floor) | 3.31 (2.7/3.2/4.0) | |

Held out (velocities not measured for the correction): upright 3.92 -> 3.51
(trained 3.90 -> 3.46), grand 2.49 -> 2.27 (2.41 -> 2.15), steel 4.35 ->
4.06 (4.36 -> 3.94). Steel corrected toward one take overfit it (held-out
body did not move); toward both takes' mean it scores the same on either.

Grand: 2.44 -> 2.15 was reached only by moving the recorded hammer thump
into the board modes (times 0.05-0.08 s sit inside the recorded attack and
its crossfade), which breaks the Modal Engine's ATTACK 0; with the recorded
attack left alone (correct.py now skips those times for version-4 tables)
it gives 2.40, so the grand table stays as it was.

Left: the upright's and grand's top two octaves (attack 5-6 dB): the hammer
knock is noise in only 6 wide bands (0-500, 500-1k, ... 8-16k), too coarse
for its shape (too hot at 650-830 Hz and between the partials, too low at
350-580 Hz in the same bands); needs finer noise bands in the engine. After
key-up is mostly chance (signed bias near 0): a per-instant measure has a
4-5 dB floor on noisy decays.

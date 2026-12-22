# Kit guitar refit (2026-12-09)

ilana's K6 blind vote: the kit guitar (Pluck (Nylon) + Nylon String + Guitar Box (Fitted))
"sounds wrong, bad", and she suspected the fit. She was right. The K6 fit scored the
Modal Guitar table's partials only from the table's late times. As a result:

- the pluck had no attack noise at all;
- the box had no modes above 255 Hz and barely answered below 300 Hz;
- hard notes were 5-10 dB too dark up top.

## What changed

New engine parts (src/dsp/ModalEngine.h). For every existing part they are 0, which
plays exactly as before:

- **The pluck's burst.** A pluck exciter's `noise` is a short burst of low-passed noise
  fed into the bridge, so the body knocks with it. `contactMs` sets its decay and
  `bounce` its colour.
- **brightness.** A sixth exciter value: how many octaves the pluck's corner rises from
  velocity 0.5 to 1 (part files: "brightness").

## The refit

`fit.py` is a coordinate search over these numbers:

- the burst (level, length, colour);
- velocity brightness;
- dynamics;
- the box's modes, in octave groups (level, ring);
- the string's registers (level, tilt).

The target is the Modal Guitar as the synth plays it (the vote's patches). The score is
tools/db_error.py, plain dB per instant (mean |error| + 0.3 x attack 0-0.1 s + 0.2 x the
spread of per-note levels).

How to run it:

1. Write the parts and the target renders:
   `ILANA_TEST_ONLY=k6 ILANA_K6_PARTS=$K6_WORK/p0 ILANA_K6_DUMP=$K6_WORK/base ilanaTableTest`
2. Run `K6_WORK=... python3 fit.py <rounds>`.

The numbers were written into the Nylon parts of src/dsp/ModalEngineFitted.h.

## Results

Over 13 notes x 3 velocities against Modal Guitar:

| Measure | Before | After |
|---|---|---|
| Overall error | 8.24 dB | 7.48 dB |
| Attack error | 9.90 dB | 8.79 dB |
| Level spread across notes | 7.3 dB | 3.9 dB |
| Lowest octave in the attack | -19 dB | -8 dB |

## Tried and not kept

- Matching each partial's decay or level directly: the per-instant score didn't move.
- Lower register DAMP, or darker tilt: worse.

## Round 2 (2026-12-10): the two leftovers

Round 1 left the 5 kHz octave of the sustain dead (-11 to -16 dB at 0.3-2.5 s) and soft notes
(velocity 40 and 80) about +8 dB too bright above 1.3 kHz in the first 50 ms. Round 2 searches
brightness, burst, each string register's DAMP, ring and tilt and dB, and the body groups, with
the objective

    whole + 0.3 attack + 0.3 level spread + 0.15 mean |octave bias| + 0.3 mean |soft early bias|

where an octave bias is the mean signed dB (gain-matched, 60 dB floor) of one octave in one
window (0-50 ms, 50-300 ms, 0.3-2.5 s) at one velocity. Each term was found missing the hard
way: one mean bias above 2 kHz let a loud 2.6k hide a dead 5k, and without the level spread the
low notes came out 15-20 dB louder than the high ones (the per-note error is gain-matched).

| Measure | Round 1 | Round 2 |
|---|---|---|
| Soft early bias (>1.3 kHz, 0-50 ms, vel 40/80) | +8.5 dB | +0.8 dB |
| 5 kHz octave, 0.3-2.5 s | -11 to -16 dB | -2 to +2 dB |
| Overall error | 7.48 dB | 7.56 dB |
| Attack error | 8.79 dB | 8.75 dB |
| Level spread | 3.89 dB | 4.13 dB |

Still off: the lowest octave in the attack (about -13 dB, round 1 about -9), and 2.6 kHz held
at velocity 80 (about +8 dB).

## Round 3 (2026-12-10): the lowest octave

Round 2 left the lowest octave (57-113 Hz) about -13 dB in the first 300 ms. Round 3 adds the
fundamental's and second partial's dB, the dead modes of the two lowest body groups, a term for
that octave's early bias and one for the largest |octave bias| anywhere. Lowest octave early
-13 -> +2 dB (+7 at velocity 120), overall 7.47 dB, but attack 8.86 -> 9.34 and spread 4.7.
The velocity-80 2.6 kHz "+8 dB" is mostly cells where the reference has faded to its floor
(1-5% of cells per note); weighted by cells it is about +4 dB and did not move.

The fit is gain-matched per note, so it cannot see the instrument's overall level: round 3 first
came out 8-9 dB quieter in the plugin (ilana heard it). Fixed by +9 dB on every register and the
burst level x2.82 together (string, burst and body keep their balance); the first second now
averages +0.3 dB against round 2. Check the absolute level after any refit.

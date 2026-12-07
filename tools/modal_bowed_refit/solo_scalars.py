"""Strings round 2 (2026-12-07): each note's table scalars fitted on the engine by search.

Round 1 (solo_fit.py) measured and corrected the tables' linear columns (each partial's gain, the knots,
the layers). What was left sat in the shape of the let-go, the onset and the noise: the scalars every
table row can carry (sim.TABLE_SCALARS), which the earlier rounds fitted on the Spitfire quartet and
the new viola and bass tables never had. This searches them one at a time for every note at once:
each pass moves the scalar up by a step on every note, renders, then down, and each note keeps its
best of the three; the step halves after both. Each scalar starts from the table's value, or where
the table has none from the engine's own (DEFAULTS, blended by SIZE as ModalBowed's at()).

    python3 solo_scalars.py <inst> [rounds]      (SOLO_RENDER: this fit's own renderer)

The score is look.py's on the fit seeds; the result is checked on held-out seeds afterwards.
Each note's loudness is put back (out_db) after the search, as solo_fit.py does.
"""
import copy
import math
import os
import sys

import numpy as np

import solo
import solo_fit as F

FIT_SEEDS = (0.37, 0.71)
# key: (engine's violin value, cello value, step, multiplicative, low, high)
DEFAULTS = {
    "rdrop_db": (3.092, 0.0, 3.0, False, -6.0, 30.0),       # the let-go's quick drop (dB)
    "tail_db": (22.875, 0.0, 6.0, False, 0.0, 60.0),        # the fall to the tail after it (dB)
    "rel_s": (0.30149, 1.0, 1.5, True, 0.03, 4.0),          # the bow's let-go time (s)
    "ring": (9.3783, 17.84, 1.5, True, 1.0, 80.0),          # the upper partials' loss once let go (times)
    "fade_db": (22.334, 35.79, 6.0, False, 0.0, 80.0),      # the release's fade (dB)
    "ob_db": (17.49, 15.04, 4.0, False, 0.0, 40.0),         # the onset's darkening (dB)
    "swell_s": (0.20311, 0.3544, 1.5, True, 0.02, 1.5),     # the stroke's swell (s)
    "hum_k": (0.51353, 0.33, 1.4, True, 0.1, 0.9),          # the hum's high-pass corner (x f0)
    "hiss_db": (0.0, 0.0, 4.0, False, -30.0, 20.0),         # dB on the hair's hiss
}
ORDER = ("rdrop_db", "tail_db", "fade_db", "ring", "rel_s", "ob_db", "swell_s", "hum_k", "hiss_db")


def default(key, inst):
    v, c = DEFAULTS[key][:2]
    t = min(1.0, max(0.0, math.log(solo.SIZE[inst]) / math.log(2.1)))
    return v + (c - v) * t


def moved(value, key, sign, scale):
    _, _, step, mult, lo, hi = DEFAULTS[key]
    v = value * step ** (sign * scale) if mult else value + sign * step * scale
    return float(min(hi, max(lo, v)))


def scores(inst, midis, tab):
    F.save(inst, tab)
    F.rebuild()
    takes = solo.render(inst, midis, FIT_SEEDS)
    res = solo.score(inst, takes=takes, midis=midis)
    return {m: res[m]["total"] for m in midis}, takes


def fit(inst, rounds=2):
    tab = F.load(inst)
    notes = tab["notes"]
    midis = [m for m in solo.notes(inst) if str(m) in notes]
    for key in ORDER:
        for row in notes.values():
            if key not in row:
                row[key] = round(default(key, inst), 5)
    best, _ = scores(inst, midis, tab)
    print("start %.3f" % np.mean(list(best.values())), flush=True)
    for r in range(rounds):
        scale = 0.5 ** r
        for key in ORDER:
            base = {m: notes[str(m)][key] for m in midis}
            for sign in (1, -1):
                trial = copy.deepcopy(tab)
                for m in midis:
                    trial["notes"][str(m)][key] = round(moved(base[m], key, sign, scale), 5)
                got, _ = scores(inst, midis, trial)
                for m in midis:
                    if got[m] < best[m] - 0.02:
                        best[m] = got[m]
                        notes[str(m)][key] = trial["notes"][str(m)][key]
            print("round %d %-8s %.3f (moved %d)" % (r, key, np.mean(list(best.values())),
                                                     sum(notes[str(m)][key] != base[m] for m in midis)), flush=True)
    # the notes outside the references (none today) copy their neighbour's; loudness back as before
    target = F.levels_before(inst, midis)
    F.save(inst, tab)
    F.rebuild()
    takes = solo.render(inst, midis, F.FIT_SEEDS)
    for m in midis:
        now = float(F.pmean([F.loudness(y) for y in takes[m]]))
        notes[str(m)]["out_db"] = round(float(notes[str(m)].get("out_db", 0.0) + target[m] - now), 4)
    F.save(inst, tab)
    F.rebuild()
    return tab


if __name__ == "__main__":
    fit(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 2)

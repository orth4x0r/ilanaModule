"""Spitfire Solo Strings refit (2026-12-06), the pizzicato: a table per instrument (pizz_<inst>.json,
ModalBowedNotes::pizzTables) fitted on the engine's own plucks (solo.py renders, SLAP/PIZZ on).

  python3 solo_pizz.py score <inst>        the pizzicato score as built
  python3 solo_pizz.py fit <inst> [passes]

A pluck is linear: each partial rings from its plucked amplitude with its own loss. Per note the
table holds gain_db (each partial's dB) and loss_add (1/s on its loss), fitted by measure and
correct: each partial's level just after the pluck (0.03-0.08 s, against the note's loudest) and
its decay (a line through its dB from 0.08 s while it stays within 45 dB of its start and over
the floor, to 1.2 s), Spitfire against the engine; out_db keeps each note's loudness (0-1 s) at
the engine's before the refit.

The score (pizz_dist): look.py's 1/6-octave bands against the note's level over the first 0.15 s
(floored 70 dB down): attack (0-0.25 s), decay (0.25-2.4 s), and plevel (the partials' level
profile after the pluck); total = 0.5 attack + decay + 0.5 plevel.
"""
import json
import os
import sys
import numpy as np

import solo
import look
import solo_fit as F

HERE = os.path.dirname(os.path.abspath(__file__))
SR = solo.SR
INFO = {"violin": dict(first=55, last=97), "viola": dict(first=48, last=88), "cello": dict(first=36, last=82), "bass": dict(first=24, last=55)}
SEEDS = (0.37,)   # (a pluck has no randomness)


def modes_of(midi):
    return int(max(1, min(64, 9000.0 / solo.f0(midi))))


def pizz_dist(rec, syn, f0):
    n = min(len(rec), len(syn))
    rec, syn = rec[:n], syn[:n]
    out = {}
    bands = []
    for x in (rec, syn):
        t, B = look.bandgram(x)
        B = np.maximum(B - B[:, t < 0.15].mean(), -70.0)
        bands.append((t, B))
    (t, A), (_, B) = bands
    att, dec = t < 0.25, (t >= 0.25) & (t < 2.4)
    out["attack"] = float(np.mean(np.abs(A[:, att] - B[:, att])))
    out["decay"] = float(np.mean(np.abs(A[:, dec] - B[:, dec])))
    m = int(min(64, 9000 / f0))
    la = level_profile(rec, f0, m)
    lb = level_profile(syn, f0, m)
    out["plevel"] = float(np.mean(np.abs(np.maximum(la - la.max(), -60) - np.maximum(lb - lb.max(), -60))))
    out["total"] = 0.5 * out["attack"] + out["decay"] + 0.5 * out["plevel"]
    return out


def level_profile(x, f0, n):
    t, L = F.tracks(x, f0, n)
    return F.pmean(L[:, (t > 0.03) & (t < 0.08)], 1)


TERMS = ("attack", "decay", "plevel", "total")


def score(inst, takes=None, midis=None):
    midis = midis or solo.notes(inst, "pizz")
    takes = takes or solo.render(inst, midis, SEEDS, "pizz")
    return {m: pizz_dist(solo.ref(inst, m, "pizz"), takes[m][0], solo.f0(m)) for m in midis}


def summary(res):
    return {k: float(np.mean([r[k] for r in res.values()])) for k in TERMS}


def decay_slopes(t, L, start, top):
    """Each partial's decay (dB a second): a line through its level from 0.08 s while within 45 dB of its start,
    over top - 80 and before 1.2 s; nan where under 0.1 s of it is left."""
    out = np.full(L.shape[0], np.nan)
    for i in range(L.shape[0]):
        ok = (t >= 0.08) & (t <= 1.2) & (L[i] > start[i] - 45.0) & (L[i] > top - 80.0)
        idx = np.flatnonzero(ok)
        if len(idx) < 2:
            continue
        # (the first run from 0.08 s on)
        run = idx[: np.argmax(np.diff(np.r_[idx, idx[-1] + 2]) > 1) + 1]
        if t[run[-1]] - t[run[0]] < 0.1:
            continue
        out[i] = np.polyfit(t[run], L[i, run], 1)[0]
    return out


def measure(x, midi):
    f0 = solo.f0(midi)
    n = modes_of(midi)
    t, L = F.tracks(x, f0, n)
    start = F.pmean(L[:, (t > 0.03) & (t < 0.08)], 1)
    return dict(start=start, slope=decay_slopes(t, L, start, start.max()), loud=loudness(x))


def loudness(y):
    return 10 * np.log10(np.mean(y[: SR] ** 2) + 1e-30)


def update_row(row, midi, R, E, step=0.8):
    n = modes_of(midi)
    lr = np.maximum(R["start"] - R["start"].max(), -75.0)
    le = np.maximum(E["start"] - E["start"].max(), -75.0)
    d = lr - le
    pw = 10 ** (lr / 10)
    d -= np.sum(pw * d) / np.sum(pw)
    g = np.zeros(64)
    g[:len(row.get("gain_db", []))] = row.get("gain_db", [])
    g[:n] = np.clip(g[:n] + step * d, -60.0, 40.0)
    la = np.zeros(64)
    la[:len(row.get("loss_add", []))] = row.get("loss_add", [])
    if "loss_add" not in row:
        # (first pass: straight to Spitfire's decay against the engine's own loss at the card's defaults, DECAY 0.75 and
        # DAMP 0.35: 0.8 + 3e-5 hz^2 a second; a partial without a measured decay takes its neighbours', in log)
        hz = F.mode_hz(solo.f0(midi), n)
        sigma = 0.8 + 3.0e-5 * hz * hz
        ok = ~np.isnan(R["slope"]) & (lr > -50) & (R["slope"] < -1.0)
        if ok.any():
            want = np.exp(np.interp(np.arange(n), np.flatnonzero(ok), np.log(-R["slope"][ok] / 8.686)))
            la[:n] = np.clip(np.maximum(want, 0.3) - sigma, -sigma + 0.3, 300.0)
    else:
        ok = ~np.isnan(R["slope"]) & ~np.isnan(E["slope"]) & (lr > -50)
        ds = np.where(ok, (E["slope"] - R["slope"]) / 8.686, 0.0)   # (1/s: a faster fall in Spitfire adds loss)
        sigma_e = np.where(ok, -E["slope"] / 8.686, 1.0)
        new = la[:n] + step * ds
        la[:n] = np.clip(new, np.minimum(la[:n], la[:n] - sigma_e + 0.3), 300.0)
    row["gain_db"] = [round(float(v), 4) for v in np.trim_zeros(g, "b")] or [0.0]
    row["loss_add"] = [round(float(v), 4) for v in np.trim_zeros(la, "b")] or [0.0]
    row.setdefault("out_db", 0.0)


def levels_before(inst, midis):
    path = os.path.join(os.environ.get("WORK", "/home/user/work"), "pizz-levels-before.json")
    lv = json.load(open(path)) if os.path.exists(path) else {}
    if inst not in lv:
        takes = solo.render(inst, midis, SEEDS, "pizz", binary=os.environ.get("SOLO_RENDER_BASE", "/home/user/work/solo_render_base"))
        lv[inst] = {str(m): loudness(takes[m][0]) for m in midis}
        json.dump(lv, open(path, "w"), indent=1)
    return {int(k): v for k, v in lv[inst].items()}


def fit(inst, passes=4):
    info = INFO[inst]
    midis = [m for m in range(info["first"], info["last"] + 1) if solo.ref_path(inst, m, "pizz") is not None]
    target = levels_before(inst, midis)
    refs = {m: measure(solo.ref(inst, m, "pizz"), m) for m in midis}
    path = os.path.join(HERE, "pizz_%s.json" % inst)
    tab = dict(_doc="", size=solo.SIZE[inst], first=info["first"], last=info["last"], hold_below=True, fade_above=4, notes={})
    for p in range(passes + 1):
        if tab["notes"]:
            F.dump(tab, path)
            F.rebuild()
        takes = solo.render(inst, midis, SEEDS, "pizz")
        print("pass %d %s" % (p, " ".join("%s %.3f" % kv for kv in summary(score(inst, takes, midis)).items())), flush=True)
        if p == passes:
            break
        for m in midis:
            update_row(tab["notes"].setdefault(str(m), {}), m, refs[m], measure(takes[m][0], m))
        for m in range(info["first"], info["last"] + 1):
            if m not in midis:
                tab["notes"][str(m)] = json.loads(json.dumps(tab["notes"][str(min(midis, key=lambda h: abs(h - m)))]))
        tab["notes"] = {str(m): tab["notes"][str(m)] for m in range(info["first"], info["last"] + 1)}
        F.dump(tab, path)
        F.rebuild()
        takes = solo.render(inst, midis, SEEDS, "pizz")
        for m in midis:
            row = tab["notes"][str(m)]
            row["out_db"] = round(float(row.get("out_db", 0.0) + target[m] - loudness(takes[m][0])), 4)
    return tab


ROOM_GRID = (-60.0, -30.0, -24.0, -18.0, -14.0, -10.0, -6.0)


def fit_room(inst):
    """(2026-12-07, round 2) Each note's room under the pluck (room_db, dB against the bowed note's return; -60
    dry): every note tries each of ROOM_GRID, then 2 dB either side of its best, and keeps its best; the loudness
    (out_db) back to before after."""
    path = os.path.join(HERE, "pizz_%s.json" % inst)
    tab = json.load(open(path))
    midis = [m for m in solo.notes(inst, "pizz") if str(m) in tab["notes"]]
    best = {m: (1e9, -60.0) for m in midis}

    def trial(values):
        for m in midis:
            tab["notes"][str(m)]["room_db"] = float(values[m])
        F.dump(tab, path)
        F.rebuild()
        res = score(inst, solo.render(inst, midis, SEEDS, "pizz"), midis)
        for m in midis:
            if res[m]["total"] < best[m][0] - 0.02:
                best[m] = (res[m]["total"], float(values[m]))

    for v in ROOM_GRID:
        trial({m: v for m in midis})
        print("room %+.0f: %.3f" % (v, np.mean([b[0] for b in best.values()])), flush=True)
    for d in (2.0, -2.0):
        trial({m: max(-60.0, best[m][1] + d) if best[m][1] > -59.0 else -60.0 for m in midis})
        print("room %+.0f around: %.3f" % (d, np.mean([b[0] for b in best.values()])), flush=True)
    for m in midis:
        tab["notes"][str(m)]["room_db"] = best[m][1]
    target = levels_before(inst, midis)
    F.dump(tab, path)
    F.rebuild()
    takes = solo.render(inst, midis, SEEDS, "pizz")
    for m in midis:
        row = tab["notes"][str(m)]
        row["out_db"] = round(float(row.get("out_db", 0.0) + target[m] - loudness(takes[m][0])), 4)
    F.dump(tab, path)
    F.rebuild()
    print("final %s" % " ".join("%s %.3f" % kv for kv in summary(score(inst, None, midis)).items()), flush=True)
    return tab


# (2026-12-07, round 3) the room's decays under the pluck too: key: (start, step, multiplicative, low, high)
ROOM_KEYS = {"room_db": (-14.0, 3.0, False, -60.0, 6.0), "room_low": (0.6, 1.4, True, 0.1, 3.0), "room_high": (0.25, 1.4, True, 0.05, 3.0)}


def fit_room2(inst, rounds=2):
    """Each note's room_db, room_low and room_high (factors on the room's low and high decay rates) searched as
    solo_scalars.py does: one at a time for every note at once, a step up, a step down, each note keeps its best,
    the step halved for the next round. The loudness (out_db) back to before after."""
    path = os.path.join(HERE, "pizz_%s.json" % inst)
    tab = json.load(open(path))
    notes = tab["notes"]
    midis = [m for m in solo.notes(inst, "pizz") if str(m) in notes]
    for row in notes.values():
        for k, (start, *_rest) in ROOM_KEYS.items():
            if k not in row or (k == "room_db" and row[k] <= -59.0):
                row[k] = start

    def run():
        F.dump(tab, path)
        F.rebuild()
        res = score(inst, solo.render(inst, midis, SEEDS, "pizz"), midis)
        return {m: res[m]["total"] for m in midis}

    best = run()
    print("start %.3f" % np.mean(list(best.values())), flush=True)
    for r in range(rounds):
        scale = 0.5 ** r
        for k, (_, step, mult, lo, hi) in ROOM_KEYS.items():
            base = {m: notes[str(m)][k] for m in midis}
            for sign in (1, -1):
                for m in midis:
                    v = base[m] * step ** (sign * scale) if mult else base[m] + sign * step * scale
                    notes[str(m)][k] = round(float(min(hi, max(lo, v))), 5)
                got = run()
                for m in midis:
                    if got[m] < best[m] - 0.02:
                        best[m] = got[m]
                        base[m] = notes[str(m)][k]
            for m in midis:
                notes[str(m)][k] = base[m]
            print("round %d %-9s %.3f" % (r, k, np.mean(list(best.values()))), flush=True)
    target = levels_before(inst, midis)
    F.dump(tab, path)
    F.rebuild()
    takes = solo.render(inst, midis, SEEDS, "pizz")
    for m in midis:
        row = notes[str(m)]
        row["out_db"] = round(float(row.get("out_db", 0.0) + target[m] - loudness(takes[m][0])), 4)
    F.dump(tab, path)
    F.rebuild()
    print("final %s" % " ".join("%s %.3f" % kv for kv in summary(score(inst, None, midis)).items()), flush=True)
    return tab


def refine(inst, passes=3):
    """(2026-12-07, round 3) More passes of update_row on the table as it is (the room on now), each note keeping a
    pass only where its score improves; the loudness (out_db) back to before after each."""
    path = os.path.join(HERE, "pizz_%s.json" % inst)
    tab = json.load(open(path))
    midis = [m for m in solo.notes(inst, "pizz") if str(m) in tab["notes"]]
    refs = {m: measure(solo.ref(inst, m, "pizz"), m) for m in midis}
    target = levels_before(inst, midis)
    takes = solo.render(inst, midis, SEEDS, "pizz")
    res = score(inst, takes, midis)
    best = {m: res[m]["total"] for m in midis}
    print("start %.3f" % np.mean(list(best.values())), flush=True)
    for p in range(passes):
        old = json.loads(json.dumps(tab["notes"]))
        for m in midis:
            update_row(tab["notes"][str(m)], m, refs[m], measure(takes[m][0], m))
        F.dump(tab, path)
        F.rebuild()
        takes = solo.render(inst, midis, SEEDS, "pizz")
        for m in midis:
            row = tab["notes"][str(m)]
            row["out_db"] = round(float(row.get("out_db", 0.0) + target[m] - loudness(takes[m][0])), 4)
        F.dump(tab, path)
        F.rebuild()
        takes = solo.render(inst, midis, SEEDS, "pizz")
        res = score(inst, takes, midis)
        for m in midis:
            if res[m]["total"] < best[m]:
                best[m] = res[m]["total"]
            else:
                tab["notes"][str(m)] = old[str(m)]
        F.dump(tab, path)
        F.rebuild()
        takes = solo.render(inst, midis, SEEDS, "pizz")
        print("pass %d %.3f" % (p, np.mean(list(best.values()))), flush=True)
    return tab


if __name__ == "__main__":
    if sys.argv[1] == "score":
        res = score(sys.argv[2])
        for m, r in res.items():
            print(m, " ".join("%s %.2f" % (k, r[k]) for k in TERMS))
        print("MEAN", " ".join("%s %.3f" % kv for kv in summary(res).items()))
    elif sys.argv[1] == "refine":
        refine(sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 3)
    elif sys.argv[1] == "room2":
        fit_room2(sys.argv[2])
    elif sys.argv[1] == "room":
        fit_room(sys.argv[2])
    elif sys.argv[1] == "fit":
        fit(sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 4)

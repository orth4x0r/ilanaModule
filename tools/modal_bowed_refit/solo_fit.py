"""Spitfire Solo Strings refit (2026-12-06), the bowed notes: each instrument's per-note table
fitted on the engine's own renders (solo.py), measure and correct, a few passes.

  python3 solo_fit.py <inst> [passes] [--init]

Every column it fits is linear in the output (the bow never sees them: a frozen bow by
construction), so each pass measures the engine against Spitfire and moves the column by the
difference, then rewrites ModalBowedNotes.h and rebuilds the renderer:
- gain_db: each partial's held level (1.0 to 2.8 s, power mean over the takes) against the
  recording's, relative to the note's own loudest (both floored 75 dB under it).
- the knots by octave column (kv_* / the cello's kn_*: 110 Hz x 2 ^ k, each partial's weight a
  triangle over an octave in log frequency, by its held power): onset (to 0.6 s, against the held
  level), held (su_t to 2.8 s, mean 0; the later knots copy the last held one) and release (to
  0.6 s after the let-go, against the level at it).
- the residual layers' band levels (rs0 held 1.2-2.8 s, rs1 onset 0.03-0.25 s, rs2 release): the
  noise between the partials (bins clear of every partial, a long STFT so a low note has some) as
  band energy against the note's held power, put in by power (each layer's own envelope).
- vib_ct: the vibrato's depth (the loudest of the first four partials' frequency, 3-10 Hz) by ratio.
- out_db last: each note's loudness (1.0-2.8 s) back to the engine's before the refit (LEVELS),
  as every refit since round 13 (the picture score is blind to level).
--init builds the table from nothing (viola, bass): rows of zeros, the layers from the first
measure; an existing table (violin, cello) is extended to the instrument's range by copying its
nearest row.
"""
import copy
import json
import os
import subprocess
import sys
import numpy as np
from scipy.signal import stft, butter, sosfiltfilt

import solo
import look

HERE = os.path.dirname(os.path.abspath(__file__))
SR = solo.SR
HELD = solo.HELD
LEVELS = os.path.join(os.environ.get("WORK", "/home/user/work"), "levels-before.json")
BUILD = os.environ.get("SOLO_BUILD", "/home/user/work/build.sh")
FIT_SEEDS = (0.37, 0.71, 0.13)
KN_ON_T = (0.0, 0.05, 0.1, 0.2, 0.35, 0.6)
KN_RL_T = (0.05, 0.15, 0.3, 0.45, 0.6)
SU_T = (1.0, 1.3, 1.6, 1.9, 2.2, 2.5, 2.8, 3.1, 3.4, 3.7)
_fs = np.fft.rfftfreq(2048, 1.0 / SR)
RS_EDGES = [(a, b) for a, b in zip(look.EDGES, look.EDGES[1:]) if ((_fs >= a) & (_fs < b)).any()]
INFO = {"violin": dict(first=55, last=97, hold_below=False, fade_above=0),
        "viola": dict(first=48, last=88, hold_below=True, fade_above=4),
        "cello": dict(first=36, last=82, hold_below=True, fade_above=4),
        "bass": dict(first=24, last=54, hold_below=True, fade_above=4)}
ENV = dict(rs0_att=0.25, rs0_tau=0.0, rs1_att=0.005, rs1_tau=0.25, rs2_rs=0.15, rs2_fade=40.0)


def modes_of(midi):
    return int(max(1, min(64, 12000.0 / solo.f0(midi))))


def mode_hz(f0, n):
    h = np.arange(1, n + 1)
    return h * f0 * np.sqrt(1.0 + 1.0e-5 * h * h)


def tracks(x, f0, n):
    """Each partial's level (dB power) over time: (t, L[n, frames])."""
    N = int(min(8192, max(1024, 2 ** np.ceil(np.log2(3.0 * SR / f0)))))
    f, t, Z = stft(x, SR, nperseg=N, noverlap=N - 240)
    P = np.abs(Z) ** 2
    L = np.full((n, len(t)), -200.0)
    for i, fh in enumerate(mode_hz(f0, n)):
        k = (f > fh - 0.45 * f0) & (f < fh + 0.45 * f0)
        if fh < SR * 0.45 and k.any():
            L[i] = 10 * np.log10(P[k].max(0) + 1e-20)
    return t, L


def pmean(L, axis=None):
    return 10 * np.log10(np.mean(10 ** (np.asarray(L) / 10), axis=axis) + 1e-30)


def residual(x, f0, windows):
    """The noise between the partials: band energy (look.py's bands, N-independent) per window."""
    N = int(min(16384, max(2048, 2 ** np.ceil(np.log2(8.0 * SR / f0)))))
    f, t, Z = stft(x, SR, nperseg=N, noverlap=N * 3 // 4)
    P = np.abs(Z) ** 2
    hz = mode_hz(f0, int(20000 / f0) + 2)
    gap = 0.25 * f0 + 2.0 * SR / N
    clear = np.ones(len(f), bool)
    for fh in hz:
        clear &= np.abs(f - fh) > gap
    out = []
    for a, b in windows:
        fr = (t > a) & (t < b)
        if not fr.any():
            fr = np.argmin(np.abs(t - 0.5 * (a + b))) == np.arange(len(t))
        row = np.full(len(RS_EDGES), np.nan)
        for j, (lo, hi) in enumerate(RS_EDGES):
            band = (f >= lo) & (f < hi)
            use = band & clear
            if use.any():
                row[j] = P[use][:, fr].mean() * band.sum()
        # (a band with no clear bin: its neighbours', in dB)
        ok = ~np.isnan(row)
        if ok.any():
            row[~ok] = 10 ** np.interp(np.flatnonzero(~ok), np.flatnonzero(ok), np.log10(row[ok]))
        else:
            row[:] = 1e-20
        out.append(row)
    return np.array(out)


def vibrato(x, f0):
    """Vibrato depth in cents: sqrt 2 x the 3-10 Hz spread of each partial's frequency (1.0-2.8 s), the median
    over partials 1-6 within 20 dB of the loudest of them (one partial alone can be pulled: the engine's
    fundamental read 37 cents with its vibrato at 3)."""
    f, t, Z = stft(x, SR, nperseg=4096, noverlap=4096 - 240)
    P = np.abs(Z) ** 2
    keep = (t > 1.0) & (t < HELD - 0.2)
    dt = t[1] - t[0]
    sos = butter(2, [3, 10], "bandpass", fs=1 / dt, output="sos")
    found = []
    for h in range(1, 7):
        fh = h * f0
        k = np.flatnonzero((f > fh - 0.4 * f0) & (f < fh + 0.4 * f0))
        if len(k) < 3 or fh > 8000:
            continue
        Pk = P[k][:, keep]
        i = np.clip(Pk.argmax(0), 1, len(k) - 2)
        cols = np.arange(Pk.shape[1])
        a, b, c = [np.log(Pk[i + d, cols] + 1e-30) for d in (-1, 0, 1)]
        den = a - 2 * b + c
        delta = 0.5 * (a - c) / np.where(np.abs(den) > 1e-12, den, -1e-12)
        fr = f[k][i] + np.clip(delta, -1, 1) * (f[1] - f[0])
        cents = 1200 * np.log2(np.maximum(fr, 1.0) / fh)
        found.append((10 * np.log10(Pk.max(0).mean() + 1e-30), float(np.sqrt(2) * sosfiltfilt(sos, cents).std())))
    if not found:
        return 0.0
    top = max(l for l, _ in found)
    return float(np.median([d for l, d in found if l > top - 20]))


def loudness(y):
    return 10 * np.log10(np.mean(y[int(1.0 * SR):int((HELD - 0.2) * SR)] ** 2) + 1e-30)


def octave_weights(hz, power):
    """[8, n] weights of each partial on each octave column (triangle in log2 f), by its power."""
    c = 110.0 * 2.0 ** np.arange(8)
    w = np.maximum(0.0, 1.0 - np.abs(np.log2(hz[None, :] / c[:, None])))
    # (past the end columns a partial counts on the end one, as the engine holds them)
    w[0] = np.where(hz < c[0], 1.0, w[0])
    w[7] = np.where(hz > c[7], 1.0, w[7])
    return w * power[None, :]


def measure(x, midi):
    f0 = solo.f0(midi)
    n = modes_of(midi)
    t, L = tracks(x, f0, n)
    sus = (t > 1.0) & (t < HELD - 0.2)
    m = dict(t=t, L=L, held=pmean(L[:, sus], 1))
    m["res"] = residual(x, f0, [(1.2, HELD - 0.2), (0.03, 0.25), (HELD + 0.05, HELD + 0.5)])
    m["power"] = np.mean(x[int(1.2 * SR):int((HELD - 0.2) * SR)] ** 2) + 1e-30
    m["vib"] = vibrato(x, f0)
    return m


def at(m, when, width=0.03):
    """Each partial's level (dB) around a time."""
    k = np.abs(m["t"] - when) <= width
    if not k.any():
        k = np.argmin(np.abs(m["t"] - when)) == np.arange(len(m["t"]))
    return pmean(m["L"][:, k], 1)


def mean_take(ms):
    """The takes' measures averaged (levels by power)."""
    out = dict(t=ms[0]["t"])
    out["L"] = pmean(np.array([m["L"] for m in ms]), 0)
    out["held"] = pmean(np.array([m["held"] for m in ms]), 0)
    out["res"] = np.mean([m["res"] for m in ms], 0)
    out["power"] = np.mean([m["power"] for m in ms])
    out["vib"] = float(np.mean([m["vib"] for m in ms]))
    return out


def env_power(layer, t0, t1, held=HELD):
    """Mean square of a layer's envelope over a window (the table's default envelope)."""
    t = np.linspace(t0, t1, 200)
    if layer == 0:
        e = 1 - np.exp(-t / ENV["rs0_att"])
    elif layer == 1:
        e = (1 - np.exp(-t / ENV["rs1_att"])) * np.exp(-t / ENV["rs1_tau"])
    else:
        r = t - held
        e = np.clip(r / ENV["rs2_rs"], 0, 1) * 10 ** (-ENV["rs2_fade"] * np.maximum(r - ENV["rs2_rs"], 0) / 20)
    return float(np.mean(e ** 2))


LAYER_WINDOWS = [(1.2, HELD - 0.2), (0.03, 0.25), (HELD + 0.05, HELD + 0.5)]
LAYER_ENV = [env_power(l, a, b) for l, (a, b) in enumerate(LAYER_WINDOWS)]


def update_row(row, midi, R, E, kn, init=False, step=0.8):
    """Move one row's columns by Spitfire (R) against the engine (E), both mean_take()s."""
    f0 = solo.f0(midi)
    n = modes_of(midi)
    hz = mode_hz(f0, n)
    top_r, top_e = R["held"].max(), E["held"].max()
    lr = np.maximum(R["held"] - top_r, -75.0)
    le = np.maximum(E["held"] - top_e, -75.0)
    d = lr - le
    pw = 10 ** (lr / 10)
    d -= np.sum(pw * d) / np.sum(pw)     # (the loudness is out_db's)
    g = np.zeros(64)
    old = np.asarray(row.get("gain_db", []), float)
    g[:len(old)] = old
    g[:n] = np.clip(g[:n] + step * d, -60.0, 40.0)
    row["gain_db"] = [round(float(v), 4) for v in np.trim_zeros(g, "b")] or [0.0]
    # (the knots: each partial's level over time against its own held level, by octave column)
    w = octave_weights(hz, pw * (lr > -40))
    def column(delta):
        s = w.sum(1)
        return np.where(s > 0, (w * delta[None, :]).sum(1) / np.maximum(s, 1e-30), 0.0)
    floor = lambda L, top: np.maximum(L, top - 70.0)
    on = np.array([column((floor(at(R, max(tk, 0.012)), top_r) - R["held"]) - (floor(at(E, max(tk, 0.012)), top_e) - E["held"]))
                   for tk in KN_ON_T]).T          # [8][6]
    r0, e0 = at(R, HELD - 0.05), at(E, HELD - 0.05)
    floor = lambda L, top: np.maximum(L, top - 90.0)
    rl = np.array([column((floor(at(R, HELD + tk), top_r) - floor(r0, top_r)) - (floor(at(E, HELD + tk), top_e) - floor(e0, top_e)))
                   for tk in KN_RL_T]).T          # [8][5]
    su = np.array([column((at(R, tk, 0.1) - R["held"]) - (at(E, tk, 0.1) - E["held"])) if tk <= HELD - 0.2 else np.full(8, np.nan)
                   for tk in SU_T]).T             # [8][10]
    for j in range(len(SU_T)):
        if np.isnan(su[0, j]):
            su[:, j] = su[:, j - 1]
    def put(key, delta, lo, hi, shape):
        cur = np.zeros(shape)
        if key in row:
            for i, v in enumerate(row[key]):
                cur[i, :len(v)] = v
        new = np.clip(cur + step * delta, lo, hi)
        row[key] = [[round(float(v), 4) for v in r] for r in new]
        return new
    put(kn + "_on", on, -50.0, 30.0, (8, 6))
    put(kn + "_rl", rl, -60.0, 30.0, (8, 5))
    su_new = put("kv_su", su, -30.0, 30.0, (8, 10))
    keep = np.array(SU_T) <= HELD - 0.2
    su_new -= su_new[:, keep].mean(1, keepdims=True)
    su_new[:, ~keep] = su_new[:, np.flatnonzero(keep)[-1]][:, None]
    row["kv_su"] = [[round(float(v), 4) for v in r] for r in su_new]
    for key, shape in (("rk_on", (3, 6)), ("rk_rl", (3, 5)), ("rk_su", (3, 10))):
        row.setdefault(key, [[0.0] * shape[1] for _ in range(3)])
    # (the layers, by power: the target band energy against the note's held power, in the engine's units)
    out_scale = 10 ** (row.get("out_db", 0.0) / 10)
    for l in range(3):
        target = R["res"][l] / R["power"] * E["power"]
        have = E["res"][l]
        key = "rs%d_db" % l
        cur = 10 ** (np.asarray(row[key], float) / 10) if key in row else np.zeros(len(RS_EDGES))
        add = (target - have) / (LAYER_ENV[l] * out_scale)
        new = cur + step * add
        new = np.maximum(new, cur * 0.05) if key in row else np.maximum(new, 1e-20)
        new = np.minimum(new, np.maximum(cur * 20.0, target / (LAYER_ENV[l] * out_scale)))
        row[key] = [round(float(v), 4) for v in 10 * np.log10(np.maximum(new, 1e-20))]
    # (the vibrato's depth by ratio)
    ratio = (R["vib"] / E["vib"]) ** step if E["vib"] > 0.5 and R["vib"] > 0.0 else 1.0
    row["vib_ct"] = round(float(np.clip(row.get("vib_ct", 14.65) * ratio, 2.0, 60.0)), 4)
    row.setdefault("out_db", 0.0)


def load(inst):
    path = os.path.join(HERE, "notes_%s.json" % inst)
    return json.load(open(path)) if os.path.exists(path) else None


def dump(obj, path):
    """(atomic: fits of other instruments may read it meanwhile)"""
    with open(path + ".tmp%d" % os.getpid(), "w") as f:
        json.dump(obj, f)
    os.replace(path + ".tmp%d" % os.getpid(), path)


def save(inst, tab):
    dump(tab, os.path.join(HERE, "notes_%s.json" % inst))


def rebuild():
    """The header from every table, then this fit's own renderer (SOLO_RENDER). (Under a lock: fits of other
    instruments at once share the header.)"""
    import fcntl
    with open("/tmp/modal_bowed_rebuild.lock", "w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        subprocess.run([sys.executable, os.path.join(HERE, "write_engine.py"), "--notes"], check=True, stdout=subprocess.DEVNULL)
        subprocess.run([BUILD, solo.SOLO_RENDER], check=True)


def levels_before(inst, midis):
    """Each note's loudness on the engine before the refit (rendered once, kept in LEVELS)."""
    lv = json.load(open(LEVELS)) if os.path.exists(LEVELS) else {}
    if inst not in lv:
        takes = solo.render(inst, midis, FIT_SEEDS, binary=os.environ.get("SOLO_RENDER_BASE", "/home/user/work/solo_render_base"))
        lv[inst] = {str(m): float(pmean([loudness(y) for y in takes[m]])) for m in midis}
        json.dump(lv, open(LEVELS, "w"), indent=1)
    return {int(k): v for k, v in lv[inst].items()}


def fit(inst, passes=3, init=False):
    info = INFO[inst]
    midis = [m for m in range(info["first"], info["last"] + 1) if solo.ref_path(inst, m) is not None]
    target = levels_before(inst, midis)
    refs = {m: mean_take([measure(solo.ref(inst, m), m)]) for m in midis}
    tab = load(inst)
    if tab is None or init:
        tab = dict(_doc="", size=solo.SIZE[inst], notes={})
    tab.update(first=info["first"], last=info["last"], hold_below=info["hold_below"], fade_above=info["fade_above"])
    have = sorted(int(k) for k in tab["notes"])
    kn = "kn" if have and "kn_on" in tab["notes"][str(have[0])] else "kv"
    if have:
        for m in range(info["first"], info["last"] + 1):
            if str(m) not in tab["notes"]:
                tab["notes"][str(m)] = copy.deepcopy(tab["notes"][str(min(have, key=lambda h: abs(h - m)))])
        tab["notes"] = {str(m): tab["notes"][str(m)] for m in range(info["first"], info["last"] + 1)}
    for p in range(passes + 1):
        if tab["notes"]:
            save(inst, tab)
            rebuild()
        takes = solo.render(inst, midis, FIT_SEEDS)
        res = solo.score(inst, takes=takes, midis=midis)
        print("pass %d %s" % (p, " ".join("%s %.3f" % kv for kv in solo.summary(res).items())), flush=True)
        if p == passes:
            break
        for m in midis:
            E = mean_take([measure(y, m) for y in takes[m]])
            row = tab["notes"].setdefault(str(m), {})
            update_row(row, m, refs[m], E, kn)
        # (missing notes in the range copy their nearest fitted neighbour)
        for m in range(info["first"], info["last"] + 1):
            if str(m) not in tab["notes"] or m not in midis:
                tab["notes"][str(m)] = copy.deepcopy(tab["notes"][str(min(midis, key=lambda h: abs(h - m)))])
        tab["notes"] = {str(m): tab["notes"][str(m)] for m in range(info["first"], info["last"] + 1)}
        # (the loudness back to before: one more render with the new columns)
        save(inst, tab)
        rebuild()
        takes = solo.render(inst, midis, FIT_SEEDS)
        for m in midis:
            now = float(pmean([loudness(y) for y in takes[m]]))
            row = tab["notes"][str(m)]
            row["out_db"] = round(float(row.get("out_db", 0.0) + target[m] - now), 4)
    return tab


if __name__ == "__main__":
    inst = sys.argv[1]
    passes = int(sys.argv[2]) if len(sys.argv) > 2 and not sys.argv[2].startswith("-") else 3
    fit(inst, passes, "--init" in sys.argv)

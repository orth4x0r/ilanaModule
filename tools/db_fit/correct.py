"""Measure and correct: render a set with a table, measure ours minus the
reference in 1/6-octave bands at every table time (and after key-up at the
release times), and move the table's levels against it.

    correct.py SET TABLE_IN RENDER_TAG TABLE_OUT [--train-vels 25,75,127]
               [--step 0.7] [--smooth 0.25]

  - every partial's and body mode's level at table time t moves by -step x
    the error of the band holding its frequency at t; noise bands by their
    bands' mean; only times while the key is down;
  - each entry's loudness against the set's median gain (a key or velocity
    too quiet or loud) is corrected the same way;
  - (version 6) the drop after key-up per release band and time, from the
    error after key-up (a note's mean over its velocities);
  - --train-vels: only those velocities are measured; the others take their
    note's correction interpolated over velocity, so they can be scored as
    held out;
  - --smooth s: each note's correction is (1 - 2s) its own + s each
    neighbour's (same velocity), so one odd recording can't drag a key off.
Corrections are clamped to +-12 dB per pass."""
import argparse, os, sys
import numpy as np, soundfile as sf
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import db_error as D
import table as T
from sets import SETS, order, ref_note

CLAMP = 12.0


def band_errors(ref, syn, sr, times, keyup, rtimes):
    """Signed (ours - ref) error per band at each time; per band centres."""
    syn, a = D.align(ref, syn, sr)
    ref, syn = ref[a:], syn[a:]
    E = D.edges(min(16000.0, sr * 0.45))
    k = sr / 48000
    tB, RB = D.bands(ref, sr, int(2048 * k), int(512 * k), E); cB = D.bands.centres
    _, SB = D.bands(syn, sr, int(2048 * k), int(512 * k), E)
    tB = tB  # frame centres (stft with boundary=None: t is the centre)
    top = RB.max(); fl = top - D.CLAMP
    gain = float(np.median((SB - RB)[RB > top - D.GAIN_WIN]))
    na, ha = int(512 * k), int(128 * k)
    tA, RA = D.bands(ref[: int(0.12 * sr) + na], sr, na, ha, E); cA = D.bands.centres
    _, SA = D.bands(syn[: int(0.12 * sr) + na], sr, na, ha, E)

    def at(t, R, S, tt, c, width):
        m = np.abs(tt - t) <= width
        if not m.any():
            return None
        Sm, Rm = S[:, m] - gain, R[:, m]
        live = (Sm > fl) | (Rm > fl)
        d = np.where(live, np.maximum(Sm, fl) - np.maximum(Rm, fl), np.nan)
        with np.errstate(all="ignore"):
            e = np.nanmean(d, 1)
        return np.interp(np.log(cB), np.log(c), np.nan_to_num(e))

    rows = []
    for t in times:
        if t >= keyup - 0.05:
            rows.append(None)
        elif t < 0.05:
            rows.append(at(t, RA, SA, tA, cA, 0.004))
        else:
            rows.append(at(t, RB, SB, tB, cB, max(0.011, 0.15 * t)))
    rel = [at(keyup + rt, RB, SB, tB, cB, max(0.011, 0.15 * rt)) for rt in rtimes] if rtimes is not None else None
    return gain, cB, rows, rel


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("set"); ap.add_argument("tin"); ap.add_argument("tag"); ap.add_argument("tout")
    ap.add_argument("--train-vels", default="")
    ap.add_argument("--step", type=float, default=0.7)
    ap.add_argument("--smooth", type=float, default=0.25)
    ap.add_argument("--no-gain", action="store_true")
    a = ap.parse_args()
    s = SETS[a.set]; sr = s["sr"]
    tab = T.load(a.tin)
    times = tab["times"]; rtimes = tab.get("rtimes")
    train = set(int(v) for v in a.train_vels.split(",") if v)
    syn_all = sf.read("out/%s-%s.wav" % (a.set, a.tag), dtype="float32")[0]
    meas = {}
    for n, v, st in order(a.set):
        if train and v not in train:
            continue
        # every take of the note (round robin): the correction aims at their
        # mean, not at one take's chance details
        i = int(st * sr)
        got = []
        for take in range(len(s["dirs"]) if s.get("dirs") else 1):
            ref = ref_note(a.set, n, v, st, take)
            if ref is not None:
                got.append(band_errors(ref, syn_all[i:i + len(ref)], sr, times, s["hold"], rtimes))
        if not got:
            continue
        mean = lambda xs: None if xs[0] is None else np.nanmean(np.array(xs, dtype=float), 0)
        meas[(n, v)] = (float(np.mean([g[0] for g in got])), got[0][1],
                        [None if got[0][2][k] is None else mean([g[2][k] for g in got]) for k in range(len(times))],
                        None if got[0][3] is None else [mean([g[3][k] for g in got]) for k in range(len(got[0][3]))])
    cB = next(iter(meas.values()))[1]
    gmed = float(np.median([m[0] for m in meas.values()]))
    nb = len(cB)

    def grid(m):
        """[times x bands] error, nan where not measured; gain; [rtimes x bands]."""
        g, _, rows, rel = m
        G = np.array([r if r is not None else np.full(nb, np.nan) for r in rows])
        R = np.array([r if r is not None else np.full(nb, np.nan) for r in rel]) if rel is not None else None
        return g - gmed, G, R

    corr = {key: grid(m) for key, m in meas.items()}
    notes = sorted({e["note"] for e in tab["entries"]})
    vels = sorted({e["vel"] for e in tab["entries"]})

    def raw(n, v):
        if (n, v) in corr:
            return corr[(n, v)]
        have = sorted(u for (m, u) in corr if m == n)
        if not have:
            return None
        lo = max([u for u in have if u <= v], default=have[0])
        hi = min([u for u in have if u >= v], default=have[-1])
        if lo == hi:
            return corr[(n, lo)]
        w = (v - lo) / (hi - lo)
        A, B = corr[(n, lo)], corr[(n, hi)]
        mix = lambda x, y: None if x is None else (1 - w) * x + w * y
        return ((1 - w) * A[0] + w * B[0], mix(A[1], B[1]), mix(A[2], B[2]))

    def smoothed(n, v):
        me = raw(n, v)
        if me is None or a.smooth <= 0:
            return me
        out = [me[0], me[1].copy(), None if me[2] is None else me[2].copy()]
        nbrs = [raw(m, v) for m in (n - 1, n + 1) if m in notes]
        nbrs = [x for x in nbrs if x is not None]
        if not nbrs:
            return me
        wself = 1 - a.smooth * len(nbrs)
        out[0] = wself * me[0] + a.smooth * sum(x[0] for x in nbrs)
        with np.errstate(all="ignore"):
            out[1] = np.where(np.isnan(me[1]), np.nan, wself * me[1] + a.smooth * sum(np.nan_to_num(x[1]) for x in nbrs))
            if me[2] is not None:
                out[2] = wself * me[2] + a.smooth * sum(np.nan_to_num(x[2]) for x in nbrs)
        return out

    lc = np.log(cB)

    def at_freq(row, f):
        return float(np.interp(np.log(max(f, 30.0)), lc, np.nan_to_num(row)))

    drops = {}
    moved = []
    for e in tab["entries"]:
        c = smoothed(e["note"], e["vel"])
        if c is None:
            continue
        g, G, R = c
        f0 = 440 * 2 ** ((e["note"] - 69) / 12)
        dg = 0.0 if a.no_gain else float(np.clip(a.step * g, -CLAMP, CLAMP))
        tones = np.concatenate([e["ratios"] * f0, e["modes"]])
        tones = tones[(tones > 20) & (tones < 20000)]
        tonal = np.array([np.any(np.abs(np.log2(tones / c)) < 1 / 12) for c in cB]) if len(tones) else np.zeros(len(cB), bool)
        # a recorded attack (table version 4) plays its first 85 ms plus the
        # crossfade: the levels there are not what is heard, leave them
        skip_before = 0.12 if len(e.get("attack", [])) else 0.0
        for ti in range(len(times)):
            if times[ti] < skip_before:  # (only the key's loudness moves there)
                e["levels"][:, ti] -= dg
                e["mlevels"][:, ti] -= dg
                e["nlevels"][:, ti] -= dg
                continue
            row = G[ti]
            if np.isnan(row).all():
                # after key-up the levels carry the held note's fall: move with the last measured time
                prev = [j for j in range(ti) if not np.isnan(G[j]).all()]
                if not prev:
                    continue
                row = G[prev[-1]]
            dl = np.array([at_freq(row, r * f0) for r in e["ratios"]])
            e["levels"][:, ti] -= np.clip(a.step * dl, -CLAMP, CLAMP) + dg
            dm = np.array([at_freq(row, f) for f in e["modes"]])
            if len(dm):
                e["mlevels"][:, ti] -= np.clip(a.step * dm, -CLAMP, CLAMP) + dg
            for b, (lo, hi) in enumerate(T.NOISE_BANDS):
                # the noise is read between the partials: bands holding a
                # partial or mode of this note (within 1/12 octave) are left out
                sel = (cB >= max(lo, 30)) & (cB < hi) & ~tonal
                if not sel.any():
                    sel = (cB >= max(lo, 30)) & (cB < hi)
                dn = float(np.nanmean(row[sel])) if sel.any() else 0.0
                e["nlevels"][b, ti] -= np.clip(a.step * np.nan_to_num(dn), -CLAMP, CLAMP) + dg
                if ti == 0 and "burst" in e:
                    e["burst"][b] -= np.clip(a.step * np.nan_to_num(dn), -CLAMP, CLAMP) + dg
        if len(e.get("attack", [])):  # (a recorded attack: the same loudness move)
            e["ascale"] *= 10 ** (-dg / 20)
            e["rscale"] *= 10 ** (-dg / 20)
        moved.append(np.nanmean(np.abs(G)))
        if R is not None:
            drops.setdefault(e["note"], []).append(R)
        if tab["version"] == 6:
            e["koff"] -= dg
    if tab["version"] == 6:
        for e in tab["entries"]:
            if e["note"] not in drops:
                continue
            R = np.nanmean(np.array(drops[e["note"]]), 0)  # [rtimes x bands]
            for bi, bf in enumerate(tab["rbands"]):
                for ri in range(len(rtimes)):
                    e["drop"][bi, ri] -= np.clip(a.step * at_freq(R[ri], bf), -CLAMP, CLAMP)
    T.save(tab, a.tout)
    print("corrected %d entries (measured %d), mean |err| at the table times %.2f dB, median gain %.1f dB -> %s"
          % (len(tab["entries"]), len(meas), float(np.mean(moved)), gmed, a.tout))


if __name__ == "__main__":
    main()

"""dB error of a synth note against a reference note, at each instant.

How far ours is from the target, in plain dB, frame by frame:
  1. Align: ours is shifted onto the reference by cross-correlating the
     broadband envelope of the first 80 ms (sample accurate), so a few ms of
     start offset do not read as error.
  2. Spectrogram in 1/6-octave bands (30 Hz to 16 kHz), the two channels'
     POWER averaged (never a mono sum: some reference mics are anti-phase).
     Attack (0-80 ms): 512-point frames, 2.7 ms hop. Rest: 2048-point frames,
     10.7 ms hop (at 48 kHz; scaled with the rate).
  3. One gain offset per note (the median of ours minus ref over cells within
     40 dB of the ref's loudest cell) is taken out and reported on its own:
     loudness is a knob, the shape is the fit.
  4. Both sides clamped at 60 dB under the ref's loudest cell (recording floors
     under that don't count).
  5. Error = |ours - ref| dB per band per frame. Reported per window:
     attack 0-80 ms, body 80 ms to key-up, tail key-up to key-up + TAIL s
     (or the file's end): mean and 90th percentile, over the cells where at
     least one side is above the clamp (as the strings thread's db_error.py).
"""
import numpy as np
from scipy.signal import stft

CLAMP = 60.0
GAIN_WIN = 40.0
ATTACK = 0.08


def edges(top=16000.0):
    return np.geomspace(30.0, top, int(round(6 * np.log2(top / 30.0))) + 1)


def onset(m, sr):
    env = np.convolve(np.abs(m), np.ones(int(sr * 0.005)) / (sr * 0.005), "same")
    return max(0, int(np.argmax(env > 0.15 * env.max())) - int(0.004 * sr))


def align(ref, syn, sr):
    """Shift syn (n x ch) so its start lines up with ref's; returns syn shifted."""
    a, b = onset(ref.mean(1), sr), onset(syn.mean(1), sr)
    syn = np.roll(syn, a - b, axis=0)
    if a - b > 0:
        syn[: a - b] = 0
    w = int(0.08 * sr)
    s = max(0, a - int(0.01 * sr))
    e1 = np.abs(ref[s:s + w].mean(1))
    best, lag = -1, 0
    for L in range(-int(0.003 * sr), int(0.003 * sr) + 1):
        e2 = np.abs(np.roll(syn, L, axis=0)[s:s + w].mean(1))
        c = float(np.dot(e1, e2))
        if c > best:
            best, lag = c, L
    return np.roll(syn, lag, axis=0), a


def bands(x, sr, nper, hop, E):
    f, t, Z = stft(x.T, sr, nperseg=nper, noverlap=nper - hop, boundary=None, padded=False)
    P = (np.abs(Z) ** 2).mean(0)          # channels' power average
    rows, cent = [], []
    for lo, hi in zip(E, E[1:]):
        k = (f >= lo) & (f < hi)
        if k.any():
            rows.append(P[k].sum(0))
            cent.append(np.sqrt(lo * hi))
    bands.centres = np.array(cent)
    return t, 10 * np.log10(np.array(rows) + 1e-20)


def error(ref, syn, sr, keyup=None, tail=1.5, gain=None):
    """ref, syn: arrays (n x ch) cut at the same slot start. keyup: seconds
    after the ref's onset when the key came up (None: no tail window).
    Returns dict of windows -> (mean, p90), plus gain_db."""
    ref = np.atleast_2d(ref.T).T
    syn = np.atleast_2d(syn.T).T
    n = min(len(ref), len(syn))
    ref, syn = ref[:n], syn[:n]
    syn, a = align(ref, syn, sr)
    ref, syn = ref[a:], syn[a:]
    E = edges(min(16000.0, sr * 0.45))
    k = sr / 48000.0
    na, ha = int(512 * k), int(128 * k)
    nb, hb = int(2048 * k), int(512 * k)
    tA, RA = bands(ref[: int((ATTACK + 0.02) * sr) + na], sr, na, ha, E)
    _, SA = bands(syn[: int((ATTACK + 0.02) * sr) + na], sr, na, ha, E)
    tB, RB = bands(ref, sr, nb, hb, E)
    _, SB = bands(syn, sr, nb, hb, E)
    top = RB.max()
    if gain is None:
        sel = RB > top - GAIN_WIN
        gain = float(np.median((SB - RB)[sel]))
    out = {"gain_db": gain}

    def win(R, S, t, lo, hi, name):
        m = (t >= lo) & (t < hi)
        if not m.any():
            return
        fl = top - CLAMP
        Sm, Rm = S[:, m] - gain, R[:, m]
        live = (Sm > fl) | (Rm > fl)       # cells where both sit on the floor don't count
        if not live.any():
            return
        d = np.abs(np.maximum(Sm, fl) - np.maximum(Rm, fl))[live]
        out[name] = (float(d.mean()), float(np.percentile(d, 90)))

    tA = tA - na / 2 / sr + na / sr / 2  # frame centres
    win(RA, SA, tA, 0, ATTACK, "attack")
    end_body = keyup if keyup is not None else tB[-1] + 1
    win(RB, SB, tB, ATTACK, end_body, "body")
    if keyup is not None:
        win(RB, SB, tB, keyup, keyup + tail, "tail")
    return out


def summarise(results):
    """results: list of dicts from error(). Mean over notes of each window."""
    keys = [k for k in ("attack", "body", "tail") if any(k in r for r in results)]
    s = {}
    for k in keys:
        v = [r[k] for r in results if k in r]
        s[k] = (round(float(np.mean([x[0] for x in v])), 2), round(float(np.mean([x[1] for x in v])), 2))
    s["gain_db_spread"] = round(float(np.std([r["gain_db"] for r in results])), 2)
    allm = [np.mean([r[k][0] for k in keys if k in r]) for r in results]
    s["overall_mean"] = round(float(np.mean(allm)), 2)
    return s

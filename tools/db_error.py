"""Plain dB error, instant by instant: how many dB a render is from its target.

Shared by the strings and piano/guitar fits (ilana 2026-12-07: "lets measure
in db", "db means in one instant").

  0. Align: syn is shifted to the ref by cross-correlating the first 80 ms
     of the broadband envelope (a few ms of offset alone reads 10+ dB at
     the onset).
  1. STFT 2048 points, hop 512 (10.7 ms) at 48 kHz. Stereo: the channels'
     band POWER is averaged (never a mono sum: anti-phase mics cancel).
  2. Power summed into 1/6-octave bands, 80 Hz to 16 kHz, in dB.
  3. One gain offset per note: the median of syn - ref over the cells where
     the ref is within 40 dB of its loudest cell. The offset is reported on
     its own (overall loudness), then taken out.
  4. Both sides clamped at 60 dB under the ref's loudest cell (recording
     floors below that don't count).
  5. Error = |syn - ref| per band per frame over the window asked for,
     over the cells where either side is above that floor (cells where both
     sit on the floor say nothing and would only dilute the mean).
     Reported: mean, 90th percentile, gain offset.
"""
import numpy as np
from scipy.signal import stft

SR = 48000
EDGES = np.geomspace(80, 16000, 49)


def bands(x):
    x = np.asarray(x, np.float64)
    x = x.T if x.ndim == 2 and x.shape[0] > x.shape[1] else x
    f, t, Z = stft(x, SR, nperseg=2048, noverlap=2048 - 512, boundary=None, padded=False)
    P = np.abs(Z) ** 2
    P = P.mean(0) if P.ndim == 3 else P
    B = np.array([P[(f >= a) & (f < b)].sum(0) for a, b in zip(EDGES, EDGES[1:]) if ((f >= a) & (f < b)).any()])
    return t, 10 * np.log10(B + 1e-14)


def _env(x):
    x = np.asarray(x, np.float64)
    x = (x ** 2).mean(1) if x.ndim == 2 else x ** 2
    n = int(0.002 * SR)
    return np.convolve(x, np.ones(n) / n, "same")


def align(ref, syn, search=0.05):
    """syn shifted (zero-padded) so its first 80 ms envelope lines up with ref's."""
    n = int(0.08 * SR) + int(search * SR)
    a, b = np.sqrt(_env(ref[:n])), np.sqrt(_env(syn[:n]))
    a, b = a - a.mean(), b - b.mean()
    m = int(search * SR)
    lags = range(-m, m + 1, 8)
    best = max(lags, key=lambda L: float(np.dot(a[max(0, L):n + min(0, L)], b[max(0, -L):n - max(0, L)])))
    lo, hi = max(best - 8, -m), min(best + 8, m)
    best = max(range(lo, hi + 1), key=lambda L: float(np.dot(a[max(0, L):n + min(0, L)], b[max(0, -L):n - max(0, L)])))
    syn = np.asarray(syn)
    pad = np.zeros((abs(best),) + syn.shape[1:])
    return np.concatenate([pad, syn]) if best > 0 else np.concatenate([syn[-best:], pad]) if best < 0 else syn


def cells(ref, syn, start=0.0, end=None, aligned=False):
    """(|err| cells over active cells, gain offset dB, frame times) over start..end seconds."""
    syn = syn if aligned else align(ref, syn)
    n = min(len(ref), len(syn))
    t, A = bands(ref[:n])
    _, B = bands(syn[:n])
    keep = (t >= start) & (t <= (end if end is not None else t[-1]))
    A, B, t = A[:, keep], B[:, keep], t[keep]
    top = A.max()
    loud = A > top - 40
    gain = float(np.median((B - A)[loud]))
    floor = top - 60
    Bg = B - gain
    E = np.abs(np.maximum(Bg, floor) - np.maximum(A, floor))
    return E[(A > floor) | (Bg > floor)], gain, t


def error(ref, syn, start=0.0, end=None, aligned=False):
    E, gain, _ = cells(ref, syn, start, end, aligned)
    return dict(mean=float(E.mean()), p90=float(np.percentile(E, 90)), gain=gain)

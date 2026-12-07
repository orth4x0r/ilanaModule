"""After key-up, measured per key (2026-12-06, table version 6; 1.1 roadmap
3b, the Upright characters report): how each note falls once its key is
lifted, and the key-off noise, from renders that hold every note a while
inside a longer slot (Ableton's Upright Piano: 6 s held in 9 s slots).

The upright's dampers stop a bass note gently (some 20 dB in the first
second), and above about C6 there are none: the strings ring on. The
engine's rule before it (DAMPER x 250 dB/s, faster as notes go up) had it
the wrong way round. So the table stores, per note:

  - the drop: in RELEASE_BANDS (octave bands from 55 Hz) at RELEASE_TIMES
    after key-up, how far each band's partials sit under where they would
    have been had the key stayed down (their own fall over the last held
    half second carried on), in dB. Each partial is measured with a Hann
    window long enough to part it from its neighbours; a band's drop is the
    amplitude-weighted mean of its partials' (each split between the two
    nearest bands in log frequency). A partial under its local noise floor
    carries on along its last measured fall. Bands with no partials take
    their nearest neighbour's. Damping doesn't hang on the strike, so every
    velocity of a note gets the note's mean.
  - the key-off noise: per noise band (build_modal_piano.NOISE_BANDS), the
    power over what was there just before key-up in the first 80 ms after
    it, as a burst at key-up (dB, the noise levels' measure) and its fall
    (dB/s), as the pluck's burst is stored.

The engine (src/dsp/ModalPiano.h) plays the drop at each partial's, mode's
and noise band's frequency, scaled by DAMPER (0.5 = as recorded, 0 rings
on), and starts the key-off burst at key-up.
"""

import numpy as np

import build_modal_piano as mp

RELEASE_TIMES = [0.03, 0.06, 0.1, 0.15, 0.25, 0.4, 0.6, 0.9, 1.3, 1.8, 2.5]
RELEASE_BANDS = [55.0 * 2 ** i for i in range(9)]  # 55 Hz .. 14 kHz
KEYOFF_SPAN = 0.08  # s after key-up the key-off burst is read over
FLOOR_MARGIN = 6.0  # dB over the local floor a partial must be to count


def _window(f0, rate):
    n = 2048
    while n < 4.0 * rate / f0 and n < 8192:
        n *= 2
    return n


def _peaks(x, rate, centre, n, freqs_hz, f0):
    """Each partial's peak (dB) and the local floor round it (dB), in a Hann
    window of n samples centred at `centre` (s)."""
    lo = int(round(centre * rate)) - n // 2
    seg = np.zeros(n)
    a, b = max(0, lo), min(len(x), lo + n)
    if b > a:
        seg[a - lo:b - lo] = x[a:b]
    mag = np.abs(np.fft.rfft(seg * np.hanning(n)))
    bins = np.fft.rfftfreq(n, 1 / rate)
    half = max(2.0 * rate / n, 0.35 * f0)
    peak, floor = [], []
    for f in freqs_hz:
        k = (bins > f - half) & (bins < f + half)
        if not k.any():
            peak.append(-200.0)
            floor.append(0.0)
            continue
        peak.append(20 * np.log10(mag[k].max() + 1e-12))
        near = (bins > f - 0.5 * f0) & (bins < f + 0.5 * f0)
        floor.append(20 * np.log10(np.median(mag[near]) + 1e-12))
    return np.array(peak), np.array(floor)


def drop_bands(x, rate, keyup, f0, freqs_hz):
    """[len(RELEASE_BANDS), len(RELEASE_TIMES)] dB; x mono, keyup in s."""
    freqs_hz = np.asarray([f for f in freqs_hz if 20.0 < f < min(16000.0, 0.45 * rate)], float)
    out = np.zeros((len(RELEASE_BANDS), len(RELEASE_TIMES)))
    if len(freqs_hz) == 0:
        return out
    n = _window(f0, rate)
    span = n / rate
    late, late_floor = _peaks(x, rate, keyup - span / 2 - 0.02, n, freqs_hz, f0)
    early, _ = _peaks(x, rate, keyup - span / 2 - 0.52, n, freqs_hz, f0)
    use = late > late_floor + FLOOR_MARGIN
    if not use.any():
        return out
    freqs_hz, late, early = freqs_hz[use], late[use], early[use]
    slope = np.clip((late - early) / 0.5, -30.0, 0.0)
    taus = np.array(RELEASE_TIMES)
    measured = np.zeros((len(freqs_hz), len(taus)))
    bound = np.zeros((len(freqs_hz), len(taus)))
    heard = np.zeros((len(freqs_hz), len(taus)), bool)
    for j, tau in enumerate(taus):
        peak, floor = _peaks(x, rate, keyup + tau, n, freqs_hz, f0)
        expected = late + slope * (tau + span / 2 + 0.02)
        measured[:, j] = np.minimum(1.0, peak - expected)
        bound[:, j] = np.minimum(1.0, floor + FLOOR_MARGIN - expected)
        heard[:, j] = peak > floor + FLOOR_MARGIN
    # A point under the floor: between its heard neighbours (past the last,
    # along the last heard fall), never over what the floor allows.
    drops = np.zeros_like(measured)
    for i in range(len(freqs_hz)):
        h = np.where(heard[i])[0]
        if len(h) == 0:
            drops[i] = bound[i]
            continue
        t_h = np.concatenate([[0.0], taus[h]])
        d_h = np.concatenate([[0.0], measured[i, h]])
        fall = min(0.0, (d_h[-1] - d_h[-2]) / max(1e-3, t_h[-1] - t_h[-2]))
        line = np.interp(taus, t_h, d_h)
        past = taus > t_h[-1]
        line[past] = d_h[-1] + fall * (taus[past] - t_h[-1])
        drops[i] = np.where(heard[i], measured[i], np.minimum(line, bound[i]))
    drops = np.maximum(drops, -120.0)
    weight = 10 ** (np.maximum(late - late.max(), -60.0) / 20)
    pos = np.log2(freqs_hz / RELEASE_BANDS[0])
    total = np.zeros((len(RELEASE_BANDS), len(RELEASE_TIMES)))
    norm = np.zeros(len(RELEASE_BANDS))
    for i, p in enumerate(pos):
        p = float(np.clip(p, 0.0, len(RELEASE_BANDS) - 1.0))
        b = min(int(p), len(RELEASE_BANDS) - 2)
        a = p - b
        for band, w in ((b, 1.0 - a), (b + 1, a)):
            total[band] += w * weight[i] * drops[i]
            norm[band] += w * weight[i]
    filled = np.where(norm > 1e-6)[0]
    for band in range(len(RELEASE_BANDS)):
        src = band if norm[band] > 1e-6 else filled[np.argmin(np.abs(filled - band))]
        out[band] = total[src] / norm[src]
    return out


def keyoff(x, rate, keyup):
    """(burst dB [bands], fall dB/s [bands]) in the noise levels' measure."""
    size, hop = 512, 128
    win = np.hanning(size)
    freq = np.fft.rfftfreq(size, 1 / rate)
    lo = int((keyup - 0.25) * rate)
    hi = int((keyup + KEYOFF_SPAN + 0.02) * rate)
    seg = x[max(0, lo):hi]
    times = np.array([(max(0, lo) + i + size / 2) / rate - keyup for i in range(0, len(seg) - size + 1, hop)])
    spectra = [np.abs(np.fft.rfft(seg[i:i + size] * win)) ** 2 for i in range(0, len(seg) - size + 1, hop)]
    burst = np.full(len(mp.NOISE_BANDS), -160.0)
    fall = np.zeros(len(mp.NOISE_BANDS))
    for band, (blo, bhi) in enumerate(mp.NOISE_BANDS):
        k = (freq >= blo) & (freq < min(bhi, rate / 2))
        if not k.any() or len(spectra) == 0:
            continue
        var = np.array([2 * sp[k].sum() / (size * (win ** 2).sum()) for sp in spectra])
        before = var[(times > -0.22) & (times < -0.03)]
        if len(before) == 0:
            continue
        steady = float(np.median(before))
        excess = var - steady
        good = (times >= 0.0) & (times < KEYOFF_SPAN) & (excess > 0.25 * steady)
        if good.sum() < 2:
            continue
        y = 10 * np.log10(excess[good])
        slope, at0 = np.polyfit(times[good], y, 1, w=np.sqrt(excess[good] / excess[good].max()))
        decay = float(np.clip(-slope, 30.0, 4000.0))
        at_peak = float(y.max())
        level = min(at0, at_peak + 3.0)
        k_band = 16384 / 6 / np.log(2) * 2 * (bhi - blo) / rate
        burst[band] = level - 10 * np.log10(k_band)
        fall[band] = decay
    return burst, fall

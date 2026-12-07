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
from scipy.signal import butter, sosfilt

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
    """[len(RELEASE_BANDS), len(RELEASE_TIMES)] dB; x mono, keyup in s.
    Each release band (an octave round its centre) band-passed: its level in
    short windows after key-up against the held level carried on along the
    last held second's fall. Under the slot's end floor it carries on along
    its last measured fall. (Partial peaks in long FFT windows, the first
    try, smeared the first quarter second: the dampers looked slow.)"""
    out = np.zeros((len(RELEASE_BANDS), len(RELEASE_TIMES)))
    taus = np.array(RELEASE_TIMES)
    end = len(x) / rate
    for b, c in enumerate(RELEASE_BANDS):
        lo, hi = c / np.sqrt(2), min(c * np.sqrt(2), 0.45 * rate)
        if lo >= hi:
            out[b] = out[b - 1] if b else 0.0
            continue
        y = sosfilt(butter(4, [lo, hi], "bandpass", fs=rate, output="sos"), x)
        level = lambda a, z: 10 * np.log10(np.mean(y[max(0, int(a * rate)):int(z * rate)] ** 2) + 1e-20)
        held = level(keyup - 0.6, keyup - 0.1)
        early = level(keyup - 1.6, keyup - 1.1)
        slope = float(np.clip((held - early) / 1.0, -30.0, 0.0))
        floor = level(end - 0.5, end - 0.05) + 3.0
        drops, last_t, last_d, fall, gone = [], 0.0, 0.0, 0.0, False
        for tau in taus:
            w = float(np.clip(0.6 * tau, 0.02, 0.15))
            now = level(keyup + tau - w / 2, keyup + tau + w / 2)
            expected = held + slope * (tau + 0.35)
            if not gone and now > floor:
                d = min(1.0, now - expected)
                if tau > last_t:
                    fall = min(0.0, (d - last_d) / (tau - last_t))
                last_t, last_d = tau, d
                drops.append(d)
            else:
                gone = True
                drops.append(min(last_d + fall * (tau - last_t), floor - expected))
        out[b] = np.maximum(np.array(drops), -120.0)
    return out


def keyoff(x, rate, keyup):
    """(level dB [bands], fall dB/s [bands]) in the noise levels' measure:
    per noise band, what key-up adds over the steady noise before it, as a
    level at key-up and a fall, fitted (in dB) over the first second. The
    felt's thump rings the board and the open strings for most of a second
    at 20-40 dB/s, not a click (the first try fitted 80 ms: 100-1400 dB/s)."""
    size, hop = 1024, 256
    win = np.hanning(size)
    freq = np.fft.rfftfreq(size, 1 / rate)
    lo = int((keyup - 0.4) * rate)
    hi = int((keyup + 1.1) * rate)
    seg = x[max(0, lo):hi]
    times = np.array([(max(0, lo) + i + size / 2) / rate - keyup for i in range(0, len(seg) - size + 1, hop)])
    spectra = [np.abs(np.fft.rfft(seg[i:i + size] * win)) ** 2 for i in range(0, len(seg) - size + 1, hop)]
    burst = np.full(len(mp.NOISE_BANDS), -160.0)
    fall = np.zeros(len(mp.NOISE_BANDS))
    for band, (blo, bhi) in enumerate(mp.NOISE_BANDS):
        k = (freq >= max(blo, 30.0)) & (freq < min(bhi, rate / 2))
        if not k.any() or len(spectra) == 0:
            continue
        var = np.array([2 * sp[k].sum() / (size * (win ** 2).sum()) for sp in spectra])
        before = var[(times > -0.35) & (times < -0.03)]
        if len(before) == 0:
            continue
        steady = float(np.median(before))
        excess = var - steady
        good = (times >= 0.02) & (times < 1.0) & (excess > 0.5 * steady)
        if good.sum() < 3:
            continue
        y = 10 * np.log10(excess[good])
        slope, at0 = np.polyfit(times[good], y, 1)
        decay = float(np.clip(-slope, 10.0, 4000.0))
        level = min(at0, float(y.max()) + 3.0)
        k_band = 16384 / 6 / np.log(2) * 2 * (bhi - blo) / rate
        burst[band] = level - 10 * np.log10(k_band)
        fall[band] = decay
    return burst, fall

#!/usr/bin/env python3
"""A/B score for the Vital preset import (1.1 roadmap, item V).

Renders a set of .vital presets in Vital (its open-source headless build,
outside this repo) and in ilanaSynth (build/ilanaVitalImport), then scores
how far apart they are:

  level   difference in overall level (dB, ilanaSynth minus Vital)
  timbre  mean absolute difference of the level-matched 1/3-octave
          spectra over time (dB), 60 Hz .. 16 kHz
  shape   mean absolute difference of the loudness envelopes (dB), 20 ms frames
  score   timbre + 0.5 shape + 0.25 |level|  (lower is better)

  tools/vital_ab.py --vital /path/to/vital/headless/build/vital \
      --list presets.txt --out build/vital-ab [--notes 60] [--length 2]

presets.txt: one .vital path per line. Writes <out>/vital/N.wav,
<out>/ilana/N.wav (+ N.txt import notes) and <out>/scores.csv, and prints the
worst presets and the mean. --skip-render rescores existing renders.
"""
import argparse
import csv
import os
import subprocess
import sys

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def note_name(n):
    names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
    return f"{names[n % 12]}{n // 12 - 1}"


def render_vital(vital, preset, wav, notes, length):
    midi = ",".join(note_name(n) for n in notes)
    try:
        subprocess.run([vital, preset, "--render", "-o", wav, "-m", midi, "-l", str(length)],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=120,
                       cwd=os.path.dirname(wav))
    except subprocess.TimeoutExpired:
        pass
    return os.path.exists(wav)


def bands(sr, n_fft):
    centres = 60.0 * 2.0 ** (np.arange(0, 28) / 3.0)
    centres = centres[centres < 16000]
    freqs = np.fft.rfftfreq(n_fft, 1.0 / sr)
    m = np.zeros((len(centres), len(freqs)))
    for i, c in enumerate(centres):
        lo, hi = c * 2 ** (-1 / 6), c * 2 ** (1 / 6)
        m[i, (freqs >= lo) & (freqs < hi)] = 1.0
    return m


def features(path):
    x, sr = sf.read(path, always_2d=True)
    mono = x.mean(axis=1)
    n_fft, hop = 2048, 882  # 20 ms at 44.1 kHz
    frames = max(1, 1 + (len(mono) - n_fft) // hop)
    win = np.hanning(n_fft)
    spec = np.empty((frames, n_fft // 2 + 1))
    for f in range(frames):
        seg = mono[f * hop:f * hop + n_fft]
        if len(seg) < n_fft:
            seg = np.pad(seg, (0, n_fft - len(seg)))
        spec[f] = np.abs(np.fft.rfft(seg * win)) ** 2
    band = spec @ bands(sr, n_fft).T
    rms = np.sqrt(np.mean(x ** 2) + 1e-20)
    env = np.array([np.sqrt(np.mean(mono[f * hop:f * hop + hop] ** 2) + 1e-12) for f in range(frames)])
    return band, rms, env


def score(a_path, b_path):
    a, rms_a, env_a = features(a_path)
    b, rms_b, env_b = features(b_path)
    n = min(len(a), len(b))
    a, b, env_a, env_b = a[:n], b[:n], env_a[:n], env_b[:n]
    level = 20 * np.log10(rms_b / rms_a) if rms_a > 1e-9 and rms_b > 1e-9 else (99.0 if rms_b > rms_a else -99.0)
    # Level-matched spectra, frames where either is audible.
    gain = (rms_a / rms_b) ** 2 if rms_b > 1e-9 else 1.0
    la = 10 * np.log10(a + 1e-10)
    lb = 10 * np.log10(b * gain + 1e-10)
    loud = np.maximum(la.max(axis=1), lb.max(axis=1)) > la.max() - 50
    timbre = float(np.mean(np.abs(np.clip(la[loud], la.max() - 70, None) - np.clip(lb[loud], la.max() - 70, None)))) if loud.any() else 0.0
    ea = 20 * np.log10(env_a / rms_a + 1e-6)
    eb = 20 * np.log10(env_b / max(rms_b, 1e-9) + 1e-6)
    shape = float(np.mean(np.abs(np.clip(ea, -60, None) - np.clip(eb, -60, None))))
    total = timbre + 0.5 * shape + 0.25 * min(abs(level), 40)
    return level, timbre, shape, total


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--vital", required=True)
    p.add_argument("--list", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--notes", default="60")
    p.add_argument("--length", type=float, default=2.0)
    p.add_argument("--ilana", default=os.path.join(ROOT, "build", "ilanaVitalImport_artefacts", "Release", "ilanaVitalImport"))
    p.add_argument("--skip-render", action="store_true")
    p.add_argument("--ilana-only", action="store_true", help="re-render ilanaSynth only (Vital renders kept)")
    p.add_argument("--worst", type=int, default=15)
    args = p.parse_args()

    presets = [l.strip() for l in open(args.list) if l.strip()]
    notes = [int(n) for n in args.notes.split(",")]
    out = os.path.abspath(args.out)
    os.makedirs(os.path.join(out, "vital"), exist_ok=True)
    os.makedirs(os.path.join(out, "ilana"), exist_ok=True)

    if not args.skip_render:
        for i, preset in enumerate(presets, 1):
            if args.ilana_only and os.path.exists(os.path.join(out, "vital", f"{i}.wav")):
                continue
            render_vital(args.vital, os.path.abspath(preset), os.path.join(out, "vital", f"{i}.wav"), notes, args.length)
        subprocess.run([args.ilana, "render", os.path.abspath(args.list), os.path.join(out, "ilana"), args.notes, str(args.length)],
                       check=False, stdout=subprocess.DEVNULL)

    rows = []
    for i, preset in enumerate(presets, 1):
        a = os.path.join(out, "vital", f"{i}.wav")
        b = os.path.join(out, "ilana", f"{i}.wav")
        if not (os.path.exists(a) and os.path.exists(b)):
            rows.append([i, os.path.basename(preset), "", "", "", "", "missing"])
            continue
        level, timbre, shape, total = score(a, b)
        rows.append([i, os.path.basename(preset), f"{level:.2f}", f"{timbre:.2f}", f"{shape:.2f}", f"{total:.2f}", ""])

    with open(os.path.join(out, "scores.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["index", "preset", "level_db", "timbre_db", "shape_db", "score", "note"])
        w.writerows(rows)

    scored = [r for r in rows if r[5]]
    if not scored:
        print("nothing scored")
        return 1
    tot = np.array([float(r[5]) for r in scored])
    lev = np.array([float(r[2]) for r in scored])
    tim = np.array([float(r[3]) for r in scored])
    shp = np.array([float(r[4]) for r in scored])
    print(f"{len(scored)} scored, {len(rows) - len(scored)} missing")
    print(f"score  mean {tot.mean():.2f}  median {np.median(tot):.2f}")
    print(f"level  mean {lev.mean():+.2f} dB  median {np.median(lev):+.2f}  |mean| {np.abs(lev).mean():.2f}")
    print(f"timbre mean {tim.mean():.2f} dB   shape mean {shp.mean():.2f} dB")
    print("worst:")
    for r in sorted(scored, key=lambda r: -float(r[5]))[:args.worst]:
        print(f"  {r[0]:>4} {r[5]:>6} lvl {r[2]:>7} tim {r[3]:>6} shp {r[4]:>6}  {r[1]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

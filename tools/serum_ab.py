#!/usr/bin/env python3
"""A/B score for the Serum 2 preset import (1.1 roadmap, the Serum stretch).

The reference is Serum 2 itself, rendered by ilanaRefHost --presets on a PC
with Serum (index.csv plus N/note.wav and N/chord.wav). ilanaSynth renders
the same phrases of the converted presets (build/ilanaVitalImport phrases),
and both are scored as in tools/vital_ab.py (level, timbre, shape, score;
lower is better):

  tools/serum_ab.py --ref <RefHost output> --presets <folder of .SerumPreset> \
      --out build/serum-ab [--skip-render] [--tool build/.../ilanaVitalImport]

Serum's wavetables are read from ILANA_SERUM_DIR (its "Serum 2 Presets"
folder, holding Tables/). Writes <out>/N/{note,chord}.wav, notes.txt and
<out>/scores.csv; prints the worst presets and the means.
"""
import argparse
import csv
import glob
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from vital_ab import score  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ref", required=True)
    ap.add_argument("--presets", required=True)
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "serum-ab"))
    ap.add_argument("--tool", default=os.path.join(ROOT, "build", "ilanaVitalImport_artefacts", "Release", "ilanaVitalImport"))
    ap.add_argument("--skip-render", action="store_true")
    ap.add_argument("--phrases", default="note,chord")
    args = ap.parse_args()

    files = {os.path.splitext(os.path.basename(p))[0]: os.path.abspath(p)
             for p in glob.glob(os.path.join(args.presets, "**", "*.SerumPreset"), recursive=True)}
    rows = list(csv.DictReader(open(os.path.join(args.ref, "index.csv"))))
    chosen = [r for r in rows if r["name"] in files]
    os.makedirs(args.out, exist_ok=True)
    listing = os.path.join(args.out, "list.txt")
    with open(listing, "w") as f:
        for r in chosen:
            f.write(f"{files[r['name']]}|{r['home_note']}\n")
    if not args.skip_render:
        subprocess.run([args.tool, "phrases", listing, args.out], check=True)

    phrases = args.phrases.split(",")
    results = []
    for i, r in enumerate(chosen):
        for ph in phrases:
            a = os.path.join(args.ref, r["index"], ph + ".wav")
            b = os.path.join(args.out, str(i), ph + ".wav")
            if os.path.exists(a) and os.path.exists(b):
                level, timbre, shape, total = score(a, b)
                results.append((r["name"], r["category"], ph, level, timbre, shape, total))
    with open(os.path.join(args.out, "scores.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["name", "category", "phrase", "level", "timbre", "shape", "score"])
        for row in results:
            w.writerow([row[0], row[1], row[2]] + [f"{x:.2f}" for x in row[3:]])
    if not results:
        print("nothing scored")
        return 1
    for row in sorted(results, key=lambda x: -x[6])[:15]:
        print(f"{row[6]:7.2f}  level {row[3]:+6.1f}  timbre {row[4]:5.1f}  shape {row[5]:5.1f}  {row[2]:5}  {row[0]}")
    n = len(results)
    mean = [sum(r[k] for r in results) / n for k in (3, 4, 5, 6)]
    absl = sum(abs(r[3]) for r in results) / n
    print(f"mean of {n}: score {mean[3]:.2f}, timbre {mean[1]:.2f}, shape {mean[2]:.2f}, level {mean[0]:+.2f} (|level| {absl:.2f})")
    return 0


if __name__ == "__main__":
    sys.exit(main())

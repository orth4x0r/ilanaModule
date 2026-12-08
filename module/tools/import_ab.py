"""A/B of the ilanaSynth preset import, in plain dB (tools/db_error.py).

  ILANA_RENDER_FILES=content/user-presets build/.../ilanaPresetRender <dir>
  ilanaModuleEngineTest --render-import <dir>
  python3 module/tools/import_ab.py <dir>

Per preset and phrase (note, chord, line): the imported patch's level against
ilanaSynth's own render (dB, + = louder here) and the mean per-instant error
over 1/6-octave bands once that level is taken out.
"""
import csv
import os
import sys

import numpy as np
import soundfile as sf

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "tools"))
import db_error  # noqa: E402

d = sys.argv[1]
rows = list(csv.DictReader(open(os.path.join(d, "index.csv"))))
print(f"{'preset':38s} {'note lvl':>8s} {'err':>5s} {'chord lvl':>9s} {'err':>5s} {'line lvl':>8s} {'err':>5s}")
errs, lvls = [], []
for r in rows:
    out = [r["name"][:38]]
    for phrase in ("note", "chord", "line"):
        ref, _ = sf.read(os.path.join(d, r["index"], phrase + ".wav"))
        syn, _ = sf.read(os.path.join(d, r["index"], "module_" + phrase + ".wav"))
        if np.abs(ref).max() < 1e-5 or np.abs(syn).max() < 1e-5:
            out += ["silent" if np.abs(syn).max() < 1e-5 else "ref 0", "-"]
            continue
        e = db_error.error(ref, syn)
        out += [f"{e['gain']:+.1f}", f"{e['mean']:.1f}"]
        errs.append(e["mean"]); lvls.append(abs(e["gain"]))
    print(f"{out[0]:38s} {out[1]:>8s} {out[2]:>5s} {out[3]:>9s} {out[4]:>5s} {out[5]:>8s} {out[6]:>5s}")
print(f"\nmean error {np.mean(errs):.2f} dB, median {np.median(errs):.2f}; mean |level| {np.mean(lvls):.2f} dB, median {np.median(lvls):.2f}")

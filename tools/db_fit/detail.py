"""Signed per-band error (ours - ref, dB, after the gain offset) per window,
averaged over a group of notes.   detail.py SET TAG lo hi [vel]"""
import os, sys
import numpy as np, soundfile as sf
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import db_error as D
from sets import SETS, order, ref_note

s_name, tag, lo, hi = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
vel = int(sys.argv[5]) if len(sys.argv) > 5 else None
s = SETS[s_name]; sr = s["sr"]
syn_all = sf.read("out/%s-%s.wav" % (s_name, tag), dtype="float32")[0]
E = D.edges(min(16000.0, sr * 0.45))
acc = {}
for n, v, st in order(s_name):
    if not (lo <= n < hi) or (vel and v != vel):
        continue
    ref = ref_note(s_name, n, v, st)
    if ref is None:
        continue
    i = int(st * sr); syn = syn_all[i:i + len(ref)]
    syn, a = D.align(ref, syn, sr); ref, syn = ref[a:], syn[a:]
    k = sr / 48000
    for name, nper, hop, t0, t1 in (("attack", int(512 * k), int(128 * k), 0, .08), ("early", int(2048 * k), int(512 * k), .08, .5),
                                    ("late", int(2048 * k), int(512 * k), .5, s["hold"]), ("tail", int(2048 * k), int(512 * k), s["hold"], s["hold"] + .9)):
        seg = slice(int(max(0, t0 - .02) * sr), int((t1 + .02) * sr) + nper)
        _, R = D.bands(ref[seg], sr, nper, hop, E); cw = D.bands.centres
        _, S = D.bands(syn[seg], sr, nper, hop, E)
        _, RB = D.bands(ref, sr, int(2048 * k), int(512 * k), E)
        top = RB.max(); fl = top - 60
        _, SB = D.bands(syn, sr, int(2048 * k), int(512 * k), E)
        g = float(np.median((SB - RB)[RB > top - 40]))
        d = np.maximum(S - g, fl) - np.maximum(R, fl)
        live = (S - g > fl) | (R > fl)
        d = np.where(live, d, np.nan)
        acc.setdefault(name, []).append(np.nanmean(d, 1)); acc[name + "_c"] = cw
        acc.setdefault(name + "_ref", []).append(np.mean(np.maximum(R, fl) - top, 1))
for w in ("attack", "early", "late", "tail"):
    print("==", w, "(band Hz: ours-ref dB, ref level under peak)")
    c = acc[w + "_c"]; line = []
    for b in range(len(c)):
        if c[b] < 60: continue
        line.append("%5.0f:%+5.1f(%3.0f)" % (c[b], np.nanmean([x[b] for x in acc[w]]), np.mean([x[b] for x in acc[w + "_ref"]])))
    for j in range(0, len(line), 6): print("  " + "  ".join(line[j:j + 6]))

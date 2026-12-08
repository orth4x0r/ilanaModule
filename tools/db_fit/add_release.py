"""Turn a version-5 table built from one-file-per-note renders into version 6
(after key-up measured per key, tools/modal_release.py) without rebuilding it:
the same measures build_modal_guitar.py --release takes, from the same files.
    add_release.py TABLE_IN TABLE_OUT --hold 1.0 DIR [DIR2]"""
import argparse, glob, os, re, sys
import numpy as np, soundfile as sf
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE); sys.path.insert(0, os.path.join(HERE, ".."))
import table as T
import build_modal_guitar as bg
import build_modal_piano as mp
import modal_release as mr

ap = argparse.ArgumentParser()
ap.add_argument("tin"); ap.add_argument("tout"); ap.add_argument("dirs", nargs="+")
ap.add_argument("--hold", type=float, default=1.0)
ap.add_argument("--highpass", type=float, default=60.0)
a = ap.parse_args()
t = T.load(a.tin)
assert t["version"] == 5
measured = {}
for d in a.dirs:
    for path in sorted(glob.glob(os.path.join(d, "*.wav"))):
        m = re.match(r".*_(\d+)_v(\d+)\.wav$", path)
        note, vel = int(m.group(1)), int(m.group(2))
        x, rate = sf.read(path, always_2d=True)
        x = bg.highpass(x, rate, a.highpass)
        if np.abs(x).max() < 1e-3:
            continue
        seg = x[:int((a.hold - 0.015) * rate)]
        start = mp.onset(seg, rate)
        whole, keyup = x[start:].mean(axis=1), a.hold - start / rate
        e = next((e for e in t["entries"] if e["note"] == note and e["vel"] == vel), None)
        if e is None:
            continue
        nominal = 440.0 * 2 ** ((note - 69) / 12)
        freqs = e["ratios"] * nominal
        drop = mr.drop_bands(whole, rate, keyup, freqs[0], freqs)
        kdb, kfall = mr.keyoff(whole, rate, keyup)
        measured.setdefault(note, []).append(drop)
        measured.setdefault((note, vel), []).append((np.asarray(kdb), np.asarray(kfall)))
    print("read", d, flush=True)
t["version"] = 6
t["rtimes"] = np.array(mr.RELEASE_TIMES)
t["rbands"] = np.array(mr.RELEASE_BANDS)
for e in t["entries"]:
    drops = measured.get(e["note"])
    e["drop"] = np.mean(drops, axis=0) if drops else np.zeros((len(mr.RELEASE_BANDS), len(mr.RELEASE_TIMES)))
    k = measured.get((e["note"], e["vel"]))
    e["koff"] = np.mean([u for u, _ in k], axis=0) if k else np.full(T.NB, -60.0)
    e["kfall"] = np.mean([v for _, v in k], axis=0) if k else np.zeros(T.NB)
print("drop shape", t["entries"][0]["drop"].shape)
T.save(t, a.tout)
print("wrote", a.tout)

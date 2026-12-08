"""Measure a set in dB: ours (out/TAG.wav) against the references, or take 1
against take 2 (TAG=takes, steel only, the floor).
    measure.py SET TAG [--notes 40,52,..] [--json out.json]"""
import argparse, json, os, sys
import numpy as np
import soundfile as sf
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sets import SETS, order, ref_note
from db_error import error, summarise


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("set"); ap.add_argument("tag")
    ap.add_argument("--notes", default=""); ap.add_argument("--json", default="")
    ap.add_argument("--every", type=int, default=1)
    ap.add_argument("--take", type=int, default=0)
    a = ap.parse_args()
    s = SETS[a.set]
    sr = s["sr"]
    keep = set(int(x) for x in a.notes.split(",") if x)
    syn = None
    if a.tag != "takes":
        syn = sf.read("out/%s-%s.wav" % (a.set, a.tag), dtype="float32")[0]
    res = {}
    rows = [r for r in order(a.set) if not keep or r[0] in keep][:: a.every]
    for n, v, st in rows:
        ref = ref_note(a.set, n, v, st, a.take)
        if ref is None:
            continue
        if syn is None:
            other = ref_note(a.set, n, v, st, 1 - a.take)
            if other is None:
                continue
        else:
            i = int(st * sr)
            other = syn[i:i + int(s["slot"] * sr)]
        r = error(ref, other, sr, keyup=s["hold"], tail=min(1.5, s["slot"] - s["hold"] - 0.1))
        res["%d-%d" % (n, v)] = r
    S = summarise(list(res.values()))
    print(a.set, a.tag, len(res), "notes", S)
    if a.json:
        json.dump(res, open(a.json, "w"))


if __name__ == "__main__":
    main()

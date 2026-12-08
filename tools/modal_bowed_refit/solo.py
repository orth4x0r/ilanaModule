"""Spitfire Solo Strings refit (2026-12-06): references, engine renders, the picture score.

The references (ilana's renders, /mnt/project-files/ilanasynth/references/strings-spitfire-solo/,
REF to move them): one solo instrument per patch, Easy Mix Close, 48 kHz stereo; <inst>-long-notes/
and <inst>-pizz-notes/ hold <name>_<midi>_L<cc1>.wav, the note on at 0.3 s (held 3 s for the
long notes, a 5 s slot; pizz 3 s slots). Read mono (the channels' mean), the first 0.3 s cut so
the note starts at 0.

Renders: the engine itself (solo_render.cpp, built to SOLO_RENDER), never the twin: the
double bass sits past the fitted span, where only the engine has the body (beyondFit).

  python3 solo.py score <inst> [long|pizz] [seeds]   the picture score of the engine as built
"""
import os
import subprocess
import sys
import tempfile
import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
REF = os.environ.get("REF", "/mnt/project-files/ilanasynth/references/strings-spitfire-solo")
SOLO_RENDER = os.environ.get("SOLO_RENDER", "/home/user/work/solo_render")
SR = 48000
LEAD = 0.3          # the note-on in the reference files
HELD = 3.0          # long notes
SIZE = {"violin": 1.0, "viola": 1.17, "cello": 2.1, "bass": 3.1}
NOTES = {"violin": range(55, 98), "viola": range(48, 89), "cello": range(36, 83), "bass": range(24, 55)}  # (Spitfire's bass long G2 55 renders silent: the patch ends at F#2)
LAYER = {"long": 90, "pizz": 80}
SECONDS = {"long": 4.7, "pizz": 2.7}


def ref_path(inst, midi, art="long", layer=None):
    d = os.path.join(REF, "%s-%s-notes" % (inst, art))
    tag = "_%d_L%03d.wav" % (midi, layer or LAYER[art])
    for f in os.listdir(d):
        if f.endswith(tag):
            return os.path.join(d, f)
    return None


def ref(inst, midi, art="long", layer=None):
    p = ref_path(inst, midi, art, layer)
    if p is None:
        return None
    x, sr = sf.read(p, dtype="float64")
    assert sr == SR
    x = x.mean(1) if x.ndim == 2 else x
    return x[int(LEAD * SR):]


sys.path.insert(0, os.path.join(HERE, ".."))
import db_error


def ref_stereo(inst, midi, art="long", layer=None):
    """The reference as recorded (both channels), for tools/db_error.py."""
    x, sr = sf.read(ref_path(inst, midi, art, layer), dtype="float64")
    return x[int(LEAD * SR):]


def notes(inst, art="long"):
    return [m for m in NOTES[inst] if ref_path(inst, m, art) is not None]


def render(inst, midis, seeds=(0.37, 0.71, 0.13), art="long", size=None, size_level=False, binary=None):
    """{midi: [take per seed]} from the engine."""
    out = {}
    with tempfile.TemporaryDirectory() as d:
        held = HELD if art == "long" else 0.25
        cmd = [binary or SOLO_RENDER, d, str(size or SIZE[inst]), "1" if art == "pizz" else "0", str(held), str(SECONDS[art]),
               ",".join(str(s) for s in seeds), ",".join(str(m) for m in midis), "1" if size_level else "0"]
        subprocess.run(cmd, check=True)
        for m in midis:
            out[m] = [np.fromfile(os.path.join(d, "%d_%d.f32" % (m, k)), np.float32).astype(np.float64) for k in range(len(seeds))]
    return out


def f0(midi):
    return 440.0 * 2 ** ((midi - 69) / 12)


def score(inst, art="long", seeds=(0.37, 0.71, 0.13), takes=None, midis=None):
    """{midi: mean look.dist over the takes} (long notes: look.py with held 3)."""
    import look
    midis = midis or notes(inst, art)
    takes = takes or render(inst, midis, seeds, art)
    res = {}
    for m in midis:
        r = ref(inst, m, art)
        ds = [look.dist(r, y[:len(r)], f0(m), held=HELD) for y in takes[m]]
        res[m] = {k: float(np.mean([d[k] for d in ds])) for k in ds[0]}
        if art == "long":   # (2026-12-07, round 4: tools/db_error.py's mean dB from Spitfire at each instant, to 0.6 s after the let-go)
            rs = ref_stereo(inst, m, art)
            res[m]["db"] = float(np.mean([db_error.error(rs, y, 0.0, HELD + 0.6)["mean"] for y in takes[m]]))
    return res


TERMS = ("sustain", "wobble", "attack", "release", "plevel", "vibam", "slow", "total", "db")


def summary(res):
    return {k: float(np.mean([r[k] for r in res.values()])) for k in TERMS}


if __name__ == "__main__":
    if sys.argv[1] == "score":
        inst = sys.argv[2]
        art = sys.argv[3] if len(sys.argv) > 3 else "long"
        res = score(inst, art)
        for m, r in res.items():
            print(m, " ".join("%s %.2f" % (k, r[k]) for k in TERMS))
        print("MEAN", " ".join("%s %.3f" % (k, v) for k, v in summary(res).items()))

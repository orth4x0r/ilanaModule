"""The three targets: reference notes, MIDI, slot layout and our render knobs."""
import os
import numpy as np
import soundfile as sf

REF = "/mnt/project-files/ilanasynth/references/"
SPITFIRE = "/mnt/project-files/piano test spitfire.wav"
BASE = "master_clip=0,f1_drive=1,master=-18,osc1_level=0.2,osc2_on=0,sub_on=0,amp_velocity=0"

SETS = {
    # Ample Guitar M, 45 notes x 5 velocities, 1 s hold, 7 s slots (onset 4 s into the render)
    "steel": dict(midi=REF + "guitar-ample/ample-guitar-all-notes.mid", order=REF + "guitar-ample/order.csv",
                  dirs=[REF + "guitar-ample/notes", REF + "guitar-ample/notes-cycle2"], hold=1.0, slot=7.0, sr=48000,
                  knobs="osc1_excite=15,osc1_string_damp=0,osc1_string_decay=0.5,osc1_string_stiffness=0.5,"
                        "osc1_hammer_hard=0.5,osc1_damper=0.5,amp_release=4"),
    # Ableton Upright (dry), 88 notes x 5 velocities, 6 s hold, 9 s slots
    "upright": dict(midi=REF + "piano-upright/upright-5vel.mid", order=REF + "piano-upright/upright-5vel-order.csv",
                    dirs=[REF + "piano-upright/dry-notes"], hold=6.0, slot=9.0, sr=48000,
                    knobs="osc1_excite=16,osc1_string_damp=0,osc1_string_decay=0.5,osc1_string_stiffness=0.5,"
                          "osc1_hammer_hard=0.5,osc1_damper=0.5,amp_release=4"),
    # Spitfire grand, 88 notes x 20/60/124 velocity-major, 6 s hold, 7 s slots, 44.1 kHz
    "grand": dict(midi="grand.mid", order=None, dirs=None, hold=6.0, slot=7.0, sr=44100,
                  knobs="osc1_excite=11,osc1_string_damp=0,osc1_string_decay=0.5,osc1_string_stiffness=0.5,"
                        "osc1_hammer_hard=0.5,osc1_damper=0.35"),
}


def grand_order():
    return [(n, v, i * 7.0) for i, (v, n) in enumerate((v, n) for v in (20, 60, 124) for n in range(21, 109))]


def order(name):
    s = SETS[name]
    if s["order"] is None:
        return grand_order()
    rows = [l.strip().split(",") for l in open(s["order"]).read().split("\n")[1:] if l.strip()]
    return [(int(a), int(b), float(c)) for a, b, c in rows]


NAMES = "C Cs D Ds E F Fs G Gs A As B".split()


def fname(n, v):
    return "%s%d_%d_v%03d.wav" % (NAMES[n % 12], n // 12 - 1, n, v)


_big = {}


def ref_note(name, n, v, start, take=0):
    s = SETS[name]
    if name == "grand":
        if "g" not in _big:
            _big["g"] = sf.read(SPITFIRE, dtype="float32")[0]
        x = _big["g"]
        a = int(start * s["sr"])
        return x[a:a + int(s["slot"] * s["sr"])]
    p = os.path.join(s["dirs"][take], fname(n, v))
    return sf.read(p, dtype="float32")[0] if os.path.exists(p) else None

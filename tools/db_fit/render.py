"""Render a set's MIDI through ilanaMidiRender with the set's knobs (+ extra
ILANA_SET pairs) into out/<tag>.wav.   render.py SET TAG [extra]"""
import os, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sets import SETS, BASE, grand_order
import mido

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")


def grand_mid(path):
    mf = mido.MidiFile(ticks_per_beat=480)
    tr = mido.MidiTrack(); mf.tracks.append(tr)
    tr.append(mido.MetaMessage("set_tempo", tempo=500000))
    t = 0
    for n, v, st in grand_order():
        on = int(round(st * 960)); off = int(round((st + 6.0) * 960))
        tr.append(mido.Message("note_on", note=n, velocity=v, time=on - t)); t = on
        tr.append(mido.Message("note_off", note=n, velocity=0, time=off - t)); t = off
    tr.append(mido.Message("note_off", note=60, velocity=0, time=960 * 2))
    mf.save(path)


def render(name, tag, extra=""):
    s = SETS[name]
    os.makedirs("out", exist_ok=True)
    mid = s["midi"]
    if name == "grand":
        mid = os.path.abspath("out/grand.mid")
        if not os.path.exists(mid):
            grand_mid(mid)
    knobs = BASE + "," + s["knobs"] + ("," + extra if extra else "")
    env = dict(os.environ, ILANA_SET=knobs)
    exe = os.environ.get("ILANA_RENDER", os.path.join(ROOT, "build/ilanaMidiRender_artefacts/Release/ilanaMidiRender"))
    out = os.path.abspath("out/%s-%s.wav" % (name, tag))
    subprocess.run([exe, mid, out, "init-modal", str(s["sr"]), "512"], env=env, check=True, stdout=subprocess.DEVNULL)
    return out


if __name__ == "__main__":
    print(render(sys.argv[1], sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else ""))

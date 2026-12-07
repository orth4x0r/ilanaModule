"""A/B clips for the Spitfire Solo Strings refit: per instrument and articulation one file with, for each
of four notes, Spitfire, the new engine and the old engine (in that order, 0.4 s apart), each scaled to
the same loudness (held notes 0.5-2.8 s, plucks 0-1 s). Engine renders: the engine alone at the
Physical card's defaults, one take (solo_render.cpp).

  python3 solo_ab.py OUTDIR NEW_RENDERER OLD_RENDERER
"""
import os
import sys
import numpy as np
import soundfile as sf

import solo

PICK = {"violin": (62, 69, 76, 86), "viola": (53, 60, 67, 76), "cello": (40, 48, 57, 67), "bass": (28, 33, 40, 47)}
SR = solo.SR


def level(x, art):
    a, b = (0.5, 2.8) if art == "long" else (0.0, 1.0)
    return np.sqrt(np.mean(x[int(a * SR):int(b * SR)] ** 2)) + 1e-12


def main(out, new, old):
    os.makedirs(out, exist_ok=True)
    for art in ("long", "pizz"):
        for inst, notes in PICK.items():
            seconds = 4.7 if art == "long" else 2.2
            takes = {}
            for name, binary in (("new", new), ("old", old)):
                takes[name] = solo.render(inst, list(notes), (0.37,), art, binary=binary)
            parts = []
            for m in notes:
                ref = solo.ref(inst, m, art)
                clips = [ref[:int(seconds * SR)], takes["new"][m][0][:int(seconds * SR)], takes["old"][m][0][:int(seconds * SR)]]
                target = level(clips[0], art)
                for c in clips:
                    c = c * (target / level(c, art))
                    fade = np.ones(len(c))
                    fade[-2400:] = np.linspace(1, 0, 2400)
                    parts += [c * fade, np.zeros(int(0.4 * SR))]
            y = np.concatenate(parts)
            y *= 0.5 / np.abs(y).max()
            sf.write(os.path.join(out, "%s-%s.flac" % (inst, art)), y, SR, subtype="PCM_24")


if __name__ == "__main__":
    main(*sys.argv[1:4])

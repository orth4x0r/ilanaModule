#!/usr/bin/env python3
"""Probe patches for calibrating the Vital import (tools/vital_ab.py scores
them). Each probe is Vital's default patch (every value from
src/vitalimport/VitalParams.h) with a few settings changed, so one
conversion at a time can be measured against Vital itself.

  tools/vital_probe.py <template.vital> <out folder> <name> key=value [key=value ...]
  tools/vital_probe.py <template.vital> <out folder> --sweep <name> <key> v1,v2,... [key=value ...]

The template gives the wavetables, LFO shapes and sample (Vital's Init saw
is a good one). Writes <out>/<name>.vital and appends its path to
<out>/list.txt.
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def defaults():
    text = open(os.path.join(HERE, "..", "src", "vitalimport", "VitalParams.h")).read()
    out = {}
    for m in re.finditer(r'\{ "(\w+)", (-?[\d.e+-]+)f, (-?[\d.e+-]+)f, (-?[\d.e+-]+)f,', text):
        out[m.group(1)] = float(m.group(4))
    return out


def make(template, folder, name, overrides):
    t = json.load(open(template))
    s = defaults()
    # Vital's default patch: osc 1 on into filter 1 (off), no effects.
    s["osc_1_on"] = 1.0
    routes = []
    for k, v in overrides.items():
        if k.startswith("route"):
            routes.append(v.split(":"))
        else:
            s[k] = float(v)
    s["wavetables"] = t["settings"]["wavetables"]
    s["lfos"] = t["settings"]["lfos"]
    s["sample"] = t["settings"]["sample"]
    mods = [{"source": "", "destination": ""} for _ in range(64)]
    for i, r in enumerate(routes):
        mods[i] = {"source": r[0], "destination": r[1]}
        s[f"modulation_{i + 1}_amount"] = float(r[2])
        s[f"modulation_{i + 1}_bipolar"] = float(r[3]) if len(r) > 3 else 0.0
    s["modulations"] = mods
    data = {"author": "", "comments": "", "macro1": "", "macro2": "", "macro3": "", "macro4": "",
            "preset_name": name, "preset_style": "", "synth_version": "1.0.7", "settings": s}
    os.makedirs(folder, exist_ok=True)
    path = os.path.join(folder, name + ".vital")
    json.dump(data, open(path, "w"))
    with open(os.path.join(folder, "list.txt"), "a") as f:
        f.write(os.path.abspath(path) + "\n")


def parse(pairs):
    out = {}
    routes = []
    for p in pairs:
        k, v = p.split("=", 1)
        out[k] = v
    return out


def main():
    a = sys.argv[1:]
    template, folder = a[0], a[1]
    if a[2] == "--sweep":
        name, key, values = a[3], a[4], a[5].split(",")
        rest = parse(a[6:])
        for v in values:
            o = dict(rest)
            o[key] = v
            make(template, folder, f"{name}_{v}", o)
    else:
        make(template, folder, a[2], parse(a[3:]))


if __name__ == "__main__":
    main()

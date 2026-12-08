"""Read and write the Modal Piano table format, versions 5 and 6 (the ones
tools/build_modal_guitar.py writes: modelled pluck, no attack samples), so a
built table can be corrected in place (correct.py) without rebuilding."""
import struct
import numpy as np

NB = 6  # noise bands (build_modal_piano.NOISE_BANDS)
NOISE_BANDS = [(0, 500), (500, 1000), (1000, 2000), (2000, 4000), (4000, 8000), (8000, 16000)]


class Reader:
    def __init__(self, b):
        self.b, self.p = b, 0

    def take(self, fmt):
        v = struct.unpack_from(fmt, self.b, self.p)
        self.p += struct.calcsize(fmt)
        return v

    def i16(self, n):
        a = np.frombuffer(self.b, "<i2", n, self.p).astype(np.float64)
        self.p += 2 * n
        return a


def load(path):
    r = Reader(open(path, "rb").read())
    assert r.b[:4] == b"IMPT"
    r.p = 4
    ver, count, nt, rate = r.take("<HHHf")
    assert ver in (4, 5, 6), "table version %d not handled" % ver
    t = dict(version=ver, rate=rate, times=np.array(r.take("<%df" % nt)), entries=[])
    if ver == 6:
        nrt, nrb = r.take("<HH")
        t["rtimes"] = np.array(r.take("<%df" % nrt))
        t["rbands"] = np.array(r.take("<%df" % nrb))
    for _ in range(count):
        e = {}
        e["note"], e["vel"], n, att = r.take("<HHHI")
        (e["ascale"],) = r.take("<f")
        e["ratios"] = np.array(r.take("<%df" % n))
        e["levels"] = r.i16(n * nt).reshape(n, nt) / 64
        e["attack"] = r.i16(att)
        (m,) = r.take("<H")
        e["modes"] = np.array(r.take("<%df" % m))
        e["mlevels"] = r.i16(m * nt).reshape(m, nt) / 64
        (k,) = r.take("<H")
        e["nlevels"] = r.i16(k * nt).reshape(k, nt) / 64
        (e["rscale"],) = r.take("<f")
        e["attackR"] = r.i16(att)
        e["pbal"], e["pph"] = r.i16(n), r.i16(n)
        e["mbal"], e["mph"] = r.i16(m), r.i16(m)
        if ver < 5:
            t["entries"].append(e)
            continue
        e["start"], e["rise"] = r.take("<ff")
        e["pphase"], e["mphase"] = r.i16(n), r.i16(m)
        e["burst"] = np.array(r.take("<%df" % NB))
        e["fall"] = np.array(r.take("<%df" % NB))
        if ver == 6:
            e["drop"] = r.i16(len(t["rbands"]) * len(t["rtimes"])).reshape(len(t["rbands"]), len(t["rtimes"])) / 64
            e["koff"] = np.array(r.take("<%df" % NB))
            e["kfall"] = np.array(r.take("<%df" % NB))
        t["entries"].append(e)
    assert r.p == len(r.b), (r.p, len(r.b))
    return t


def q64(a):
    return np.clip(np.round(np.asarray(a) * 64), -32768, 32767).astype("<i2").tobytes()


def raw16(a):
    return np.asarray(a).astype("<i2").tobytes()


def save(t, path):
    out = bytearray(b"IMPT")
    nt = len(t["times"])
    out += struct.pack("<HHHf", t["version"], len(t["entries"]), nt, t["rate"])
    out += struct.pack("<%df" % nt, *t["times"])
    if t["version"] == 6:
        out += struct.pack("<HH", len(t["rtimes"]), len(t["rbands"]))
        out += struct.pack("<%df" % len(t["rtimes"]), *t["rtimes"])
        out += struct.pack("<%df" % len(t["rbands"]), *t["rbands"])
    for e in t["entries"]:
        n, m = len(e["ratios"]), len(e["modes"])
        out += struct.pack("<HHHI", e["note"], e["vel"], n, len(e["attack"]))
        out += struct.pack("<f", e["ascale"])
        out += struct.pack("<%df" % n, *e["ratios"])
        out += q64(e["levels"])
        out += raw16(e["attack"])
        out += struct.pack("<H", m) + struct.pack("<%df" % m, *e["modes"])
        out += q64(e["mlevels"])
        out += struct.pack("<H", NB) + q64(e["nlevels"])
        out += struct.pack("<f", e["rscale"]) + raw16(e["attackR"])
        out += raw16(e["pbal"]) + raw16(e["pph"]) + raw16(e["mbal"]) + raw16(e["mph"])
        if t["version"] < 5:
            continue
        out += struct.pack("<ff", e["start"], e["rise"])
        out += raw16(e["pphase"]) + raw16(e["mphase"])
        out += struct.pack("<%df" % NB, *e["burst"]) + struct.pack("<%df" % NB, *e["fall"])
        if t["version"] == 6:
            out += q64(e["drop"])
            out += struct.pack("<%df" % NB, *e["koff"]) + struct.pack("<%df" % NB, *e["kfall"])
    open(path, "wb").write(out)


if __name__ == "__main__":
    import sys, hashlib
    t = load(sys.argv[1])
    save(t, "/tmp/roundtrip.bin")
    a, b = open(sys.argv[1], "rb").read(), open("/tmp/roundtrip.bin", "rb").read()
    print("version", t["version"], len(t["entries"]), "entries; round trip identical:", a == b)

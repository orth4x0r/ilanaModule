import struct, re, json, cbor2, zstandard
def juce_b64(t):
    n, rest = t.strip().split('.', 1); n = int(n)
    table = ".ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+"
    acc = 0
    for i, ch in enumerate(rest): acc |= table.index(ch) << (6 * i)
    return acc.to_bytes((len(rest) * 6 + 7) // 8, 'little')[:n]
def dec(buf):
    off = 9; jlen, _ = struct.unpack_from('<II', buf, off); off += 8
    meta = json.loads(buf[off:off + jlen]); off += jlen
    clen, ver = struct.unpack_from('<II', buf, off); off += 8
    return meta, cbor2.loads(zstandard.ZstdDecompressor().decompress(buf[off:], max_output_size=clen))
def init_data(path='/tmp/ext/probe/init.bin'):
    b = open(path, 'rb').read()
    mag, n = struct.unpack_from('<II', b, 0)
    x = b[8:8 + n].decode('utf8', 'replace')
    m = re.search('<IComponent>([^<]*)</IComponent>', x)
    return dec(juce_b64(m.group(1)))[1]

"""Find embedded (inlined) dir headers in a decompressed milo stream.

usage: miloscan.py <file.milo_xbox>
Prints each header's offset, milo rev, dir class, name, object count and a type histogram.
"""
import collections
import re
import struct
import sys
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import miloinfo  # noqa: E402

DIR_CLASSES = (b"WorldDir", b"RndDir", b"ObjectDir", b"Character", b"BandCharacter",
               b"PanelDir", b"CharClipSet", b"SynthDir", b"LightTarget", b"WorldInstance",
               b"OutfitConfig", b"BandCamShot", b"LayerDir", b"UILabelDir", b"BandCrowdMeterDir")


def scan(d):
    out = []
    pat = re.compile(rb"\x00\x00\x00[\x18-\x20]\x00\x00\x00[\x06-\x14](" + b"|".join(DIR_CLASSES) + rb")")
    for m in pat.finditer(d):
        p = m.start()
        rev = struct.unpack_from(">I", d, p)[0]
        r = miloinfo.R(d)
        r.p = p + 4
        try:
            cls = r.s()
            if cls.encode() not in DIR_CLASSES:
                continue
            name = r.s()
            if not name or len(name) > 80:
                continue
            a, b = r.u32(), r.u32()
            n = r.u32()
            if n > 20000:
                continue
            objs = [(r.s(), r.s()) for _ in range(n)]
        except Exception:
            continue
        out.append((p, rev, cls, name, n, collections.Counter(t for t, _ in objs), r.p))
    return out


def main():
    _, d = miloinfo.decompress(open(sys.argv[1], "rb").read())
    print(f"{len(d)} bytes")
    for p, rev, cls, name, n, c, end in scan(d):
        top = ", ".join(f"{t}:{k}" for t, k in c.most_common(8))
        print(f"@{p:9d} v{rev} {cls:10s} {name:34s} objs {n:4d}  {top}")


if __name__ == "__main__":
    main()

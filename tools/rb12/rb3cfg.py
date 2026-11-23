"""The colours and MatSwaps of an RB3 (rev 0x1B) OutfitConfig, per OutfitConfig::Load.

usage: rb3cfg.py <rb3 outfit milo> [...]
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import outfitmilo  # noqa: E402


def rstr(b, p):
    n = struct.unpack_from(">I", b, p)[0]
    return b[p + 4:p + 4 + n].decode("latin1"), p + 4 + n


def parse(b):
    rev = struct.unpack_from(">I", b, 0)[0]
    p = 4
    orev = struct.unpack_from(">I", b, p)[0]  # Hmx::Object: rev 2, type, props (none)
    p += 4
    typ, p = rstr(b, p)
    p += 4 + 1  # props: none, and a byte (as RB3 writes it)
    if orev != 2:
        raise ValueError(f"object rev {orev}")
    colors = struct.unpack_from(">3i", b, p)
    p += 12
    n = struct.unpack_from(">I", b, p)[0]
    p += 4
    swaps = []
    for _ in range(n):
        s = {}
        for k in ("mat", "resource_mat", "diffuse", "interp", "mask", "pal1"):
            s[k], p = rstr(b, p)
        s["opt1"] = struct.unpack_from(">i", b, p)[0]
        p += 4
        s["pal2"], p = rstr(b, p)
        s["opt2"] = struct.unpack_from(">i", b, p)[0]
        p += 4
        t = struct.unpack_from(">I", b, p)[0]
        p += 4
        s["textures"] = []
        for _ in range(t):
            x, p = rstr(b, p)
            s["textures"].append(x)
        swaps.append(s)
    return rev, typ, colors, swaps, p


def main():
    for path in sys.argv[1:]:
        o = outfitmilo.load(path)
        for t, nm, b in o.objs:
            if t == "OutfitConfig":
                rev, typ, colors, swaps, p = parse(b)
                print(os.path.basename(path), nm, hex(rev), repr(typ), colors, f"(swaps end at {p} of {len(b)})")
                for s in swaps:
                    print("   ", s)
        print("   texs:", [(nm, len(b)) for t, nm, b in o.objs if t == "Tex"])
        print("   mats:", [nm for t, nm, b in o.objs if t == "Mat"])


if __name__ == "__main__":
    main()

"""Each garment.ITEMS item's RB2 colour setup: OutfitConfig colour options (rev 3: per option,
material -> primary/secondary palette, textures) and the item props' two_color_mask textures."""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import garment  # noqa: E402


def rstr(b, p):
    n = struct.unpack_from(">I", b, p)[0]
    return b[p + 4:p + 4 + n].decode(), p + 4 + n


def old_config(b):
    """[(color index, [(mat, primary, secondary, [texs])])] of a rev-3 OutfitConfig."""
    p = 4
    p += 4  # Object rev
    _, p = rstr(b, p)  # type
    p += 4 + 1  # props (none) ... layout as RB2 writes it
    p += 0
    n = struct.unpack_from(">I", b, p)[0]
    p += 4
    out = []
    for _ in range(n):
        idx = struct.unpack_from(">I", b, p)[0]
        p += 4
        m = struct.unpack_from(">I", b, p)[0]
        p += 4
        opts = []
        for _ in range(m):
            mat, p = rstr(b, p)
            pri, p = rstr(b, p)
            sec, p = rstr(b, p)
            t = struct.unpack_from(">I", b, p)[0]
            p += 4
            texs = []
            for _ in range(t):
                s, p = rstr(b, p)
                texs.append(s)
            opts.append((mat, pri, sec, texs))
        out.append((idx, opts))
    return out


def main():
    ext = sys.argv[1]
    for item, (g, cat, _, _) in garment.ITEMS.items():
        src = os.path.join(ext, "x_rb2", "char", g, "outfits", cat, "gen", item + ".milo_xbox")
        _, _, _, dd, objs = garment.objects(src)
        masks = [m.decode() for m in re.findall(rb"two_color_mask\x00*.{0,8}?([A-Za-z0-9_]+\.tex)", dd, re.S)]
        for t, nm, b in objs:
            if t == "OutfitConfig":
                try:
                    cfg = old_config(b)
                except Exception as e:  # noqa: BLE001
                    cfg = f"unparsed {e}"
                print(f"{item:30s} {cfg} masks {masks}")


if __name__ == "__main__":
    main()

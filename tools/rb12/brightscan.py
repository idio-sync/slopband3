"""Score tour screenshots for white/blown-out areas (HUD region masked off roughly).

usage: brightscan.py <screenshots dir> <venue list> <tag> [<old tag or ''>]
Per shot: white = share of pixels with all channels >= 245; clip = share with any channel
>= 254 and saturation high (banded colour clipping). Prints venues sorted by worst shot.
"""
import os
import sys

import numpy as np
from PIL import Image


def score(path):
    a = np.asarray(Image.open(path).convert("RGB").resize((400, 225)), np.int16)
    m = np.ones(a.shape[:2], bool)
    m[:, 115:285] = False          # the track
    m[:40, :] = False              # lyrics
    m[40:95, 250:] = False         # song info / score
    p = a[m]
    white = float((p.min(1) >= 245).mean())
    mx, mn = p.max(1), p.min(1)
    clip = float(((mx >= 254) & (mx - mn > 80)).mean())
    return white, clip


def main():
    shots, lst, tag = sys.argv[1:4]
    old = sys.argv[4] if len(sys.argv) > 4 else None
    rows = []
    for v in [x.strip() for x in open(lst) if x.strip()]:
        for k in "bcd":        # a = the song intro's black-and-white shot
            f = os.path.join(shots, f"tour-{v}{tag}-{k}.png")
            if not os.path.exists(f):
                continue
            w, c = score(f)
            o = ""
            if old is not None:
                fo = os.path.join(shots, f"tour-{v}{old}-{k}.png")
                if os.path.exists(fo):
                    ow, oc = score(fo)
                    o = f"   before white {ow:.3f} clip {oc:.3f}"
            rows.append((max(w, c), v, k, w, c, o))
    for r in sorted(rows, reverse=True)[:40]:
        print(f"{r[1]:20s} {r[2]}  white {r[3]:.3f}  clip {r[4]:.3f}{r[5]}")


if __name__ == "__main__":
    main()

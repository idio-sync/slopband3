"""Forced pass of all16.txt in a theater vs the arena_01 control frames already captured.

usage: compare16.py <venue> <game log> [--grid out.png]
Frames cp-h_<venue>-k: k < 294 = fsbs.txt order, control cp-ba01-k; k >= 294 = the five extra-pass
shots, control cp-ca01-{0,1,127,128,129}. Prints shots flat (>=.95) in the venue: '*' = control
not flat (<.90, a candidate), ' ' = control flat too. Also counts frames whose active shot (CUR) wasn't
the forced one.
"""
import os
import sys

from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import camscan  # noqa: E402

venue, log = sys.argv[1:3]
names = open(os.path.join(camscan.HERE, "all16.txt")).read().split()
EXTRA_CTL = [0, 1, 127, 128, 129]
curs = [(t, n) for t, k, n in camscan.cur_lines(log) if k == "CUR"]


def ctl_path(k):
    return os.path.join(camscan.SHOTS, f"cp-ba01-{k:03d}.png" if k < 294 else f"cp-ca01-{EXTRA_CTL[k - 294]:03d}.png")


rows, notcur, missing = [], 0, 0
for k, n in enumerate(names):
    p = os.path.join(camscan.SHOTS, f"cp-h_{venue}-{k:03d}.png")
    if not os.path.exists(p):
        missing += 1
        continue
    mt = os.path.getmtime(p)
    b = [x for t, x in curs if t <= mt - 0.05]
    if not b or b[-1] != n:
        notcur += 1
    fl, dk = camscan.score(p)
    if fl >= 0.95:
        c = camscan.score(ctl_path(k))
        rows.append((k, n, fl, dk, c[0], p))
        print(f"{'*' if c[0] < 0.90 else ' '} {k:03d} {n:30s} f{fl:.2f} d{dk:.2f}  ctl f{c[0]:.2f}")
print(f"# {venue}: flagged {len(rows)}, candidates {sum(1 for r in rows if r[4] < .9)}, not-current {notcur}, missing {missing}")
if "--grid" in sys.argv and rows:
    out = sys.argv[sys.argv.index("--grid") + 1]
    W, H = 240, 135
    img = Image.new("RGB", (170 + 2 * W, H * len(rows)), (30, 30, 30))
    d = ImageDraw.Draw(img)
    for i, (k, n, fl, dk, cf, p) in enumerate(rows):
        d.text((2, i * H + 60), f"{k:03d} {n[:-5]}", fill=(255, 255, 0))
        img.paste(Image.open(ctl_path(k)).convert("RGB").resize((W, H)), (170, i * H))
        img.paste(Image.open(p).convert("RGB").resize((W, H)), (170 + W, i * H))
    img.save(out)

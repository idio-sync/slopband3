"""Map camprobe screenshots to the active shot and score how flat (solid colour / black) each is.

usage: camscan.py <tag> [--all]
Per screenshot: flat = share of non-HUD pixels within 14 levels of the median colour,
dark = share with max channel < 16. Prints flagged frames (flat > .8 or dark > .8) and a
per-shot summary (frames seen, worst flat, worst dark).
"""
import os as _os
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_REPO = _os.path.abspath(_os.path.join(_HERE, '..', '..', '..'))
_PROBE = _os.environ.get('RB12_PROBE', _os.path.join(_REPO, 'out', 'rb12_probe'))
_EXTRACT = _os.environ.get('RB12_EXTRACT', '')  # extract root with x_rb1, x_rb2, x_rb3
import collections
import datetime
import os
import re
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SHOTS = _os.path.join(_REPO, 'out', 'build', 'win-amd64-release', 'screenshots')


def score(path):
    a = np.asarray(Image.open(path).convert("RGB").resize((400, 225)), np.int16)
    m = np.ones(a.shape[:2], bool)
    m[:, 115:285] = False          # the track
    m[:40, :] = False              # lyrics
    m[40:95, 250:] = False         # song info / score
    m[:, :25] = False              # overdrive meter
    p = a[m]
    med = np.median(p, 0)
    flat = float((np.abs(p - med).max(1) <= 14).mean())
    dark = float((p.max(1) < 16).mean())
    # the upper half alone: a wide shot's black crowd fills the bottom, a wall fills it all
    t = a[40:120][m[40:120]]
    flat_top = float((np.abs(t - np.median(t, 0)).max(1) <= 14).mean())
    return max(flat, flat_top), dark


def cur_lines(log):
    out = []
    for line in open(log, encoding="utf-8", errors="replace"):
        m = re.match(r"\[(\d+-\d+-\d+ \d+:\d+:\d+\.\d+)\].*print_debug: (CUR|FORCE) (\S+)", line)
        if m:
            t = datetime.datetime.strptime(m.group(1), "%Y-%m-%d %H:%M:%S.%f").timestamp()
            out.append((t, m.group(2), m.group(3)))
    return out


def main():
    tag = sys.argv[1]
    log = cur_lines(os.environ.get("CAMLOG") or os.path.join(HERE, "runs", f"{tag}.log"))
    curs = [(t, n) for t, k, n in log if k == "CUR"]
    files = sorted(f for f in os.listdir(SHOTS) if re.fullmatch(rf"cp-{re.escape(tag)}-\d+\.png", f))
    per = collections.defaultdict(list)
    for f in files:
        p = os.path.join(SHOTS, f)
        mt = os.path.getmtime(p)
        before = [n for t, n in curs if t <= mt - 0.05]
        shot = before[-1] if before else "?"
        fl, dk = score(p)
        per[shot].append((fl, dk, f))
        if fl > .9 or dk > .9 or "--all" in sys.argv:
            print(f"{f}  {shot:40s} flat {fl:.2f} dark {dk:.2f}")
    print("--- per shot (frames, worst flat, worst dark, worst frame)")
    for shot, v in sorted(per.items(), key=lambda kv: -max(max(x[0], x[1]) for x in kv[1])):
        w = max(v, key=lambda x: max(x[0], x[1]))
        print(f"{shot:40s} {len(v):3d}  {w[0]:.2f} {w[1]:.2f}  {w[2]}")


if __name__ == "__main__":
    main()

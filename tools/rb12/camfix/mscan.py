"""3-frame forced check (camsession --multi) of mbs_<venue>.txt: shots with any solid-colour frame
(flat >= .95, dark < .5) or all three frames black (flat >= .95). usage: mscan.py <log> <venue...>"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import camscan  # noqa: E402

log = sys.argv[1]
curs = [(t, n) for t, k, n in camscan.cur_lines(log) if k == "CUR"]
for v in sys.argv[2:]:
    names = open(f"mbs_{v}.txt").read().split()
    solid, black, notcur = [], [], 0
    for k, n in enumerate(names):
        sc = []
        for s in "abc":
            p = os.path.join(camscan.SHOTS, f"cp-mb_{v}-{k:03d}{s}.png")
            mt = os.path.getmtime(p)
            b = [x for t, x in curs if t <= mt - 0.05]
            notcur += not b or b[-1] != n
            sc.append(camscan.score(p))
        if any(f >= .95 and d < .5 for f, d in sc):
            solid.append(n)
        elif all(f >= .95 for f, d in sc):
            black.append(n)
    print(f"{v}\tsolid {solid}\tall-black {black}\tnot-current {notcur}")

"""Score a forced-shot run: frame k = k-th name of the list. usage: forcescan.py <list> <tag> [thr]  env CAMLOG"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import camscan
names = open(sys.argv[1]).read().split()
tag = sys.argv[2]
thr = float(sys.argv[3]) if len(sys.argv) > 3 else 0.95
curs = [(t, n) for t, k, n in camscan.cur_lines(os.environ["CAMLOG"]) if k == "CUR"]
bad = []
notcur = 0
for k, n in enumerate(names):
    p = os.path.join(camscan.SHOTS, f"cp-{tag}-{k:03d}.png")
    mt = os.path.getmtime(p)
    before = [x for t, x in curs if t <= mt - 0.05]
    cur = before[-1] if before else "?"
    fl, dk = camscan.score(p)
    if cur != n:
        notcur += 1
    if fl >= thr:
        bad.append(n)
        print(f"{k:03d} {n:28s} flat {fl:.2f} dark {dk:.2f} {'' if cur == n else 'CUR ' + cur}")
print("not current:", notcur, "flagged:", len(bad))

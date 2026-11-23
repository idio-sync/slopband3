"""Compare forced-shot runs against a control: shots flat (>=thr) in a venue but not in the control.
usage: compare.py <list> <control tag> <tag> [tag ...]   env CAMLOG"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import camscan
names = open(sys.argv[1]).read().split()
ctl, tags = sys.argv[2], sys.argv[3:]
THR, CTL_OK = 0.95, 0.90
def sc(tag, k):
    return camscan.score(os.path.join(camscan.SHOTS, f"cp-{tag}-{k:03d}.png"))
res = {}
for k, n in enumerate(names):
    c = sc(ctl, k)
    row = [sc(t, k) for t in tags]
    if any(r[0] >= THR for r in row):
        flag = " " if c[0] >= CTL_OK else "*"
        print(f"{flag} {k:03d} {n:30s} ctl f{c[0]:.2f} d{c[1]:.2f} | " +
              " ".join(f"{t}:{'BAD' if r[0] >= THR else 'ok '}({r[0]:.2f},{r[1]:.2f})" for t, r in zip(tags, row)))

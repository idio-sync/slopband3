"""verify6.py for the clubs/arenas: per ccV_<venue> run, shots seen, switched-off shots seen,
solid-colour frames (flat >= .95, dark < .5) and black frames (flat >= .95, dark >= .5)."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", ".."))
import ccana  # noqa: E402
import shotfix  # noqa: E402

L = ccana.logs()
print("venue\tframes\tshots seen\tdisabled seen\tsolid\tblack")
for v in sys.argv[1:]:
    tag = f"ccV2_{v}" if ccana.scores(f"ccV2_{v}") else f"ccV_{v}"
    sc = ccana.scores(tag)
    t0 = min(r[0] for r in sc.values()) - 15
    t1 = max(r[0] for r in sc.values())
    seen = {n for t, n in ccana.curs(L[tag]) if t0 <= t <= t1}
    dis = sorted(seen & set(shotfix.DISABLE.get(v, ())))
    solid = sorted(f for f, r in sc.items() if r[1] >= .95 and r[2] < .5)
    black = [f for f, r in sc.items() if r[1] >= .95 and r[2] >= .5]
    print(f"{v}\t{len(sc)}\t{len(seen)}\t{dis or '-'}\t{solid or '-'}\t{len(black)}")

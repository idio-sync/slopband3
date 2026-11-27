"""Compare a GH3 skeleton's bind pose with RB3's rest skeleton (like tools/gh2/proportions.py).

usage: proportions.py [skeleton name ...] [--global <global.pak.xen>] [--skeleton <RB3 skeleton>]
                      [--out report.md]
       default: gh3_guitarist_axel

GH3 bones are named through tools/gh3/bone_map.json (each RB3 joint takes the first GH3 bone
mapped to it) and converted to Milo space (inches, Z up, facing +Y, left at -X).
"""
import argparse
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "gh2"))
import skeleton as gh3skel  # noqa: E402
from gh2gltf import DEFAULT_SKELETON  # noqa: E402


def _gh2_proportions():
    import importlib.util
    spec = importlib.util.spec_from_file_location(
        "gh2_proportions", os.path.join(HERE, "..", "gh2", "proportions.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


_p2 = _gh2_proportions()
CM, MEASURES, positions = _p2.CM, _p2.MEASURES, _p2.positions

EXTRA = [
    ("clavicle length L (clavicle to upperArm)",
     lambda p: float(np.linalg.norm(p["bone_L-clavicle.mesh"] - p["bone_L-upperArm.mesh"]))),
    ("head joint to eye height L (z)", lambda p: p["bone_L-eye.mesh"][2] - p["bone_head.mesh"][2]),
    ("head joint to eye forward L (y)", lambda p: p["bone_L-eye.mesh"][1] - p["bone_head.mesh"][1]),
    ("hand to index base L", lambda p: float(np.linalg.norm(p["bone_L-hand.mesh"] - p["bone_L-index01.mesh"]))),
]


def gh3_positions(sk):
    with open(os.path.join(HERE, "bone_map.json"), encoding="utf-8") as f:
        bm = json.load(f)
    out = {}
    for b in bm["bones"]:
        t = b["rb3"]
        k = int(b["key"], 16)
        if t and t not in out and k in sk.index:
            out[t] = sk.milo_pos(sk.index[k])
    return out


def table(name, g, r):
    rows = [f"### {name}", "", "| measure | GH3 (in) | RB3 (in) | GH3-RB3 (cm) | % |", "|---|---:|---:|---:|---:|"]
    for label, f in MEASURES + EXTRA:
        try:
            a, b = float(f(g)), float(f(r))
        except KeyError as e:
            rows.append(f"| {label} | missing {e} | | | |")
            continue
        diff = f"{a - b:+.1f} deg" if "deg" in label else f"{(a - b) * CM:+.1f}"
        pct = f"{(a - b) / b * 100:+.0f}%" if abs(b) > 1e-6 else ""
        rows.append(f"| {label} | {a:.1f} | {b:.1f} | {diff} | {pct} |")
    for side in ("L", "R"):
        k = f"bone_{side}-hand.mesh"
        if k in g:
            d = g[k] - r[k]
            rows.append(f"| {side} hand position (x, y, z) | ({g[k][0]:.1f}, {g[k][1]:.1f}, {g[k][2]:.1f}) | "
                        f"({r[k][0]:.1f}, {r[k][1]:.1f}, {r[k][2]:.1f}) | {np.linalg.norm(d) * CM:.1f} apart | |")
    return "\n".join(rows) + "\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("names", nargs="*", default=["gh3_guitarist_axel"])
    ap.add_argument("--global", dest="gpak", default=gh3skel.DEFAULT_GLOBAL)
    ap.add_argument("--skeleton", default=DEFAULT_SKELETON)
    ap.add_argument("--out")
    a = ap.parse_args()
    r = positions(a.skeleton)
    text = [table(n, gh3_positions(gh3skel.load(a.gpak, n)), r) for n in a.names]
    out = "\n".join(text)
    print(out)
    if a.out:
        with open(a.out, "w", encoding="utf-8") as f:
            f.write(out)


if __name__ == "__main__":
    main()

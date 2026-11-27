"""Compare a GH2 character's rest skeleton with RB3's (char/main/gen/skeleton.milo_xbox).

usage: proportions.py <outfit dir | milo path> [more ...] [--extract DIR] [--skeleton PATH]
                      [--out report.md]

Both are Milo space: Z up, facing +Y, character's left at -X. Milo units are about an
inch (RB3's skeleton stands ~73 units tall), so the cm column is units x 2.54. Values come
from the Trans objects' stored world matrices (checked consistent with their local chains).
"""
CM = 2.54
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import milo  # noqa: E402
from gh2gltf import DEFAULT_EXTRACT, DEFAULT_SKELETON, find_milo  # noqa: E402


def positions(path):
    """Trans world positions; GH2 characters are made relative to their root first."""
    d = milo.MiloDir(path)
    if d.version == 25:
        from gh2gltf import character_objects
        return {n: o["world"][3, :3] for n, o in character_objects(d).items() if o["class"] == "Trans"}
    return {n: d.get(n)["world"][3, :3] for n in d.names("Trans")}


def dist(p, a, b):
    return float(np.linalg.norm(p[a] - p[b]))


def arm_angle(p, side):
    """Upper arm angle below horizontal, degrees."""
    v = p[f"bone_{side}-foreArm.mesh"] - p[f"bone_{side}-upperArm.mesh"]
    return float(np.degrees(np.arcsin(-v[2] / np.linalg.norm(v))))


MEASURES = [
    ("pelvis height (z)", lambda p: p["bone_pelvis.mesh"][2]),
    ("neck height (z)", lambda p: p["bone_neck.mesh"][2]),
    ("head joint height (z)", lambda p: p["bone_head.mesh"][2]),
    ("pelvis to neck", lambda p: dist(p, "bone_pelvis.mesh", "bone_neck.mesh")),
    ("neck to head", lambda p: dist(p, "bone_neck.mesh", "bone_head.mesh")),
    ("shoulder width (upperArm L-R)", lambda p: dist(p, "bone_L-upperArm.mesh", "bone_R-upperArm.mesh")),
    ("clavicle width (L-R)", lambda p: dist(p, "bone_L-clavicle.mesh", "bone_R-clavicle.mesh")),
    ("hip width (thigh L-R)", lambda p: dist(p, "bone_L-thigh.mesh", "bone_R-thigh.mesh")),
    ("upper arm L", lambda p: dist(p, "bone_L-upperArm.mesh", "bone_L-foreArm.mesh")),
    ("upper arm R", lambda p: dist(p, "bone_R-upperArm.mesh", "bone_R-foreArm.mesh")),
    ("forearm L", lambda p: dist(p, "bone_L-foreArm.mesh", "bone_L-hand.mesh")),
    ("forearm R", lambda p: dist(p, "bone_R-foreArm.mesh", "bone_R-hand.mesh")),
    ("hand to middle finger tip joint L", lambda p: dist(p, "bone_L-hand.mesh", "bone_L-middlefinger03.mesh")),
    ("thigh L", lambda p: dist(p, "bone_L-thigh.mesh", "bone_L-knee.mesh")),
    ("thigh R", lambda p: dist(p, "bone_R-thigh.mesh", "bone_R-knee.mesh")),
    ("shin L", lambda p: dist(p, "bone_L-knee.mesh", "bone_L-ankle.mesh")),
    ("shin R", lambda p: dist(p, "bone_R-knee.mesh", "bone_R-ankle.mesh")),
    ("ankle height L (z)", lambda p: p["bone_L-ankle.mesh"][2]),
    ("ankle to toe L", lambda p: dist(p, "bone_L-ankle.mesh", "bone_L-toe.mesh")),
    ("upper arm angle below horizontal L (deg)", lambda p: arm_angle(p, "L")),
]


def table(name, g, r):
    rows = [f"### {name}", "", "| measure | GH2 (units) | RB3 (units) | GH2-RB3 (cm) | % |",
            "|---|---:|---:|---:|---:|"]
    for label, f in MEASURES:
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
    ap.add_argument("sources", nargs="+")
    ap.add_argument("--extract", default=DEFAULT_EXTRACT)
    ap.add_argument("--skeleton", default=DEFAULT_SKELETON)
    ap.add_argument("--out")
    a = ap.parse_args()
    r = positions(a.skeleton)
    text = []
    for s in a.sources:
        path = find_milo(s, a.extract)
        text.append(table(os.path.basename(path), positions(path), r))
    out = "\n".join(text)
    print(out)
    if a.out:
        with open(a.out, "w", encoding="utf-8") as f:
            f.write(out)


if __name__ == "__main__":
    main()

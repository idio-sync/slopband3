"""The leg region's edge stretch of the Guitar Hero characters in native view captures: the
in-game counterpart of tools/ghcheck/legcloth.py (coat tails, kilts, skirts and the trousers'
crotch tearing between the legs).

    python tools/ghvenue/venue_legs.py <closeups out_dir> [--label L] [--gen DIR] [--prefab-prefix P]

Reads the <out_dir>/<label>/<capture>.draws.json files venue_closeups.py wrote (native_view_replay
--dump-draws: each skinned draw's rest and skinned world positions and bone influences) and, per
GH character found, counts the leg region's edges stretched past 3x (and 2x) their rest length
against the mesh's median ratio, as char_inspect.h does for the whole mesh. Leg region: vertices
with at least 25% of their weight on the pelvis, spine1, thighs, knees, butts or cloth strands
(bone_hair_cloth_*), whose rest position lies between 24 in below the pelvis joint (the hems
just under the knees, not the boots) and 8 in above it. Writes
<out_dir>/legs_<label>.json and prints one line per capture and character, with the worst edge's
stretch, bones and mesh.
"""
import argparse
import glob
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import venue_closeups as vc  # noqa: E402
import venue_hair as vh  # noqa: E402

LEG = {"pelvis", "spine1", "L-thigh", "R-thigh", "L-knee", "R-knee", "L-butt", "R-butt"}
ABOVE_PELVIS = 8.0
BELOW_PELVIS = 24.0     # down to ~6 in under the knee joint: the hems, not the boots


def leg_stretch(char, faces_by_mesh):
    """{over3, over2, stretch, worst: [...], by_mesh: {mesh: over3}} of one character's draws."""
    pelvis_z = None
    for d, m in char["draws"]:
        names = [vc.bone_name(b) for b in m["bones"]]
        if "pelvis" in names:
            off = np.asarray(m["offsets"][names.index("pelvis")], float).reshape(4, 4)
            pelvis_z = float(np.linalg.inv(off)[3, 2])
            break
    out = {"over3": 0, "over2": 0, "stretch": 0.0, "by_mesh": {}, "worst": []}
    for d, m in char["draws"]:
        f = faces_by_mesh.get(m["mesh"])
        world = np.asarray(d["world"], float)
        rest = np.asarray(d["rest"], float)
        if f is None or not len(world) or f.max() >= len(world):
            continue
        inf = np.asarray(d["influences"], float)
        names = [vc.bone_name(b) for b in m["bones"]]
        leg_slot = np.array([n in LEG or n.startswith(vc.CLOTH) for n in names] + [False], bool)
        idx = np.clip(inf[:, :4].astype(int), -1, len(names))
        w = inf[:, 4:8].copy()
        w[:, 3] = 1 - w[:, :3].sum(1)
        legw = (np.where(leg_slot[idx], w, 0.0)).sum(1)
        vin = legw >= 0.25
        if pelvis_z is not None:
            vin &= (rest[:, 2] < pelvis_z + ABOVE_PELVIS) & (rest[:, 2] > pelvis_z - BELOW_PELVIS)
        e = np.unique(np.sort(np.concatenate([f[:, [0, 1]], f[:, [1, 2]], f[:, [2, 0]]]), 1), axis=0)
        r0 = np.linalg.norm(rest[e[:, 0]] - rest[e[:, 1]], axis=1)
        ok = r0 > 1e-10
        e, r0 = e[ok], r0[ok]
        ratio = np.linalg.norm(world[e[:, 0]] - world[e[:, 1]], axis=1) / r0
        med = float(np.median(ratio)) or 1.0
        ratio /= med
        on = vin[e].any(1)
        if not on.any():
            continue
        rr = ratio[on]
        n3 = int((rr > 3).sum())
        out["over3"] += n3
        out["over2"] += int((rr > 2).sum())
        out["by_mesh"][m["mesh"]] = n3
        for k in np.argsort(-rr)[:3]:
            a, b = e[on][k]
            dom = lambda v: names[int(idx[v, np.argmax(w[v])])] if 0 <= idx[v, np.argmax(w[v])] < len(names) else "?"
            out["worst"].append({"stretch": round(float(rr[k]), 2), "mesh": m["mesh"], "bones": [dom(a), dom(b)],
                                 "at": [round(float(x), 1) for x in world[a]]})
        out["stretch"] = max(out["stretch"], float(rr.max()))
    out["worst"].sort(key=lambda x: -x["stretch"])
    out["worst"] = out["worst"][:6]
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("--label", default="venue")
    ap.add_argument("--gen", default=vc.DEFAULT_GEN)
    ap.add_argument("--prefab-prefix", default="prefab_gh")
    a = ap.parse_args()
    meshes = vc.milo_index(a.gen, os.path.join(a.out, "milo_index.json"), a.prefab_prefix)
    report = {}
    for dp in sorted(glob.glob(os.path.join(a.out, a.label, "*.draws.json"))):
        dump = json.load(open(dp, encoding="utf-8"))
        cap = os.path.basename(dp)[:-len(".draws.json")]
        for owner, ch in vc.identify(dump, meshes).items():
            r = leg_stretch(ch, vh.faces_of(a.gen, ch["prefab"]))
            report[f"{a.label}/{cap}/{ch['prefab']}"] = r
            w = r["worst"][0] if r["worst"] else None
            print(f"{cap} {ch['prefab']:28s} legs >3x {r['over3']:4d} >2x {r['over2']:4d} max {r['stretch']:6.2f}x"
                  + (f"  worst {w['mesh']} {w['bones']}" if w else ""))
    with open(os.path.join(a.out, f"legs_{a.label}.json"), "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1)


if __name__ == "__main__":
    main()

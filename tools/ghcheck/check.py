"""Offline deformation check for the converted Guitar Hero characters: plays RB3's own clips
on each converted character milo the way the game poses and skins it, and reports where the
mesh deforms badly. No game launch.

usage: check.py [prefab ...] [--out DIR] [--quick] [--no-render] [--write-poses N]
                [--milo FILE --gender G] [--static-only] [--stale-heads]
                [--dropins GH2_DIR GH3_DIR]

Prefabs default to every converted character (tools/ghcheck/character.roster()). For each:
the poses of poses.all_poses (the game's rest, body clips of four instruments and their
dircut sets, hand rigging clips, the face's visemes and expressions, CharEyes' looks and
lid tracking), each run through rig.Rig.pose (deform, head shape, clip, viseme Base, CharEyes,
twist servos) and character skinning, then metrics.measure per triangle and
metrics.EyeCover (eyeballs poking out through the skin). Static checks (static.py) on the milo itself. Writes into
<out>/<prefab>/: result.json (scores, regions, static findings), closeup PNGs of the worst
poses (render.py), and poses/*.json for the worst poses (format: README.md). The ranked
report and contact sheet come from report.py.
"""
import argparse
import json
import os
import sys
import time
from collections import defaultdict

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import character  # noqa: E402
import metrics  # noqa: E402
import poses as poses_mod  # noqa: E402
import rig as rig_mod  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_OUT = rb_imports.path(r"ghcheck")


def region_key(mesh, tri, rest):
    """A flagged triangle's region: its mesh and the bones its corners mostly follow."""
    vs = rest.f[tri]
    bones = sorted({mesh.bones[rest.dom[v]] for v in vs}) if mesh.bones else ["(static)"]
    return mesh.name, tuple(b.replace("bone_", "").replace(".mesh", "") for b in bones)


FACE = ("lid", "brow", "cheek", "lip", "jaw", "eye", "nose", "tongue", "head")
HAND = ("hand", "finger", "index", "pinky", "thumb", "foreTwist2")
SHOULDER = ("clavicle", "upperArm", "upperTwist")
LEG = ("thigh", "knee", "ankle", "toe", "butt")


def category(bones):
    """face / hands / shoulders / legs / torso from a region's bones."""
    for name, keys in (("face", FACE), ("hands", HAND), ("shoulders", SHOULDER), ("legs", LEG),
                       ("arms", ("foreArm", "foreTwist1"))):
        if any(k in b for b in bones for k in keys):
            return name
    return "torso"


def tri_bones(mesh, tri, rest):
    """Every bone weighting the triangle's corners, weight-summed, largest first."""
    acc = defaultdict(float)
    for v in rest.f[tri]:
        for k in range(4):
            w = mesh.weights[v, k]
            if w > 1e-3:
                acc[mesh.bones[mesh.slots[v, k]]] += w
    return sorted(acc.items(), key=lambda kv: -kv[1])


def run_character(ch, rig, pose_list, keep_pose_worlds=False):
    rests = [metrics.MeshRest(m) for m in ch.meshes]
    ntri = sum(len(r.f) for r in rests)
    total_area = sum(float(r.area.sum()) for r in rests)
    # per triangle, the worst severity seen and in which pose
    worst_sev = [np.zeros(len(r.f)) for r in rests]
    worst_pose = [np.full(len(r.f), -1) for r in rests]
    worst_flags = [np.zeros(len(r.f), np.uint8) for r in rests]
    flagged_any = [np.zeros(len(r.f), bool) for r in rests]
    per_pose = []
    cover = metrics.EyeCover(ch.meshes, rests)
    for pi, (kind, cid, fr, body, face, eye) in enumerate(pose_list):
        worlds = rig.pose(ch.gender, body=body, face=face, eye=eye)
        fa, sev_sum, nflag = 0.0, 0.0, 0
        measured = metrics.measure_character(ch.meshes, rests, worlds, cover)
        for mi, (m, r) in enumerate(zip(ch.meshes, rests)):
            res = measured[mi][0]
            fl = res["flags"] > 0
            if fl.any():
                fa += float(r.area[fl].sum())
                nflag += int(fl.sum())
                sev_sum += float((res["sev"] * r.area).sum())
            better = res["sev"] > worst_sev[mi]
            worst_sev[mi][better] = res["sev"][better]
            worst_pose[mi][better] = pi
            worst_flags[mi][better] = res["flags"][better]
            flagged_any[mi] |= fl
        per_pose.append({"kind": kind, "clip": cid, "frame": fr, "flagged_area": fa,
                         "flagged_tris": nflag, "severity": sev_sum})
    return {"rests": rests, "ntri": ntri, "total_area": total_area, "worst_sev": worst_sev,
            "worst_pose": worst_pose, "worst_flags": worst_flags, "flagged_any": flagged_any,
            "per_pose": per_pose}


def summarize(ch, run, pose_list, top_regions=12):
    rests = run["rests"]
    regions = {}
    for mi, (m, r) in enumerate(zip(ch.meshes, rests)):
        for t in np.nonzero(run["worst_sev"][mi] > 0)[0]:
            key = region_key(m, t, r)
            g = regions.setdefault(key, {"mesh": key[0], "bones": list(key[1]), "tris": 0,
                                         "area": 0.0, "severity": 0.0, "worst": 0.0,
                                         "worst_pose": None, "flags": 0, "kinds": defaultdict(int),
                                         "worst_tri": None, "all_bones": defaultdict(float)})
            s = float(run["worst_sev"][mi][t])
            g["tris"] += 1
            g["area"] += float(r.area[t])
            g["severity"] += s * float(r.area[t])
            g["flags"] |= int(run["worst_flags"][mi][t])
            pk = pose_list[run["worst_pose"][mi][t]][0]
            g["kinds"][pk] += 1
            for b, w in tri_bones(m, t, r):
                g["all_bones"][b] += w
            if s > g["worst"]:
                g["worst"] = s
                g["worst_pose"] = int(run["worst_pose"][mi][t])
                g["worst_tri"] = (mi, int(t))
    regs = sorted(regions.values(), key=lambda g: -g["severity"])
    by_cat = defaultdict(float)
    for g in regs:
        by_cat[category(g["bones"])] += g["severity"]
    out = []
    for g in regs[:top_regions]:
        k, cid, fr = pose_list[g["worst_pose"]][:3]
        mi, t = g["worst_tri"]
        r = rests[mi]
        centre = r.p[r.f[t]].mean(0)
        out.append({"mesh": g["mesh"], "bones": g["bones"], "category": category(g["bones"]),
                    "tris": g["tris"],
                    "area": round(g["area"], 3), "severity": round(g["severity"], 3),
                    "worst_severity": round(g["worst"], 3), "flags": metrics.flag_text(g["flags"]),
                    "worst_pose": {"index": g["worst_pose"], "kind": k, "clip": cid, "frame": fr},
                    "poses_by_kind": dict(g["kinds"]),
                    "weighting_bones": [(b.replace("bone_", "").replace(".mesh", ""), round(w, 2))
                                        for b, w in sorted(g["all_bones"].items(), key=lambda kv: -kv[1])[:8]],
                    "bind_centre": [round(float(x), 2) for x in centre]})
    pp = run["per_pose"]
    sev = np.array([p["severity"] for p in pp])
    fa = np.array([p["flagged_area"] for p in pp])
    rest_fa = pp[0]["flagged_area"] if pp and pp[0]["kind"] == "rest" else 0.0
    kinds = defaultdict(list)
    for p in pp:
        kinds[p["kind"]].append(p["severity"])
    score = {
        "score": round(float(np.mean(sev) + 0.25 * np.percentile(sev, 95)), 3),
        "mean_severity": round(float(np.mean(sev)), 3),
        "p95_severity": round(float(np.percentile(sev, 95)), 3),
        "max_severity": round(float(sev.max()), 3),
        "rest_flagged_area": round(rest_fa, 3),
        "mean_flagged_area": round(float(fa.mean()), 3),
        "flagged_area_pct_ever": round(100 * sum(float(r.area[f].sum()) for r, f in zip(rests, run["flagged_any"]))
                                       / max(run["total_area"], 1e-9), 2),
        "by_kind": {k: round(float(np.mean(v)), 3) for k, v in kinds.items()},
        # worst-case severity x bind area of every region, summed per body part
        "by_part": {k: round(v, 2) for k, v in sorted(by_cat.items(), key=lambda kv: -kv[1])},
    }
    worst_poses = sorted(range(len(pp)), key=lambda i: -pp[i]["severity"])[:10]
    return score, out, [dict(pp[i], index=i) for i in worst_poses]


def build_glb(milo_path, prefab):
    """The drop-in build's glb for a drop-in milo (<dropin>/game/char/main/custom/characters/
    gen/<prefab>.milo_xbox -> <dropin>/build/<dir>/<prefab>.glb), or None."""
    root = milo_path
    for _ in range(7):
        root = os.path.dirname(root)
    dn = prefab.split("_", 2)[2] if prefab.count("_") >= 2 else prefab
    p = os.path.join(root, "build", dn, prefab + ".glb")
    return p if os.path.isfile(p) else None


def own_lengths(milo_path, prefab, how, rig, gender):
    """{joint: local translation} for check.py --lengths, or None."""
    import importlib.util
    spec = importlib.util.spec_from_file_location(
        "gh2_lengths", os.path.join(os.path.dirname(HERE), "gh2", "lengths.py"))
    lengths_mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(lengths_mod)
    if how == "sidecar":
        p = milo_path[:-len(".milo_xbox")] + ".lengths"
        return lengths_mod.read(p) if os.path.isfile(p) else None
    glb = build_glb(milo_path, prefab)
    if not glb:
        return None
    return lengths_mod.local_translations(lengths_mod.glb_worlds(glb), lengths_mod.parent_fn(rig),
                                          lengths_mod.SETS[how], rig.game_rest_worlds(gender, lengths={}))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("prefab", nargs="*")
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--quick", action="store_true", help="fewer clips (a fast look)")
    ap.add_argument("--no-render", action="store_true")
    ap.add_argument("--write-poses", type=int, default=6, help="worst poses written per character")
    ap.add_argument("--milo", help="check this milo file instead (needs one prefab name)")
    ap.add_argument("--gender", choices=("male", "female"), help="override the description's")
    ap.add_argument("--dropins", nargs=2, metavar=("GH2", "GH3"),
                    help="check the milos in these drop-in folders instead (e.g. the previous build's)")
    ap.add_argument("--stale-heads", action="store_true",
                    help="also pose the head shapes the game can leave on a headless character "
                         "(the other gender's, the skeleton's), as without band3's fix")
    ap.add_argument("--static-only", action="store_true",
                    help="only redo the static checks in existing result.json files")
    ap.add_argument("--lengths", choices=("sidecar", "full", "partial"),
                    help="pose on the character's own bone lengths as band3 gives them: its "
                         "<milo>.lengths sidecar (characters without one are skipped), or the "
                         "full/partial set (tools/gh2/lengths.py) from the drop-in build's glb")
    a = ap.parse_args()
    rig = rig_mod.Rig()
    cache = poses_mod.ClipCache()
    roster = character.roster(dict(zip(("gh2", "gh3"), a.dropins)) if a.dropins else None)
    if a.milo:
        roster = [("gh?", a.prefab[0] if a.prefab else os.path.basename(a.milo)[:-10], a.milo,
                   a.milo[:-10])]
    elif a.prefab:
        def wanted(pre):
            return any(pre == p or pre.endswith("_" + p.replace("prefab_", "")) or
                       pre.replace("prefab_", "") == p for p in a.prefab)
        roster = [r for r in roster if wanted(r[1])]
    os.makedirs(a.out, exist_ok=True)
    pose_sets = {}
    import static
    import render
    for game, prefab, path, desc in roster:
        t0 = time.time()
        ch = character.Character(path, game, prefab, desc)
        if a.gender:
            ch.gender = a.gender
        rig.lengths = None
        if a.lengths:
            rig.lengths = own_lengths(path, prefab, a.lengths, rig, ch.gender)
            if rig.lengths is None:
                print(f"{prefab}: no {a.lengths} lengths, skipped")
                continue
        if a.static_only:
            rp = os.path.join(a.out, prefab, "result.json")
            if os.path.exists(rp):
                with open(rp, encoding="utf-8") as f:
                    res = json.load(f)
                res["static"] = static.check(ch, rig)
                with open(rp, "w", encoding="utf-8") as f:
                    json.dump(res, f, indent=1)
                print(f"{prefab}: static checks refreshed ({len(res['static']['findings'])} findings)")
            continue
        if ch.gender not in pose_sets:
            pose_sets[ch.gender] = poses_mod.all_poses(ch.gender, rig, cache, quick=a.quick,
                                                       stale=a.stale_heads)
        pl = pose_sets[ch.gender]
        run = run_character(ch, rig, pl)
        score, regions, worst = summarize(ch, run, pl)
        st = static.check(ch, rig)
        odir = os.path.join(a.out, prefab)
        os.makedirs(odir, exist_ok=True)
        res = {"prefab": prefab, "game": game, "gender": ch.gender, "milo": path,
               "poses": len(pl), "triangles": run["ntri"], "score": score, "regions": regions,
               "worst_poses": worst, "static": st}
        if not a.no_render:
            res["images"] = render.closeups(ch, rig, pl, run, regions, worst, odir)
        if a.write_poses:
            import posefile
            res["pose_files"] = posefile.write_worst(ch, rig, pl, worst[:a.write_poses], regions, odir)
        with open(os.path.join(odir, "result.json"), "w", encoding="utf-8") as f:
            json.dump(res, f, indent=1)
        print(f"{prefab:28s} {ch.gender:6s} score {score['score']:8.2f}  rest-flagged {score['rest_flagged_area']:7.2f} in2  "
              f"ever {score['flagged_area_pct_ever']:5.1f}%  top: "
              + "; ".join(f"{r['mesh'].replace('gltf_', '')}[{','.join(r['bones'][:3])}] {r['flags']}" for r in regions[:3])
              + f"  ({time.time() - t0:.0f} s)", flush=True)


if __name__ == "__main__":
    main()

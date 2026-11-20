"""Pose files: one JSON per character/clip/frame with every joint's world matrix and every
mesh's skinning matrices, for renderers that want the exact pose the check measured.
Format: README.md ("Pose files")."""
import json
import os
import re

import numpy as np

import metrics

FORMAT = "ghcheck-pose-1"


def flat(m):
    return [round(float(x), 6) for x in np.asarray(m).reshape(-1)]


def pose_record(ch, rig, pose, flagged=True):
    kind, cid, fr, body, face, eye = pose
    worlds = rig.pose(ch.gender, body=body, face=face, eye=eye)
    rec = {"format": FORMAT, "character": ch.prefab, "milo": ch.path, "gender": ch.gender,
           "pose": {"kind": kind, "clip": cid, "frame": fr,
                    "visemes": [list(v) for v in face],
                    "eye_look": list((eye or {}).get("look") or (0.0, 0.0)),
                    "head_shape": (eye or {}).get("shape", "own"),
                    "deform_frame": 0},
           "space": "milo: inches, Z up, character facing +Y; row vectors, p' = [p,1] @ M; "
                    "a 4x4 matrix as 16 floats row-major (rows: x axis, y axis, z axis, position)",
           "joints": {n: flat(worlds[n]) for n in rig.order},
           "parents": {n: rig.parent[n] for n in rig.order},
           "meshes": {}}
    rests = [metrics.MeshRest(m) for m in ch.meshes]
    measured = metrics.measure_character(ch.meshes, rests, worlds, metrics.EyeCover(ch.meshes, rests))
    for m, (res, _, S) in zip(ch.meshes, measured):
        ent = {"bones": m.bones, "skin": [flat(s) for s in S], "mesh_world": flat(m.world)}
        if flagged:
            ent["flagged_triangles"] = np.nonzero(res["flags"])[0].tolist()
            ent["flag_bits"] = {str(int(t)): int(res["flags"][t]) for t in np.nonzero(res["flags"])[0]}
        rec["meshes"][m.name] = ent
    return rec


def safe(s):
    return re.sub(r"[^A-Za-z0-9_.-]+", "_", s)


def write_pose(ch, rig, pose, path):
    with open(path, "w", encoding="utf-8") as f:
        json.dump(pose_record(ch, rig, pose), f, separators=(",", ":"))
    return path


def write_worst(ch, rig, pose_list, worst, regions, odir):
    """The worst poses overall plus each top region's worst pose, and the game rest."""
    pdir = os.path.join(odir, "poses")
    os.makedirs(pdir, exist_ok=True)
    idx = [0] + [w["index"] for w in worst] + [r["worst_pose"]["index"] for r in regions[:4]]
    for cat in ("face", "hands", "shoulders"):
        r = next((g for g in regions if g.get("category") == cat), None)
        if r is not None:
            idx.append(r["worst_pose"]["index"])
    seen, out = set(), []
    for i in idx:
        if i in seen:
            continue
        seen.add(i)
        kind, cid, fr = pose_list[i][:3]
        path = os.path.join(pdir, safe(f"{ch.prefab}__{cid}__f{fr}") + ".json")
        write_pose(ch, rig, pose_list[i], path)
        out.append(path)
    return out

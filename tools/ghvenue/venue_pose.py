"""ghcheck's poses drawn in a venue's own light: a character in a native view capture given the
bones of a ghcheck pose file (tools/ghcheck/README.md, "Pose files") with native_view_replay
--pose, and a close-up of what ghcheck flagged in that pose.

    python tools/ghvenue/venue_pose.py <out_dir> <capture.cap> <prefab> <pose.json>...
        [--gen <dir with the milos>] [--replay out/native_view_replay.exe] [--size 900]
        [--region face|hands|shoulders|torso|arms|legs|flagged] [--elev DEG] [--fov DEG]

The capture's draws of <prefab> are found as venue_closeups.py finds them (milo mesh by vertex
and face counts and rest positions). The pose is placed where the character stands: every
joint of the pose file moved by T = inverse(pose pelvis) x captured pelvis, so each draw's bone
k gets skin[k] x T (the pose file's skin is offset x joint world, the convention char_inspect.h
and --pose use). The camera looks at the flagged triangles' centre (or a body part's, with
--region) from the character's front, turned 20 degrees and a little above; the flagged
triangles' centres (of that part only, with --region or <pose.json>::<part>) are circled on
<name>.marked.png. Writes <out_dir>/<capture>_<pose>.png,
.marked.png and .pose.json (the --pose file).
"""
import argparse
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import venue_closeups as vc  # noqa: E402

PARTS = {
    "face": ("head", "jaw", "lid", "eye", "brow", "cheek", "lip", "nose"),
    "hands": ("hand", "finger", "thumb", "index", "pinky"),
    "shoulders": ("clavicle", "upperArm", "upperTwist"),
    "torso": ("spine", "neck", "pelvis"),
    "arms": ("foreArm", "foreTwist"),
    "legs": ("thigh", "knee", "ankle", "butt"),
}


def capture_bones(char):
    """Each bone's world matrix in the capture: inverse(offset) x the draw's matrix."""
    out = {}
    for d, m in char["draws"]:
        for k, name in enumerate(m["bones"]):
            if k < len(d["bone_matrices"]):
                M = np.asarray(d["bone_matrices"][k], float).reshape(4, 4)
                out.setdefault(name, np.linalg.inv(np.asarray(m["offsets"][k], float).reshape(4, 4)) @ M)
    return out


def skinned(d, palette):
    """World positions of a draw's vertices under a palette (char_inspect.h's convention)."""
    rest = np.c_[np.asarray(d["rest"], float), np.ones(len(d["rest"]))]
    inf = np.asarray(d["influences"], float)
    idx = inf[:, :4].astype(int)
    w = inf[:, 4:8].copy()
    w[:, 3] = 1 - w[:, :3].sum(1)
    P = np.stack(palette)
    out = np.zeros((len(rest), 3))
    for k in range(4):
        out += w[:, k:k + 1] * np.einsum("vi,vij->vj", rest, P[np.clip(idx[:, k], 0, len(P) - 1)])[:, :3]
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("capture")
    ap.add_argument("prefab")
    ap.add_argument("poses", nargs="+")
    ap.add_argument("--gen", default=vc.DEFAULT_GEN)
    ap.add_argument("--replay", default=vc.DEFAULT_REPLAY)
    ap.add_argument("--size", type=int, default=900)
    ap.add_argument("--region", default="flagged")
    ap.add_argument("--fov", type=float, default=30.0)
    ap.add_argument("--elev", type=float, default=12.0, help="degrees above the character's front")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    cap_name = os.path.splitext(os.path.basename(a.capture))[0]
    dump_path = os.path.join(a.out, cap_name + ".draws.json")
    if not os.path.exists(dump_path):
        vc.run([a.replay, a.capture, os.path.join(a.out, cap_name + ".game.png"), "--dump-draws", dump_path])
    dump = json.load(open(dump_path, encoding="utf-8"))
    meshes = vc.milo_index(a.gen, os.path.join(a.out, "milo_index.json"))
    chars = [c for c in vc.identify(dump, meshes).values() if c["prefab"] == a.prefab]
    if not chars:
        sys.exit(f"{a.prefab} isn't drawn in {a.capture}")
    char = chars[0]
    cap = capture_bones(char)
    anchor = next(b for b in ("bone_pelvis.mesh", "bone_spine1.mesh", "bone_spine2.mesh") if b in cap)
    report = []
    for spec in a.poses:
        pose_path, _, part = spec.partition("::")
        region = part or a.region
        pose = json.load(open(pose_path, encoding="utf-8"))
        T = np.linalg.inv(np.asarray(pose["joints"][anchor], float).reshape(4, 4)) @ cap[anchor]
        draws, pts, flagged, part_pts = {}, [], [], []
        for d, m in char["draws"]:
            ent = pose["meshes"].get(m["mesh"])
            if ent is None:
                continue
            pal = [np.asarray(s, float).reshape(4, 4) @ T for s in ent["skin"]]
            draws[str(d["index"])] = [p.reshape(-1).tolist() for p in pal]
            world = skinned(d, pal)
            names = [vc.bone_name(b) for b in m["bones"]]
            dom = np.asarray(d["influences"], float)
            dom_b = dom[np.arange(len(dom)), np.argmax(dom[:, 4:8], axis=1)].astype(int)
            in_part = np.ones(len(dom_b), bool)
            if region in PARTS:
                keys = PARTS[region]
                in_part = np.array([any(k in names[b] for k in keys) if b < len(names) else False for b in dom_b])
                part_pts.append(world[in_part])
            # flagged triangles' centres, by the milo mesh's faces (of the part, with --region)
            tri = ent.get("flagged_triangles", [])
            if tri:
                faces = vc_faces(a.gen, a.prefab, m["mesh"])
                if faces is not None:
                    f = faces[np.asarray(tri)]
                    f = f[in_part[f[:, 0]]]
                    if len(f):
                        c = world[f].mean(1)
                        flagged.append(c)
                        pts.append(c)
        if not sum(len(p) for p in pts):
            pts = part_pts
        pts = np.concatenate(pts) if pts and sum(len(p) for p in pts) else None
        flagged = np.concatenate(flagged) if flagged else np.zeros((0, 3))
        if pts is None or not len(pts):
            pts = np.array([cap["bone_head.mesh"][3, :3]]) if "bone_head.mesh" in cap else np.array([T[3, :3]])
        cen = np.median(pts, axis=0)
        ext = float(np.percentile(np.linalg.norm(pts - cen, axis=1), 85)) if len(pts) > 1 else 6.0
        fwd = vc.unit(np.array([0.0, 1.0, 0.0]) @ T[:3, :3])
        fwd = vc.unit(np.array([fwd[0], fwd[1], 0.0]))
        direction = vc.turn(fwd, 20, a.elev)
        radius = max(6.0, 1.3 * ext)
        eye = vc.look_camera(cen, radius, direction, a.fov, 1.0)
        stem = os.path.join(a.out, f"{cap_name}_{os.path.splitext(os.path.basename(pose_path))[0]}")
        with open(stem + ".pose.json", "w", encoding="utf-8") as f:
            json.dump({"draws": draws}, f)
        vc.run([a.replay, a.capture, stem + ".png", "--size", f"{a.size}x{a.size}", "--pose", stem + ".pose.json",
                "--look", ",".join(f"{v:.4f}" for v in eye), ",".join(f"{v:.4f}" for v in cen),
                "--fov", str(a.fov)])
        spots = []
        for c in flagged:
            px = vc.project(c, eye, cen, a.fov, a.size, a.size)
            if px and 0 <= px[0] < a.size and 0 <= px[1] < a.size:
                spots.append((px, 4.0))
        mark(stem + ".png", stem + ".marked.png", spots)
        report.append({"pose": pose_path, "region": region, "png": stem + ".png", "marked": stem + ".marked.png",
                       "flagged_in_view": len(spots), "clip": pose["pose"]["clip"], "frame": pose["pose"]["frame"]})
        print(os.path.basename(stem), f"{len(spots)} flagged triangles in view", flush=True)
    with open(os.path.join(a.out, f"{cap_name}_{a.prefab}_poses.json"), "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1)


_FACES = {}


def vc_faces(gen, prefab, mesh):
    """The milo mesh's faces (vertex triples), for the flagged triangles' indices."""
    key = (prefab, mesh)
    if key not in _FACES:
        d = vc.milo.MiloDir(os.path.join(gen, prefab + ".milo_xbox"))
        try:
            _FACES[key] = np.asarray(d.get(mesh)["faces"], int)
        except Exception:
            _FACES[key] = None
    return _FACES[key]


def mark(png, out, spots):
    from PIL import Image, ImageDraw
    im = Image.open(png).convert("RGB")
    d = ImageDraw.Draw(im)
    for (x, y), _ in spots:
        d.ellipse([x - 5, y - 5, x + 5, y + 5], outline=(255, 40, 40), width=2)
    im.save(out)


if __name__ == "__main__":
    main()

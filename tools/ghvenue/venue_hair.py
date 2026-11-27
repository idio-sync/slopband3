"""The simulated hair of a converted character in native view captures, seen in its head's own
frame: does it cross the face?

    python tools/ghvenue/venue_hair.py <out_dir> <draws.json>... --prefab prefab_gh3_axel_1
        [--gen <dir with prefab_gh*.milo_xbox>] [--label C] [--size 300] [--sheet NAME]

Reads the draw dumps venue_closeups.py writes (<label>/<capture>.draws.json: every skinned
draw's posed vertices, rest vertices, influences and bone matrices), finds the character's
draws as venue_closeups does and moves every posed vertex into the head's bind frame (by the
inverse of the head bone's skinning matrix), so whatever is rigid on the head lands where it
was bound and the hair shows how far it has swung relative to the head. Then, per capture:

- `cover`: hair vertices in front of the face: inside the face's rectangle (the eyes' span
  widened 1.2 in a side, 1 in above the eyes down to 4 in below them) and no more than 0.25 in
  behind the face's surface there (the furthest-forward rest vertex of the other meshes in
  that 0.5 in cell), not counting vertices that rest there (a fringe on the brow).
- `swing`: the 99th percentile and max of the hair vertices' distance from their rest place
  in the head's frame (in).
- a picture: the head from the front and from its left in the head's frame, hair red, the
  rest grey, flat-lit (no venue light), so frames compare.

Writes <out_dir>/<label>_hair.json and <out_dir>/<sheet or label>_hair.png (rows = captures).
"""
import argparse
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "tools", "gh2"))
import venue_closeups as vc  # noqa: E402
import milo  # noqa: E402
import importlib.util  # noqa: E402
sys.path.insert(0, os.path.join(ROOT, "tools", "ghcheck"))
_spec = importlib.util.spec_from_file_location("ghcheck_render", os.path.join(ROOT, "tools", "ghcheck", "render.py"))
render = importlib.util.module_from_spec(_spec)     # ghcheck's software renderer, not tools/gh2's
_spec.loader.exec_module(render)

HAIR_RGB = (200, 150, 60)      # hair; its faces with an edge stretched past 3x are painted red


def bone_index(m, name):
    for k, b in enumerate(m["bones"]):
        if vc.bone_name(b) == name:
            return k
    return None


def head_skin(char):
    """The head bone's skinning matrix (rest -> world, row vectors) and its bind joint."""
    for d, m in char["draws"]:
        k = bone_index(m, "head")
        if k is not None and k < len(d["bone_matrices"]):
            S = np.asarray(d["bone_matrices"][k], float).reshape(4, 4)
            off = np.asarray(m["offsets"][k], float).reshape(4, 4)
            return S, np.linalg.inv(off)
    return None, None


def faces_of(gen, prefab, cache={}):
    if prefab not in cache:
        d = milo.MiloDir(os.path.join(gen, prefab + ".milo_xbox"))
        out = {}
        for nm in d.names("Mesh"):
            try:
                mm = d.get(nm)
            except Exception:
                continue
            if mm.get("faces") is not None and len(mm["faces"]):
                out[nm] = np.asarray(mm["faces"], int)
        cache[prefab] = out
    return cache[prefab]


def analyse(dump_path, meshes, gen, prefab, size):
    dump = json.load(open(dump_path, encoding="utf-8"))
    chars = vc.identify(dump, meshes)
    char = next((c for c in chars.values() if c["prefab"] == prefab), None)
    if char is None:
        return None
    S, bind_head = head_skin(char)
    if S is None:
        return None
    Sinv = np.linalg.inv(S)
    faces = faces_of(gen, prefab)
    items, hair_now, hair_rest, other_rest, stretch = [], [], [], [], []
    J = {}
    resid = []
    for d, m in char["draws"]:
        world = np.asarray(d["world"], float)
        rest = np.asarray(d["rest"], float)
        if not len(world):
            continue
        local = (np.c_[world, np.ones(len(world))] @ Sinv)[:, :3]
        inf = np.asarray(d["influences"], float)
        names = [vc.bone_name(b) for b in m["bones"]]
        k = bone_index(m, "head")
        if k is not None:
            rigid = (inf[:, :4].astype(int) == k) & (inf[:, 4:8] > 0.999)
            rigid = rigid.any(1)
            if rigid.any():
                resid.append(float(np.abs(local[rigid] - rest[rigid]).max()))
        for j, b in enumerate(m["bones"]):
            if j < len(d["bone_matrices"]):
                M = np.asarray(d["bone_matrices"][j], float).reshape(4, 4)
                W = np.linalg.inv(np.asarray(m["offsets"][j], float).reshape(4, 4)) @ M
                J.setdefault(vc.bone_name(b), (np.r_[W[3, :3], 1.0] @ Sinv)[:3])
        # hair: a hair-template mesh, or one the strands lead (Izzy's hair uses a skin template)
        # (not the cloth strands, bone_hair_cloth_*: tools/ghvenue/venue_cloth.py)
        on_strand = np.isin(inf[:, :4].astype(int), [k for k, nm in enumerate(names)
                                                     if nm.startswith("hair_") and not nm.startswith(vc.CLOTH)])
        is_hair = "_hair" in m["mesh"].lower() or float(np.mean((on_strand & (inf[:, 4:8] > 0)).any(1))) > 0.2
        if is_hair:
            hair_now.append(local)
            hair_rest.append(rest)
        else:
            other_rest.append(rest)
        f = faces.get(m["mesh"])
        if f is None or f.max() >= len(local):
            continue
        tex = np.zeros((1, 1, 4), np.uint8)
        tex[..., :3] = HAIR_RGB if is_hair else (180, 180, 180)
        tex[..., 3] = 255
        e1, e2 = local[f[:, 1]] - local[f[:, 0]], local[f[:, 2]] - local[f[:, 0]]
        fn = np.cross(e1, e2)
        vn = np.zeros_like(local)
        for c in range(3):
            np.add.at(vn, f[:, c], fn)
        flag = None
        if is_hair:
            # edges stretched past 3x their rest length (against the mesh's median ratio, as
            # venue_closeups.py / char_inspect.h measure it): flagged faces painted red
            ratios = []
            for a_, b_ in ((0, 1), (1, 2), (2, 0)):
                r0 = np.linalg.norm(rest[f[:, a_]] - rest[f[:, b_]], axis=1)
                r1 = np.linalg.norm(world[f[:, a_]] - world[f[:, b_]], axis=1)
                ratios.append(np.where(r0 > 1e-4, r1 / np.maximum(r0, 1e-4), 1.0))
            ratios = np.stack(ratios, axis=1)
            ratios = ratios / max(float(np.median(ratios)), 1e-6)
            worst = ratios.max(1)
            flag = worst > 3.0
            stretch.append((float(worst.max()), int(flag.sum()), m["mesh"]))
        items.append((local, vn, np.zeros((len(local), 2)), f, tex, flag, -1))
    if not hair_now:
        return None
    hn, hr, orest = np.concatenate(hair_now), np.concatenate(hair_rest), np.concatenate(other_rest)
    eyes = [J[e] for e in ("L-eye", "R-eye") if e in J]
    if len(eyes) < 2:
        # the eyes' draw not in this frame (or not matched): the eye joints' bind places from
        # any of the character's meshes (the head's bind frame is the bind)
        # (no eyeball weights, e.g. Slash behind his glasses: the lower lids stand in)
        # (GH2's characters: no eye bones, their upper lids are bound to L/R-lid-blink)
        for pair in (("L-eye", "R-eye"), ("L-eyelid-low-blink", "R-eyelid-low-blink"), ("L-lid-blink", "R-lid-blink")):
            eyes = [J[e] for e in pair if e in J]
            if len(eyes) == 2:
                break
            eyes = []
            for e in pair:
                for m in meshes:
                    if m["prefab"] != prefab:
                        continue
                    k = next((i for i, b in enumerate(m["bones"]) if vc.bone_name(b) == e), None)
                    if k is not None:
                        eyes.append(np.linalg.inv(np.asarray(m["offsets"][k], float).reshape(4, 4))[3, :3])
                        break
            if len(eyes) == 2:
                break
    if len(eyes) < 2:
        return None
    ex0, ex1 = sorted([eyes[0][0], eyes[1][0]])
    ez = float(np.mean([e[2] for e in eyes]))
    x0, x1, z0, z1 = ex0 - 1.2, ex1 + 1.2, ez - 4.0, ez + 1.0
    cell = 0.5
    nx, nz = int(np.ceil((x1 - x0) / cell)), int(np.ceil((z1 - z0) / cell))
    depth = np.full((nx, nz), -np.inf)
    sel = (orest[:, 0] >= x0) & (orest[:, 0] < x1) & (orest[:, 2] >= z0) & (orest[:, 2] < z1)
    ix = ((orest[sel, 0] - x0) / cell).astype(int)
    iz = ((orest[sel, 2] - z0) / cell).astype(int)
    np.maximum.at(depth, (ix, iz), orest[sel, 1])

    def covering(p):
        ok = (p[:, 0] >= x0) & (p[:, 0] < x1) & (p[:, 2] >= z0) & (p[:, 2] < z1)
        out = np.zeros(len(p), bool)
        i = np.nonzero(ok)[0]
        dx = ((p[i, 0] - x0) / cell).astype(int)
        dz = ((p[i, 2] - z0) / cell).astype(int)
        dd = depth[dx, dz]
        out[i] = np.isfinite(dd) & (p[i, 1] > dd - 0.25)
        return out
    cover = covering(hn) & ~covering(hr)
    swing = np.linalg.norm(hn - hr, axis=1)
    head_c = np.array([(ex0 + ex1) / 2, J.get("head", np.zeros(3))[1], ez - 0.5])
    pics = []
    for name, eye in (("front", head_c + np.array([0.0, 60.0, 0.0])), ("left", head_c + np.array([-60.0, 0.0, 0.0]))):
        cam = render.look_at(eye, head_c)
        pics.append(render.render(items, cam, size=size, fov=26.0, title=name))
    return {"capture": os.path.basename(dump_path).split(".")[0], "cover": int(cover.sum()),
            "hair_verts": int(len(hn)), "swing_p99": round(float(np.percentile(swing, 99)), 2),
            "swing_max": round(float(swing.max()), 2), "head_fit": round(max(resid), 3) if resid else None,
            "stretch_max": round(max(s[0] for s in stretch), 2) if stretch else None,
            "faces_over_3x": sum(s[1] for s in stretch), "draws_over_3x": sum(1 for s in stretch if s[0] > 3.0),
            "hair_draws": len(stretch), "pics": pics}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("dumps", nargs="+")
    ap.add_argument("--prefab", required=True)
    ap.add_argument("--gen", default=vc.DEFAULT_GEN)
    ap.add_argument("--label", default="hair")
    ap.add_argument("--size", type=int, default=300)
    ap.add_argument("--sheet")
    a = ap.parse_args()
    from PIL import Image, ImageDraw
    os.makedirs(a.out, exist_ok=True)
    meshes = vc.milo_index(a.gen, os.path.join(a.out, f"milo_index_{a.label}.json"))
    rows, report = [], []
    for p in a.dumps:
        r = analyse(p, meshes, a.gen, a.prefab, a.size)
        if r is None:
            print(f"{os.path.basename(p)}: {a.prefab} not found")
            continue
        pics = r.pop("pics")
        report.append(r)
        print(f"{r['capture']}: cover {r['cover']} of {r['hair_verts']} hair verts; swing p99 {r['swing_p99']} max "
              f"{r['swing_max']} in; hair stretch max {r['stretch_max']}x, {r['faces_over_3x']} faces over 3x; "
              f"head fit {r['head_fit']}")
        row = np.concatenate(pics, axis=1)
        im = Image.fromarray(row)
        ImageDraw.Draw(im).text((6, a.size - 16), f"{r['capture']}  cover {r['cover']}  swing {r['swing_max']}  "
                                f"stretch {r['stretch_max']}x", fill=(255, 230, 0))
        rows.append(np.asarray(im))
    if not rows:
        return
    with open(os.path.join(a.out, f"{a.label}_hair.json"), "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1)
    per = 3
    blank = np.zeros_like(rows[0])
    grid = [np.concatenate(rows[i:i + per] + [blank] * (per - len(rows[i:i + per])), axis=1)
            for i in range(0, len(rows), per)]
    Image.fromarray(np.concatenate(grid, axis=0)).save(os.path.join(a.out, f"{a.sheet or a.label}_hair.png"))
    tot = sum(r["cover"] for r in report)
    print(f"{a.label}: {len(report)} captures; hair vertices over the face {tot} "
          f"(captures with any: {sum(1 for r in report if r['cover'])}); swing max "
          f"{max(r['swing_max'] for r in report):.1f} in; hair draws over 3x "
          f"{sum(r['draws_over_3x'] for r in report)} of {sum(r['hair_draws'] for r in report)}, stretch max "
          f"{max((r['stretch_max'] or 0) for r in report):.2f}x")


if __name__ == "__main__":
    main()

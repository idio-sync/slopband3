"""The simulated cloth of a converted character (GH2's skirts, coat tails, chains, sleeves:
tools/gh2/gh2gltf.py's bone_hair_cloth_* strands) in native view captures: does it go into
the legs or the body, tear, or swing too far?

    python tools/ghvenue/venue_cloth.py <out_dir> <draws.json>... --prefab prefab_gh2_alterna2
        [--gen <dir with prefab_gh*.milo_xbox>] [--label C] [--size 300] [--sheet NAME]

Reads venue_closeups.py's draw dumps (<label>/<capture>.draws.json), finds the character's
draws as venue_closeups does, and per capture:

- `inside`: cloth vertices (any weight >= 5% on a cloth strand) that have gone into the body:
  behind the surface of the nearest vertex of the rest of the character (posed, its normal
  from the posed faces) by more than 0.3 in, within 2 in of it, not counting vertices that are
  so at the bind (a skirt's waistband sits on the hips). `inside_rigid`: the same count for
  where the rigid build would have them this frame (each cloth joint's skinning matrix
  replaced by its first non-cloth ancestor's, from the milo's Trans parents: the joint the
  rigid build folds the strand into), so the two builds compare on the same pose.
- `swing`: the 99th percentile and max of the cloth vertices' distance from that rigid place
  (in).
- `stretch`: the cloth meshes' worst edge against its rest length over the mesh's median
  ratio (as venue_hair / char_inspect.h), and faces past 3x.
- a picture: the character from the front, its left and behind (world space, the camera on
  the cloth), flat-lit, cloth orange, the rest grey, faces with a vertex inside the body or an
  edge past 3x red.

Writes <out_dir>/<label>_cloth.json and <out_dir>/<sheet or label>_cloth.png (rows = captures);
--rigid draws the rigid build's place for the cloth in the same frames (<label>_rigid_...).
"""
import argparse
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import venue_closeups as vc  # noqa: E402
import venue_hair as vh  # noqa: E402

render = vh.render
CLOTH_RGB = (230, 140, 40)
INSIDE = 0.3        # in behind the body's surface
NEAR = 2.0          # ... within this of the nearest body vertex


def normals(pts, faces):
    fn = np.cross(pts[faces[:, 1]] - pts[faces[:, 0]], pts[faces[:, 2]] - pts[faces[:, 0]])
    vn = np.zeros_like(pts)
    for c in range(3):
        np.add.at(vn, faces[:, c], fn)
    return vn / np.maximum(np.linalg.norm(vn, axis=1, keepdims=True), 1e-9)


def nearest(a, b, chunk=2048):
    """Index into b of each a's nearest point, and the distance."""
    idx = np.zeros(len(a), int)
    dist = np.zeros(len(a))
    for s in range(0, len(a), chunk):
        d = np.linalg.norm(a[s:s + chunk, None, :] - b[None, :, :], axis=2)
        idx[s:s + chunk] = np.argmin(d, axis=1)
        dist[s:s + chunk] = d[np.arange(len(idx[s:s + chunk])), idx[s:s + chunk]]
    return idx, dist


def bone_skins(char):
    """Every bone's skinning matrix this frame (rest -> world; the same in every draw, as
    glTFMilo's meshes sit at the origin)."""
    out = {}
    for d, m in char["draws"]:
        for k, b in enumerate(m["bones"]):
            if k < len(d["bone_matrices"]):
                out.setdefault(vc.bone_name(b), np.asarray(d["bone_matrices"][k], float).reshape(4, 4))
    return out


def cloth_parents(gen, prefab, cache={}):
    """Each cloth joint's first ancestor that isn't one (the milo's Trans parents)."""
    if prefab not in cache:
        import milo
        d = milo.MiloDir(os.path.join(gen, prefab + ".milo_xbox"))
        par = {}
        for n in d.names("Trans"):
            try:
                par[vc.bone_name(n)] = vc.bone_name(d.get(n)["parent"])
            except Exception:
                continue
        out = {}
        for n in par:
            if n.startswith(vc.CLOTH):
                p = par[n]
                while p.startswith(vc.CLOTH) and p in par:
                    p = par[p]
                out[n] = p
        cache[prefab] = out
    return cache[prefab]


def garment(faces, n, is_cloth, rest):
    """Vertices on a mesh piece (connected through faces, or sharing a place: split UV seams)
    that holds a cloth vertex."""
    parent = np.arange(n)

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a
    pairs = [(faces[:, 0], faces[:, 1]), (faces[:, 1], faces[:, 2])]
    key = {}
    for v, k in enumerate(map(tuple, np.round(rest, 3))):
        if k in key:
            pairs.append((np.array([v]), np.array([key[k]])))
        else:
            key[k] = v
    for a_, b_ in pairs:
        for a, b in zip(a_, b_):
            ra, rb = find(int(a)), find(int(b))
            if ra != rb:
                parent[ra] = rb
    roots = np.array([find(v) for v in range(n)])
    return np.isin(roots, np.unique(roots[is_cloth]))


def skin(rest, inf, mats):
    """Linear blend skinning of rest positions with one matrix per bone slot."""
    idx = inf[:, :4].astype(int)
    w = inf[:, 4:8].copy()
    w[:, 3] = 1 - w[:, :3].sum(1)       # as the game's (char_inspect.h, venue_pose.py)
    p4 = np.c_[rest, np.ones(len(rest))]
    out = np.zeros((len(rest), 3))
    for k in range(4):
        M = np.stack([mats[i] if 0 <= i < len(mats) else np.eye(4) for i in idx[:, k]])
        out += w[:, k:k + 1] * np.einsum("vi,vij->vj", p4, M)[:, :3]
    return out


def inside_count(p, q, body):
    """Cloth points p (posed) whose nearest body point lies within NEAR and that are more than
    INSIDE behind its surface, and weren't at the bind (q, rest)."""
    bw, bn, br, brn = body
    i, dist = nearest(p, bw)
    now = (np.einsum("ij,ij->i", p - bw[i], bn[i]) < -INSIDE) & (dist < NEAR)
    i0, d0 = nearest(q, br)
    bind = (np.einsum("ij,ij->i", q - br[i0], brn[i0]) < -INSIDE) & (d0 < NEAR)
    return now & ~bind


def analyse(dump_path, meshes, gen, prefab, size, as_rigid=False):
    dump = json.load(open(dump_path, encoding="utf-8"))
    chars = vc.identify(dump, meshes)
    char = next((c for c in chars.values() if c["prefab"] == prefab), None)
    if char is None:
        return None
    faces = vh.faces_of(gen, prefab)
    skins = bone_skins(char)
    frames = {n: skins.get(n) for n in ("pelvis", "spine3")}
    if frames["pelvis"] is None:
        return None
    parents = cloth_parents(gen, prefab)
    cloth_w, cloth_k, body_w = [], [], []
    items, stretch = [], []
    for d, m in char["draws"]:
        world = np.asarray(d["world"], float)
        rest = np.asarray(d["rest"], float)
        f = faces.get(m["mesh"])
        if not len(world) or f is None or f.max() >= len(world):
            continue
        inf = np.asarray(d["influences"], float)
        names = [vc.bone_name(b) for b in m["bones"]]
        cl = [k for k, nm in enumerate(names) if nm.startswith(vc.CLOTH)]
        w_cloth = np.zeros(len(world))
        for k in cl:
            w_cloth += np.where(inf[:, :4].astype(int) == k, inf[:, 4:8], 0.0).sum(1)
        is_cloth = w_cloth >= 0.05
        vn = normals(world, f)
        rn = normals(rest, f)
        if is_cloth.any():
            # the rigid build's place for them: each cloth joint's matrix replaced by its
            # parent's (the rigid build folds the strand into it)
            mats = [skins.get(parents.get(nm, nm), np.asarray(d["bone_matrices"][k], float).reshape(4, 4))
                    if nm.startswith(vc.CLOTH) else np.asarray(d["bone_matrices"][k], float).reshape(4, 4)
                    for k, nm in enumerate(names) if k < len(d["bone_matrices"])]
            rigid = skin(rest, inf, mats)
            cloth_w.append(world[is_cloth])
            cloth_k.append((m["mesh"], np.nonzero(is_cloth)[0], world, rest, rigid))
        # the body: what isn't on the cloth's own garment (the mesh pieces, connected through
        # their faces, that hold no cloth vertex; a skirt's rigid front panel isn't body)
        body = ~garment(f, len(world), is_cloth, rest)
        body_w.append((world[body], vn[body], rest[body], rn[body]))
        flag = np.zeros(len(f), bool)
        if is_cloth.any():
            on = is_cloth[f].any(1)

            def worst_of(pos):
                ratios = []
                for a_, b_ in ((0, 1), (1, 2), (2, 0)):
                    r0 = np.linalg.norm(rest[f[:, a_]] - rest[f[:, b_]], axis=1)
                    r1 = np.linalg.norm(pos[f[:, a_]] - pos[f[:, b_]], axis=1)
                    ratios.append(np.where(r0 > 1e-4, r1 / np.maximum(r0, 1e-4), 1.0))
                ratios = np.stack(ratios, axis=1)
                ratios = ratios / max(float(np.median(ratios)), 1e-6)
                return np.where(on[:, None], ratios, 1.0).max(1)
            worst = worst_of(world)
            flag |= worst > 3.0
            stretch.append((float(worst.max()), int((worst > 3.0).sum()), m["mesh"], float(worst_of(rigid).max())))
        on = is_cloth[f].any(1)
        shown = world
        if as_rigid and is_cloth.any():
            # --rigid: the picture of the rigid build in the same frame
            shown = rigid
            flag = np.zeros(len(f), bool)
        sn = normals(shown, f) if shown is not world else vn
        for part, col in ((on, CLOTH_RGB), (~on, (180, 180, 180))):
            if part.any():
                tex = np.zeros((1, 1, 4), np.uint8)
                tex[..., :3] = col
                tex[..., 3] = 255
                items.append([shown, sn, np.zeros((len(world), 2)), f[part], tex, flag[part], -1])
    if not cloth_w:
        return None
    body = tuple(np.concatenate([b[k] for b in body_w]) for k in range(4))
    inside_total, inside_rigid, swing_all = 0, 0, []
    for mesh, sel, world, rest, rigid in cloth_k:
        p, q, r = world[sel], rest[sel], rigid[sel]
        inside = inside_count(p, q, body)
        inside_total += int(inside.sum())
        inside_rigid += int(inside_count(r, q, body).sum())
        # paint the cloth faces with an inside vertex
        bad = np.zeros(len(world), bool)
        bad[sel[inside]] = True
        for it in items:
            if it[0] is world:
                it[5] = it[5] | bad[it[3]].any(1)
        # how far the simulation has carried them from where the rigid build has them
        swing_all.append(np.linalg.norm(p - r, axis=1))
    swing = np.concatenate(swing_all) if swing_all else np.zeros(1)
    cw = np.concatenate(cloth_w)
    c = np.median(cw, axis=0)
    rad = max(float(np.percentile(np.linalg.norm(cw - c, axis=1), 95)), 6.0)
    # the character's facing from the pelvis's skinning (its rest faces +Y)
    fwd = frames["pelvis"][1, :3].copy()
    fwd[2] = 0
    fwd /= max(np.linalg.norm(fwd), 1e-9)
    left = np.array([-fwd[1], fwd[0], 0.0])
    pics = []
    draw = [tuple(it[:7]) for it in items]
    for name, dirv in (("front", fwd), ("left", -left), ("back", -fwd)):
        cam = render.look_at(c + dirv * rad * 4.2 + np.array([0, 0, rad * 0.4]), c)
        pics.append(render.render(draw, cam, size=size, fov=30.0, title=name))
    return {"capture": os.path.basename(dump_path).split(".")[0], "cloth_verts": int(len(cw)),
            "inside": inside_total, "inside_rigid": inside_rigid, "swing_p99": round(float(np.percentile(swing, 99)), 2),
            "swing_max": round(float(swing.max()), 2),
            "stretch_max": round(max(s[0] for s in stretch), 2) if stretch else None,
            "stretch_rigid": round(max(s[3] for s in stretch), 2) if stretch else None,
            "faces_over_3x": sum(s[1] for s in stretch), "draws_over_3x": sum(1 for s in stretch if s[0] > 3.0),
            "cloth_draws": len(stretch), "pics": pics}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("dumps", nargs="+")
    ap.add_argument("--prefab", required=True)
    ap.add_argument("--gen", default=vc.DEFAULT_GEN)
    ap.add_argument("--label", default="cloth")
    ap.add_argument("--size", type=int, default=300)
    ap.add_argument("--sheet")
    ap.add_argument("--rigid", action="store_true",
                    help="draw the rigid build's cloth in each frame instead (<label>_rigid_cloth.png): an A/B picture")
    a = ap.parse_args()
    from PIL import Image, ImageDraw
    os.makedirs(a.out, exist_ok=True)
    meshes = vc.milo_index(a.gen, os.path.join(a.out, f"milo_index_{a.label}.json"))
    if a.rigid:
        a.label += "_rigid"
    rows, report = [], []
    for p in a.dumps:
        r = analyse(p, meshes, a.gen, a.prefab, a.size, a.rigid)
        if r is None:
            print(f"{os.path.basename(p)}: {a.prefab}'s cloth not found")
            continue
        pics = r.pop("pics")
        report.append(r)
        print(f"{r['capture']}: inside {r['inside']} of {r['cloth_verts']} cloth verts (rigid {r['inside_rigid']}); "
              f"swing p99 {r['swing_p99']} max {r['swing_max']} in; stretch max {r['stretch_max']}x (rigid "
              f"{r['stretch_rigid']}x), {r['faces_over_3x']} faces over 3x")
        row = np.concatenate(pics, axis=1)
        im = Image.fromarray(row)
        ImageDraw.Draw(im).text((6, a.size - 16), f"{r['capture']}  inside {r['inside']} (rigid {r['inside_rigid']})  "
                                f"swing {r['swing_max']}  stretch {r['stretch_max']}x", fill=(255, 230, 0))
        rows.append(np.asarray(im))
    if not rows:
        return
    with open(os.path.join(a.out, f"{a.label}_cloth.json"), "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1)
    per = 2
    blank = np.zeros_like(rows[0])
    grid = [np.concatenate(rows[i:i + per] + [blank] * (per - len(rows[i:i + per])), axis=1)
            for i in range(0, len(rows), per)]
    Image.fromarray(np.concatenate(grid, axis=0)).save(os.path.join(a.out, f"{a.sheet or a.label}_cloth.png"))
    print(f"{a.label}: {len(report)} captures; cloth vertices inside the body {sum(r['inside'] for r in report)} "
          f"(captures with any: {sum(1 for r in report if r['inside'])}; rigid build "
          f"{sum(r['inside_rigid'] for r in report)}); swing max "
          f"{max(r['swing_max'] for r in report):.1f} in; cloth draws over 3x "
          f"{sum(r['draws_over_3x'] for r in report)} of {sum(r['cloth_draws'] for r in report)}, stretch max "
          f"{max((r['stretch_max'] or 0) for r in report):.2f}x (rigid "
          f"{max((r['stretch_rigid'] or 0) for r in report):.2f}x)")


if __name__ == "__main__":
    main()

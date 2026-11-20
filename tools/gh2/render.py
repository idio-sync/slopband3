"""Software-render a skinned .glb (as written by gh2gltf.py) to a PNG, from the glb alone.

usage: render.py <in.glb> <out.png> [--size 640] [--bend <joint>:<deg> ...] [--flat]
                 [--views front,side,back] [--rb3-rest <RB3 skeleton.milo_xbox>]
                 [--focus <joint>[:radius]] [--rest-only]

--focus draws a close-up: only the triangles within radius (default 4) of that joint in each
pose, e.g. `--rb3-rest <skel> --rest-only --focus bone_R-hand.mesh:7` shows a hand as the game
puts it on RB3's rest skeleton (the triangles at the radius are cut, so the edge looks ragged).

Assumes Milo space (Z up, character facing +Y). Skinning is linear blend:
v' = sum_j w_j * v * IBM_j * World_j (row vectors), with World from the node hierarchy, so
the bind-pose image checks that the joints, inverseBindMatrices and weights agree, and
--bend checks the weights by rotating one joint's subtree. A bend turns the joint so that
the direction to its main child swings toward +Y (the character's front) by <deg>.
"""
import argparse
import json
import struct

import numpy as np

CTYPE = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def load_glb(path):
    with open(path, "rb") as f:
        data = f.read()
    magic, ver, total = struct.unpack_from("<III", data, 0)
    if magic != 0x46546C67 or ver != 2:
        raise ValueError("not a glb v2")
    p, js, binc = 12, None, None
    while p < total:
        ln, typ = struct.unpack_from("<II", data, p)
        chunk = data[p + 8:p + 8 + ln]
        if typ == 0x4E4F534A:
            js = json.loads(chunk)
        elif typ == 0x004E4942:
            binc = chunk
        p += 8 + ln
    return js, binc


def accessor(js, binc, i):
    a = js["accessors"][i]
    v = js["bufferViews"][a["bufferView"]]
    n = NCOMP[a["type"]]
    dt = np.dtype(CTYPE[a["componentType"]])
    off = v.get("byteOffset", 0) + a.get("byteOffset", 0)
    stride = v.get("byteStride", 0)
    if stride and stride != n * dt.itemsize:
        raise ValueError("strided accessors not supported")
    arr = np.frombuffer(binc, dtype=dt, count=a["count"] * n, offset=off)
    return arr.reshape(a["count"], n) if n > 1 else arr


def node_local(nd):
    if "matrix" in nd:
        return np.array(nd["matrix"], dtype=np.float64).reshape(4, 4)  # row-vector form
    m = np.eye(4)
    if "rotation" in nd:
        x, y, z, w = nd["rotation"]
        r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                      [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                      [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
        m[:3, :3] = r.T
    if "scale" in nd:
        m[:3, :3] = np.diag(nd["scale"]) @ m[:3, :3]
    if "translation" in nd:
        m[3, :3] = nd["translation"]
    return m


def world_matrices(js, local_override=None):
    nodes = js["nodes"]
    parent = {}
    for i, nd in enumerate(nodes):
        for c in nd.get("children", []):
            parent[c] = i
    cache = {}

    def w(i):
        if i not in cache:
            loc = node_local(nodes[i])
            if local_override and i in local_override:
                loc = local_override[i]
            cache[i] = loc @ w(parent[i]) if i in parent else loc
        return cache[i]

    return [w(i) for i in range(len(nodes))], parent


def rot_about(axis, deg):
    axis = axis / np.linalg.norm(axis)
    t = np.radians(deg)
    k = np.array([[0, -axis[2], axis[1]], [axis[2], 0, -axis[0]], [-axis[1], axis[0], 0]])
    r = np.eye(3) + np.sin(t) * k + (1 - np.cos(t)) * k @ k   # column-vector rotation
    return r.T                                                 # row-vector form


def bend_overrides(js, bends):
    """Turn each bent joint's local matrix so its main child swings toward +Y."""
    nodes = js["nodes"]
    names = {nd.get("name"): i for i, nd in enumerate(nodes)}
    override = {}
    for spec in bends:
        jname, deg = spec.rsplit(":", 1)
        i = names[jname]
        worlds, parent = world_matrices(js, override)
        kids = nodes[i].get("children", [])
        if not kids:
            raise ValueError(f"{jname} has no child to aim with")

        def size(k):
            return 1 + sum(size(c) for c in nodes[k].get("children", []))

        child = max(kids, key=size)
        piv = worlds[i][3, :3]
        d = worlds[child][3, :3] - piv
        axis = np.cross(d, [0.0, 1.0, 0.0])
        if np.linalg.norm(axis) < 1e-6:
            axis = np.array([1.0, 0.0, 0.0])
        R = np.eye(4)
        R[:3, :3] = rot_about(axis, float(deg))
        T1, T2 = np.eye(4), np.eye(4)
        T1[3, :3], T2[3, :3] = -piv, piv
        new_world = worlds[i] @ T1 @ R @ T2
        pw = worlds[parent[i]] if i in parent else np.eye(4)
        override[i] = new_world @ np.linalg.inv(pw)
    return override


def rest_worlds(js, skeleton_path):
    """World matrices with every joint named in RB3's skeleton put at RB3's rest pose:
    what the game's own skeleton does to the mesh before any animation."""
    import os
    import sys
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import milo
    d = milo.MiloDir(skeleton_path)
    worlds, _ = world_matrices(js)
    out = list(worlds)
    for i, nd in enumerate(js["nodes"]):
        if nd.get("name") in d.types:
            m = d.get(nd["name"])["world"].copy()
            u, _, vt = np.linalg.svd(m[:3, :3])
            m[:3, :3] = u @ vt
            out[i] = m
    return out


def gather(js, binc, override=None, worlds=None):
    if worlds is None:
        worlds, _ = world_matrices(js, override)
    skin = js["skins"][0]
    ibm = accessor(js, binc, skin["inverseBindMatrices"]).astype(np.float64).reshape(-1, 4, 4)
    joint_mats = np.stack([ibm[k] @ worlds[j] for k, j in enumerate(skin["joints"])])
    images = {}
    tris = []
    for nd in js["nodes"]:
        if "mesh" not in nd:
            continue
        for prim in js["meshes"][nd["mesh"]]["primitives"]:
            at = prim["attributes"]
            pos = accessor(js, binc, at["POSITION"]).astype(np.float64)
            nrm = accessor(js, binc, at["NORMAL"]).astype(np.float64)
            uv = accessor(js, binc, at["TEXCOORD_0"]).astype(np.float64)
            J = accessor(js, binc, at["JOINTS_0"]).astype(np.int64)
            W = accessor(js, binc, at["WEIGHTS_0"]).astype(np.float64)
            M = np.einsum("vk,vkij->vij", W, joint_mats[J])
            p4 = np.c_[pos, np.ones(len(pos))]
            sp = np.einsum("vi,vij->vj", p4, M)[:, :3]
            sn = np.einsum("vi,vij->vj", nrm, M[:, :3, :3])
            sn /= np.maximum(np.linalg.norm(sn, axis=1, keepdims=True), 1e-9)
            idx = accessor(js, binc, prim["indices"]).astype(np.int64).reshape(-1, 3)
            mat = js["materials"][prim["material"]]
            ti = mat["pbrMetallicRoughness"]["baseColorTexture"]["index"]
            src = js["textures"][ti]["source"]
            if src not in images:
                from PIL import Image
                import io
                im = js["images"][src]
                v = js["bufferViews"][im["bufferView"]]
                raw = binc[v.get("byteOffset", 0):v.get("byteOffset", 0) + v["byteLength"]]
                images[src] = np.asarray(Image.open(io.BytesIO(raw)).convert("RGBA"))
            cutoff = mat.get("alphaCutoff", 0.5) if mat.get("alphaMode") in ("MASK", "BLEND") else -1
            tris.append((sp, sn, uv, idx, images[src], cutoff))
    return tris


def project(p, view):
    if view == "front":   # camera at +Y looking -Y; screen right = -X
        return np.c_[-p[:, 0], p[:, 2], p[:, 1]]
    if view == "back":
        return np.c_[p[:, 0], p[:, 2], -p[:, 1]]
    if view == "side":    # camera at +X (character's right) looking -X; screen right = +Y
        return np.c_[p[:, 1], p[:, 2], p[:, 0]]
    raise ValueError(view)


def render(tris, view, size, bounds, flat=False):
    (x0, x1), (y0, y1) = bounds
    scale = (size - 20) / max(x1 - x0, y1 - y0)
    Wd, Ht = int((x1 - x0) * scale) + 20, int((y1 - y0) * scale) + 20
    color = np.full((Ht, Wd, 3), 235, np.float64)
    zbuf = np.full((Ht, Wd), -np.inf)
    light = np.array([0.4, 0.5, 0.75])
    light /= np.linalg.norm(light)
    lview = project(light[None], view)[0]
    for sp, sn, uv, idx, img, cutoff in tris:
        q = project(sp, view)
        n = project(sn, view)
        sx = (q[:, 0] - x0) * scale + 10
        sy = (y1 - q[:, 1]) * scale + 10
        th, tw = img.shape[:2]
        for a, b, c in idx:
            xs, ys = sx[[a, b, c]], sy[[a, b, c]]
            minx, maxx = int(max(np.floor(xs.min()), 0)), int(min(np.ceil(xs.max()), Wd - 1))
            miny, maxy = int(max(np.floor(ys.min()), 0)), int(min(np.ceil(ys.max()), Ht - 1))
            if minx > maxx or miny > maxy:
                continue
            den = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
            if abs(den) < 1e-12:
                continue
            gy, gx = np.mgrid[miny:maxy + 1, minx:maxx + 1] + 0.5
            l0 = ((ys[1] - ys[2]) * (gx - xs[2]) + (xs[2] - xs[1]) * (gy - ys[2])) / den
            l1 = ((ys[2] - ys[0]) * (gx - xs[2]) + (xs[0] - xs[2]) * (gy - ys[2])) / den
            l2 = 1 - l0 - l1
            inside = (l0 >= -1e-6) & (l1 >= -1e-6) & (l2 >= -1e-6)
            if not inside.any():
                continue
            z = l0 * q[a, 2] + l1 * q[b, 2] + l2 * q[c, 2]
            sub = zbuf[miny:maxy + 1, minx:maxx + 1]
            vis = inside & (z > sub)
            if not vis.any():
                continue
            u = l0 * uv[a, 0] + l1 * uv[b, 0] + l2 * uv[c, 0]
            v = l0 * uv[a, 1] + l1 * uv[b, 1] + l2 * uv[c, 1]
            tx = (np.mod(u, 1.0) * tw).astype(int).clip(0, tw - 1)
            ty = (np.mod(v, 1.0) * th).astype(int).clip(0, th - 1)
            texel = img[ty, tx].astype(np.float64)
            if cutoff >= 0:
                vis &= texel[..., 3] >= cutoff * 255
                if not vis.any():
                    continue
            nn = (l0[..., None] * n[a] + l1[..., None] * n[b] + l2[..., None] * n[c])
            nn /= np.maximum(np.linalg.norm(nn, axis=-1, keepdims=True), 1e-9)
            shade = 0.35 + 0.65 * np.abs(nn @ lview)
            base = np.full_like(texel[..., :3], 200.0) if flat else texel[..., :3]
            col = base * shade[..., None]
            sub[vis] = z[vis]
            color[miny:maxy + 1, minx:maxx + 1][vis] = col[vis]
    return np.clip(color, 0, 255).astype(np.uint8)


def label(img, text):
    from PIL import Image, ImageDraw
    im = Image.fromarray(img)
    ImageDraw.Draw(im).text((8, 6), text, fill=(0, 0, 0))
    return np.asarray(im)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("glb")
    ap.add_argument("out")
    ap.add_argument("--size", type=int, default=640)
    ap.add_argument("--bend", action="append", default=[])
    ap.add_argument("--flat", action="store_true")
    ap.add_argument("--views", default="front,side")
    ap.add_argument("--rb3-rest", metavar="SKELETON_MILO",
                    help="also render with the joints at RB3's rest pose (as in game)")
    ap.add_argument("--focus", metavar="JOINT[:RADIUS]",
                    help="close-up: only triangles within RADIUS (default 4) of that joint, "
                         "in each pose")
    ap.add_argument("--rest-only", action="store_true", help="skip the bind-pose panels")
    a = ap.parse_args()
    js, binc = load_glb(a.glb)
    rest = gather(js, binc)
    raw = [accessor(js, binc, p["attributes"]["POSITION"]) for nd in js["nodes"] if "mesh" in nd
           for p in js["meshes"][nd["mesh"]]["primitives"]]
    dev = max(float(np.abs(t[0] - r).max()) for t, r in zip(rest, raw))
    print(f"bind-pose skinning reproduces POSITION within {dev:.2e} units")
    names = {nd.get("name"): i for i, nd in enumerate(js["nodes"])}
    sets = [("bind", rest, world_matrices(js)[0])]
    if a.bend:
        ov = bend_overrides(js, a.bend)
        sets.append(("bent " + " ".join(a.bend), gather(js, binc, ov), world_matrices(js, ov)[0]))
    if a.rb3_rest:
        rw = rest_worlds(js, a.rb3_rest)
        sets.append(("on RB3 rest skeleton", gather(js, binc, worlds=rw), rw))
    if a.rest_only and len(sets) > 1:
        sets = sets[1:]
    if a.focus:
        jn, _, rad = a.focus.partition(":")
        rad = float(rad or 4.0)
        focused = []
        for title, tris, worlds in sets:
            c = worlds[names[jn]][3, :3]
            keep = []
            for sp, sn, uv, idx, img, cutoff in tris:
                cen = sp[idx].mean(1)
                sel = np.linalg.norm(cen - c, axis=1) < rad
                if sel.any():
                    keep.append((sp, sn, uv, idx[sel], img, cutoff))
            focused.append((f"{title} ({jn})", keep, worlds))
        sets = focused
    panels = []
    for title, tris, _ in sets:
        for view in a.views.split(","):
            if a.focus:
                allp = np.concatenate([project(t[0][np.unique(t[3])], view) for t in tris])
            else:
                allp = np.concatenate([project(t[0], view) for t in rest + (tris if tris is not rest else [])])
            bounds = ((allp[:, 0].min(), allp[:, 0].max()), (allp[:, 1].min(), allp[:, 1].max()))
            panels.append(label(render(tris, view, a.size, bounds, a.flat), f"{title} / {view}"))
    h = max(p.shape[0] for p in panels)
    sheet = np.full((h, sum(p.shape[1] for p in panels), 3), 255, np.uint8)
    x = 0
    for p in panels:
        sheet[:p.shape[0], x:x + p.shape[1]] = p
        x += p.shape[1]
    from PIL import Image
    Image.fromarray(sheet).save(a.out)
    print("wrote", a.out, sheet.shape)


if __name__ == "__main__":
    main()

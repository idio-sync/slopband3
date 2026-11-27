"""Turn an RB3 character milo built by glTFMilo (or the like) back into a skinned .glb, to look
at it with render.py or compare it with our exports: e.g. Rock Band 3 Deluxe's GH3 characters.

usage: milo2glb.py <character.milo_xbox> <out.glb> [--skeleton <RB3 skeleton.milo_xbox>]
                   [--report <out.json>]

Reads Mesh rev 37/38 (milo.read_mesh_rb3): the vertices in mesh space, each mesh's bone list
and offsets. A bone's bind world is inverse(offset) @ mesh world (glTFMilo's offset is the
inverse of the joint's world times the mesh's world). Joints are named like the milo's bones,
parented along RB3's skeleton, at those bind worlds; the meshes keep their own names and
materials (base colour from the Mat's diffuse Tex, decoded with xtex and flipped back, since
glTFMilo flips images vertically). --report writes per-mesh and per-bone data (bind worlds,
influence counts) as JSON for analysis. Nothing of the milo goes in the repo.
"""
import argparse
import io
import json
import os
import sys
from collections import Counter, defaultdict

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import milo  # noqa: E402
import xtex  # noqa: E402
from gh2gltf import DEFAULT_SKELETON, GlbWriter, Skeleton, clean_affine, mat_list, orthonormal  # noqa: E402


def load(path):
    d = milo.MiloDir(path)
    meshes = {}
    for nm in d.names("Mesh"):
        m = d.get(nm)
        meshes[nm] = m
    return d, meshes


def mesh_influences(m):
    """Per vertex: {bone name: weight} (weights renormalised, zero weights dropped)."""
    names = [b for b, _ in m["bones"]]
    out = []
    for w, bi in zip(m["weights"], m["bone_idx"]):
        acc = defaultdict(float)
        for k in range(4):
            if w[k] > 1e-4 and bi[k] < len(names):
                acc[names[bi[k]]] += float(w[k])
        s = sum(acc.values()) or 1.0
        out.append({b: v / s for b, v in acc.items()})
    return out


def bind_worlds(meshes):
    """Bone -> bind world (from the first mesh naming it) and the largest disagreement."""
    bw, dev = {}, {}
    for nm, m in meshes.items():
        for b, off in m["bones"]:
            w = np.linalg.inv(off) @ m["world"]
            if b in bw:
                dev[b] = max(dev.get(b, 0.0), float(np.abs(w - bw[b]).max()))
            else:
                bw[b] = w
    return bw, dev


def texture(d, mat_name, cache):
    if mat_name in cache:
        return cache[mat_name]
    img = None
    if d.types.get(mat_name) == "Mat":
        mt = d.get(mat_name)
        tn = mt.get("diffuse")
        if tn and d.types.get(tn) == "Tex":
            t = d.get(tn)
            if t.get("bitmap"):
                b = t["bitmap"]
                img = xtex.decode(b["levels"][0], b["width"], b["height"], b["encoding"], tiled=False)
                img = np.ascontiguousarray(img[::-1])
    cache[mat_name] = img
    return img


def export(path, out, skel, report=None):
    d, meshes = load(path)
    bw, dev = bind_worlds(meshes)
    joints = sorted(bw, key=lambda j: (len(skel.ancestors(j)), j))
    jindex = {j: i for i, j in enumerate(joints)}
    jparent = {j: next((a for a in skel.ancestors(j) if a in jindex), None) for j in joints}
    g = GlbWriter()
    nodes = []
    jw = {j: orthonormal(bw[j]) for j in joints}
    for j in joints:
        pw = jw[jparent[j]] if jparent[j] else np.eye(4)
        nodes.append({"name": j, "matrix": mat_list(jw[j] @ np.linalg.inv(pw))})
    for j in joints:
        if jparent[j]:
            nodes[jindex[jparent[j]]].setdefault("children", []).append(jindex[j])
    ibm = np.stack([clean_affine(np.linalg.inv(jw[j])) for j in joints]).astype(np.float32)
    skin = {"joints": list(range(len(joints))), "inverseBindMatrices": g.accessor(ibm.reshape(-1, 16), "MAT4", 5126),
            "skeleton": [jindex[j] for j in joints if not jparent[j]][0]}
    roots = [jindex[j] for j in joints if not jparent[j]]
    materials, textures, images, mat_index, cache = [], [], [], {}, {}
    meshes_json, mesh_nodes, rep = [], [], {"meshes": {}, "bones": {}}
    from PIL import Image
    for nm, m in meshes.items():
        infl = mesh_influences(m)
        world = m["world"]
        pos = (np.c_[m["pos"], np.ones(len(m["pos"]))] @ world)[:, :3]
        nrm = m["normal"] @ world[:3, :3]
        nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
        J = np.zeros((len(pos), 4), np.uint16)
        W = np.zeros((len(pos), 4), np.float32)
        hist = Counter()
        for i, acc in enumerate(infl):
            top = sorted(acc.items(), key=lambda kv: -kv[1])[:4]
            hist[len(top)] += 1
            for k, (b, w) in enumerate(top):
                J[i, k] = jindex[b]
                W[i, k] = w
        if m["mat"] not in mat_index:
            img = texture(d, m["mat"], cache)
            if img is None:
                img = np.full((4, 4, 4), 160, np.uint8)
            buf = io.BytesIO()
            Image.fromarray(img, "RGBA").save(buf, "PNG")
            images.append({"bufferView": g.view(buf.getvalue()), "mimeType": "image/png"})
            textures.append({"source": len(images) - 1, "sampler": 0})
            mt = d.get(m["mat"]) if d.types.get(m["mat"]) == "Mat" else {}
            gm = {"name": m["mat"], "pbrMetallicRoughness": {"baseColorTexture": {"index": len(textures) - 1}}}
            if mt.get("alpha_cut") or mt.get("blend") in (2, 3):
                gm["alphaMode"], gm["alphaCutoff"] = "MASK", 0.5
            materials.append(gm)
            mat_index[m["mat"]] = len(materials) - 1
        attrs = {"POSITION": g.accessor(pos.astype(np.float32), "VEC3", 5126, minmax=True),
                 "NORMAL": g.accessor(nrm.astype(np.float32), "VEC3", 5126),
                 "TEXCOORD_0": g.accessor(m["uv"].astype(np.float32), "VEC2", 5126),
                 "JOINTS_0": g.accessor(J, "VEC4", 5123),
                 "WEIGHTS_0": g.accessor(W, "VEC4", 5126)}
        ind = g.accessor(m["faces"].reshape(-1).astype(np.uint16), "SCALAR", 5123, target=34963)
        meshes_json.append({"name": nm, "primitives": [{"attributes": attrs, "indices": ind,
                                                         "material": mat_index[m["mat"]], "mode": 4}]})
        nodes.append({"name": nm, "mesh": len(meshes_json) - 1, "skin": 0})
        mesh_nodes.append(len(nodes) - 1)
        per_bone = Counter()
        for acc in infl:
            for b in acc:
                per_bone[b] += 1
        rep["meshes"][nm] = {"verts": len(pos), "faces": len(m["faces"]), "mat": m["mat"],
                             "showing": m["showing"], "bones": [b for b, _ in m["bones"]],
                             "influences_per_vertex": dict(sorted(hist.items())),
                             "vertices_per_bone": dict(per_bone),
                             "bounds": [pos.min(0).round(3).tolist(), pos.max(0).round(3).tolist()]}
    for j in joints:
        rb = skel.world.get(j)
        rep["bones"][j] = {"bind": np.round(bw[j], 4).tolist(), "mesh_disagreement": dev.get(j, 0.0),
                           "rb3_rest": None if rb is None else np.round(rb, 4).tolist()}
    gltf = {"asset": {"version": "2.0", "generator": "band3 tools/gh2/milo2glb.py"}, "scene": 0,
            "scenes": [{"nodes": roots + mesh_nodes}], "nodes": nodes, "meshes": meshes_json,
            "skins": [skin], "materials": materials, "textures": textures, "images": images,
            "samplers": [{"magFilter": 9729, "minFilter": 9729, "wrapS": 10497, "wrapT": 10497}]}
    g.write(out, gltf)
    if report:
        with open(report, "w", encoding="utf-8") as f:
            json.dump(rep, f, indent=1)
    return rep


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("milo")
    ap.add_argument("out")
    ap.add_argument("--skeleton", default=DEFAULT_SKELETON)
    ap.add_argument("--report")
    a = ap.parse_args()
    rep = export(a.milo, a.out, Skeleton(a.skeleton), a.report)
    for nm, r in rep["meshes"].items():
        print(f"{nm:24s} {r['verts']:6d} v {r['faces']:6d} f  {len(r['bones']):2d} bones  "
              f"infl/vertex {r['influences_per_vertex']}  {r['mat']}")
    print("wrote", a.out)


if __name__ == "__main__":
    main()

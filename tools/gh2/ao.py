"""Ambient occlusion in the vertex colours of glTFMilo's character meshes, baked as RB3's own.

RB3's character meshes carry their occlusion in the vertex colours, written by the Milo tools'
RndAmbientOcclusion (rb3-xenon rndobj/AmbientOcclusion.cpp): for each vertex, rays over the
hemisphere about its normal, a ray that hits something within 48 in counting (distance / 48)^2
of its light, projected onto spherical harmonics (the cosine-weighted visibility):

    R      = Y00 * sum(vis * cos) * 4pi / N          0.886 where nothing is in the way
    A,G,B  = Y1 * sum(vis * cos * dir) * 4pi / N     the linear terms x, y, z, as 0.5 + 0.5 * t

then each vertex averaged half and half with its faces' (the faces' centres, angle-weighted).
The shader's ENABLE_AO (rb3-xenon Shader.cpp; RndShaderMgr::SetMeshInfo) is set for a mesh
whose has_ao_calculation is true, in a venue whose environment has AO on, on a Mat that isn't
prelit: the ambient and the second point light are dimmed by sat(1 + s * (R / 0.886 - 1)) and
point light 0 by the SH visibility toward it over a bare surface's
(out/research/m2_shader_ucode.md 3). glTFMilo sets has_ao_calculation on every mesh whose
material has a normal map and writes its vertex colours white: with A, G, B at 1 the SH term
reads (1, 1, 1) as the direction, so point light 0 was dimmed or not by where it stood. Stock
RB3: every outfit, hair, skin and teeth mesh has it; the eyes and tongue are white with
has_ao_calculation off.

`bake` does the same for the whole character in its bind pose (the milo's vertices), every
mesh casting (so arms shade the torso's sides, collars the neck, fingers each other) and every
mesh but the eyeballs receiving. Rays pass through the back of a single-sided face (RB3's tool
intersects front faces only) and through texels an alpha-cut Mat cuts (hair cards), with the
glb's base-colour alpha. Vertices that share a position and face the same way (UV seams, the
splits glTFMilo makes, meshes meeting at a seam) get one value. 1024 directions a point
(RB3's: 300), turned at random per point, so the noise has no pattern. The eyeball meshes are
left white with has_ao_calculation off, as RB3's. The bind has the mouth shut, which would leave
an open mouth black, so the character is baked twice, as bound and with the jaw open
(JAW_OPEN_DEG about the jaw joint, on the jaw and lower lip weights; the direction terms turned
back to the bind after), each vertex keeping the less occluded of the two; and the mouth's insides
(teeth, GH3's mouth bags: MOUTH_NAME, or small meshes on the jaw and lip joints) only take the
mouth's own meshes' occlusion. Eyeballs in a mesh with the head (GH3's Izzy 2 and Morello) get
the unoccluded values (R 0.886, the linear terms 1.023 x the normal). Only the vertex colours'
4 bytes and the has_ao_calculation byte change; everything else keeps its bytes (checked after
writing).

usage: python -I ao.py <milo> [--glb <glb>] [--dry]   (glb: the one glTFMilo converted, for
       the hair cards' alpha; default <milo stem>.glb beside it)
"""
import json
import os
import re
import struct
import sys
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import matlight  # noqa: E402
import milo  # noqa: E402

MAX_DIST = 48.0          # RB3's kAOMaxDist (in); a hit at d counts (d / 48)^2 of its light
SAMPLES = 1024           # directions over the sphere per point (the hemisphere's half are cast)
EPS = 0.005              # a ray starts this far off the surface (in)
STEP = 1e-3              # past a hit that doesn't count (in)
MAX_PASSES = 24
Y00, Y1 = 0.2820948, 0.48860252
UNOCCLUDED = np.pi * Y00   # R where nothing is in the way, 0.886
# The eyeballs: GH3's meshes weighted to the eye joints, GH2's by name (bound to the head)
EYE_BONES = {"bone_L-eye.mesh", "bone_R-eye.mesh"}
EYE_NAME = re.compile(r"gltf_(eye-[LR]|[LR]-eye)(\.\d+)?\.mesh$")
# The mouth's insides: the teeth (GH2's by name) and small meshes on the jaw and lip joints
# (GH3's teeth and mouth bags, GH2 Rockabilly's). The bind has the mouth shut, so the lips
# would leave them black for when the jaw opens; they're baked with only the mouth's own meshes
# casting (the back teeth still shaded by the front ones and the mouth bag).
MOUTH_NAME = re.compile(r"(teeth|tongue)", re.I)
MOUTH_BONE = re.compile(r"bone_(jaw|.*lip.*)\.mesh$")
NOT_MOUTH = re.compile(r"(moustache|mustache|beard)", re.I)
MOUTH_MAX_VERTS, MOUTH_MAX_SIZE = 600, 7.0
# A second bake opens the jaw (the vertices on the jaw and lower lip joints turned down about the
# jaw joint, linear-blend by their weights) so the teeth and the mouth's insides that are part of
# a head mesh (GH3's Axel, ...) get the light they get when the character sings, not the black
# of a shut mouth. The occlusion's direction terms are turned back to the bind. Each vertex keeps
# the brighter of the two bakes: opened alone, the jaw creases what doesn't follow it (God of
# Rock's beard under the lip went from 0.67 to 0.45).
JAW_OPEN_DEG = 20.0
JAW_BONES = {"bone_jaw.mesh": 1.0, "bone_lowlip_left.mesh": 1.0, "bone_lowlip_mid.mesh": 1.0,
             "bone_lowlip_right.mesh": 1.0, "bone_L-lipcorner.mesh": 0.5, "bone_R-lipcorner.mesh": 0.5}


def jaw_rotation(deg=JAW_OPEN_DEG):
    """Row-vector rotation about x (the character's side axis) taking the front (+y) down."""
    c, s = np.cos(np.radians(deg)), np.sin(np.radians(deg))
    return np.array([[1.0, 0.0, 0.0], [0.0, c, -s], [0.0, s, c]])


def open_jaw(meshes):
    """Move the meshes' jaw vertices to the open pose in place; returns the pivot (or None)."""
    pivot = next((m["jaw"] for m in meshes if m["jaw"] is not None), None)
    if pivot is None:
        return None
    rot = jaw_rotation()
    for m in meshes:
        w = m["jaw_w"][:, None]
        if not w.any():
            continue
        m["pos"] = (1 - w) * m["pos"] + w * ((m["pos"] - pivot) @ rot + pivot)
        n = (1 - w) * m["normal"] + w * (m["normal"] @ rot)
        m["normal"] = n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
    return pivot


def close_jaw_sh(m, sh):
    """The linear terms of the jaw vertices' SH turned back from the open pose to the bind."""
    w = m["jaw_w"][:, None]
    if not w.any():
        return sh
    out = sh.copy()
    out[:, 1:] = (1 - w) * sh[:, 1:] + w * (sh[:, 1:] @ jaw_rotation().T)
    return out


def kind_hair(mat_name):
    return "_hair" in mat_name
SEED = 0x29A               # RB3's BuildSphereStratified seed; any fixed one keeps builds identical


# ---- inputs --------------------------------------------------------------------------------------

def _glb(path):
    with open(path, "rb") as f:
        data = f.read()
    magic, ver, total = struct.unpack_from("<III", data, 0)
    if magic != 0x46546C67 or ver != 2:
        raise ValueError(f"{path}: not a glb v2")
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


def alpha_maps(glb_path, wanted):
    """{Mat name: alpha (H x W float 0..1)} for the glb materials whose Mats are in `wanted`
    (glTFMilo names a material's Mat `<material>.mat`)."""
    import io
    from PIL import Image
    js, binc = _glb(glb_path)
    out = {}
    for m in js.get("materials", []):
        nm = m.get("name", "") + ".mat"
        if nm not in wanted:
            continue
        t = m.get("pbrMetallicRoughness", {}).get("baseColorTexture", {}).get("index")
        if t is None:
            continue
        img = js["images"][js["textures"][t]["source"]]
        bv = js["bufferViews"][img["bufferView"]]
        o = bv.get("byteOffset", 0)
        im = Image.open(io.BytesIO(binc[o:o + bv["byteLength"]]))
        if im.mode not in ("RGBA", "LA"):
            continue          # opaque
        out[nm] = np.asarray(im.convert("RGBA"))[..., 3].astype(np.float32) / 255.0
    return out


def _objects(raw):
    """(header start, [(class, name, start, end)]) of an uncompressed milo, offsets in the file."""
    head, start, sizes, body = matlight._split(raw)
    return start, [(c, n, start + a, start + q) for c, n, a, q in matlight._objects(body)]


def load(milo_path):
    """The milo's meshes and Mats as ao needs them."""
    with open(milo_path, "rb") as f:
        raw = f.read()
    start, objs = _objects(raw)
    d = milo.MiloDir(milo_path)
    mats = {nm: d.get(nm) for nm in d.names("Mat")}
    meshes = []
    for cls, nm, a, q in objs:
        if cls != "Mesh":
            continue
        m = d.get(nm)
        if m.get("mesh_rev") not in (37, 38) or len(m["tail"]) != 2:
            raise ValueError(f"{nm}: not a glTFMilo mesh (rev {m.get('mesh_rev')}, tail {len(m['tail'])} bytes)")
        if raw[a:q] != d.data[nm]:
            raise AssertionError(f"{nm}: the object table and milo.py disagree")
        w = m["world"]
        pos = np.c_[m["pos"], np.ones(len(m["pos"]))] @ w
        nrm = m["normal"] @ w[:3, :3]
        nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-12)
        names = [b for b, _ in m["bones"]]
        eye_w = np.zeros(len(pos))
        mouth_w = np.zeros(len(pos))
        for k in range(4):
            idx = m["bone_idx"][:, k]
            is_eye = np.array([i < len(names) and names[i] in EYE_BONES for i in idx])
            eye_w += np.where(is_eye, m["weights"][:, k], 0.0)
            is_mouth = np.array([i < len(names) and bool(MOUTH_BONE.match(names[i])) for i in idx])
            mouth_w += np.where(is_mouth, m["weights"][:, k], 0.0)
        jaw_w = np.zeros(len(pos))
        for k in range(4):
            idx = m["bone_idx"][:, k]
            share = np.array([JAW_BONES.get(names[i], 0.0) if i < len(names) else 0.0 for i in idx])
            jaw_w += share * m["weights"][:, k]
        jaw = next((np.linalg.inv(o)[3, :3] for b, o in m["bones"] if b == "bone_jaw.mesh"), None)
        diag = float(np.linalg.norm(pos[:, :3].max(0) - pos[:, :3].min(0))) if len(pos) else 0.0
        mouth = bool(MOUTH_NAME.search(nm)) or (
            len(pos) <= MOUTH_MAX_VERTS and diag < MOUTH_MAX_SIZE and float(mouth_w.mean()) >= 0.3
            and not NOT_MOUTH.search(nm) and not kind_hair(m["mat"]))
        meshes.append({"name": nm, "mat": m["mat"], "pos": pos[:, :3], "normal": nrm, "uv": m["uv"],
                       "faces": m["faces"], "color": m["color"], "tail": m["tail"],
                       "verts_at": a + m["_verts_at"], "tail_at": a + m["_tail_at"],
                       "eye_verts": eye_w >= 0.45, "mouth": mouth, "jaw_w": jaw_w, "jaw": jaw,
                       "eye": bool(EYE_NAME.search(nm)) or
                       (bool(len(pos)) and float((eye_w >= 0.45).mean()) > 0.8)})
    return raw, meshes, mats


# ---- rays ----------------------------------------------------------------------------------------

def sphere_dirs(n, rng):
    """RB3's BuildSphereStratified: k x k strata in z and phi, jittered; k = round(sqrt(n))."""
    k = int(np.sqrt(n) + 0.5)
    i, j = np.meshgrid(np.arange(k), np.arange(k), indexing="ij")
    z = -1.0 + (i + rng.random((k, k))) * (2.0 / k)
    phi = (j + rng.random((k, k))) * (2.0 * np.pi / k)
    r = np.sqrt(np.maximum(0.0, 1.0 - z * z))
    d = np.stack([np.cos(phi) * r, np.sin(phi) * r, z], -1).reshape(-1, 3)
    return d / np.linalg.norm(d, axis=1, keepdims=True)


def random_rotations(n, rng):
    q = rng.normal(size=(n, 4))
    q /= np.linalg.norm(q, axis=1, keepdims=True)
    w, x, y, z = q.T
    return np.stack([
        np.stack([1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], -1),
        np.stack([2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)], -1),
        np.stack([2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)], -1)], 1)


class Tracer:
    """Every mesh's triangles in one Embree scene, with what decides whether a hit counts."""

    def __init__(self, meshes, mats, alphas):
        from embreex import rtcore_scene as rtcs
        from embreex.mesh_construction import TriangleMesh
        tris, uvs, two, amap, thr, mouth = [], [], [], [], [], []
        self.alpha = []
        self.prim_of = []           # per mesh: each face's triangle in the scene (-1: degenerate)
        count = 0
        for m in meshes:
            f = m["faces"]
            p = m["pos"][f] if len(f) else np.zeros((0, 3, 3))
            ok = np.linalg.norm(np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]), axis=1) > 1e-9
            ids = np.full(len(f), -1, np.int64)
            ids[ok] = count + np.arange(int(ok.sum()))
            count += int(ok.sum())
            self.prim_of.append(ids)
            if not len(f):
                continue
            mat = mats.get(m["mat"], {})
            a = alphas.get(m["mat"]) if mat.get("alpha_cut") else None
            ai = -1
            if a is not None:
                ai = len(self.alpha)
                self.alpha.append(a)
            tris.append(p[ok])
            uvs.append(m["uv"][f][ok])
            n = int(ok.sum())
            two += [not mat.get("cull", True)] * n
            amap += [ai] * n
            thr += [float(mat.get("alpha_threshold", 0)) / 255.0] * n
            mouth += [m["mouth"]] * n
        self.mouth = np.array(mouth, bool)
        self.tris = np.concatenate(tris).astype(np.float32)
        self.uv = np.concatenate(uvs)
        self.two_sided = np.array(two, bool)
        self.amap = np.array(amap, np.int32)
        self.thr = np.array(thr, np.float32)
        self.scene = rtcs.EmbreeScene()
        self.mesh = TriangleMesh(self.scene, self.tris)

    def _passes(self, prim, u, v, ng, d):
        """Hits that don't count: the back of a single-sided face, a texel the alpha cut cuts."""
        back = (np.einsum("ij,ij->i", ng, d) > 0) & ~self.two_sided[prim]
        cut = np.zeros(len(prim), bool)
        ai = self.amap[prim]
        for k in np.unique(ai[ai >= 0]):
            s = np.nonzero(ai == k)[0]
            t = self.uv[prim[s]]
            w = 1.0 - u[s] - v[s]
            uv = t[:, 0] * w[:, None] + t[:, 1] * u[s][:, None] + t[:, 2] * v[s][:, None]
            a = self.alpha[k]
            h, wd = a.shape
            x = np.floor(np.mod(uv[:, 0], 1.0) * wd).astype(np.int64) % wd
            y = np.floor(np.mod(uv[:, 1], 1.0) * h).astype(np.int64) % h
            cut[s] = a[y, x] < self.thr[prim[s]]
        return back | cut

    def visibility(self, o, d, ray_point=None, ignore=None, ray_mouth=None):
        """Per ray 1 if nothing counts within MAX_DIST, else (distance / MAX_DIST)^2. `ignore`:
        sorted keys point * n_triangles + triangle of the triangles each ray's point (ray_point)
        passes through: its own faces, which a ray leaving at a grazing angle from a vertex of a
        coarse mesh clips (the smooth surface they stand for wouldn't)."""
        n = len(o)
        nt = len(self.tris)
        vis = np.ones(n, np.float32)
        gone = np.zeros(n, np.float32)
        act = np.arange(n)
        o = o.astype(np.float32).copy()
        d = d.astype(np.float32)
        for _ in range(MAX_PASSES):
            if not len(act):
                break
            left = (MAX_DIST - gone[act]).astype(np.float32)
            r = self.scene.run(o[act], d[act], dists=left, output=1)
            hit = r["geomID"] >= 0
            miss = act[~hit]
            vis[miss] = 1.0
            act, prim, t = act[hit], r["primID"][hit], r["tfar"][hit]
            through = self._passes(prim, r["u"][hit], r["v"][hit], r["Ng"][hit], d[act])
            if ignore is not None and len(ignore):
                key = ray_point[act].astype(np.int64) * nt + prim
                k = np.minimum(np.searchsorted(ignore, key), len(ignore) - 1)
                through |= ignore[k] == key
            if ray_mouth is not None:
                through |= ray_mouth[act] & ~self.mouth[prim]   # the mouth: only its own meshes
            stop = act[~through]
            dist = gone[stop] + t[~through]
            vis[stop] = np.where(dist <= MAX_DIST, (dist / MAX_DIST) ** 2, 1.0)
            go = act[through]
            step = t[through] + STEP
            o[go] += d[go] * step[:, None]
            gone[go] += step
            act = go[gone[go] < MAX_DIST]
        return vis

    def sh(self, points, normals, rng, ring_point, ring_tri, mouth=None, chunk=2048):
        """(R, linear xyz) per point: RB3's CalculateAOAtPoint, before its clamps. ring_point,
        ring_tri: (point, triangle) pairs of each point's own faces, which its rays pass;
        mouth: the points only the mouth's meshes shade."""
        base = sphere_dirs(SAMPLES, rng)
        out = np.zeros((len(points), 4))
        nt = len(self.tris)
        for s in range(0, len(points), chunk):
            p, nr = points[s:s + chunk], normals[s:s + chunk]
            sel = (ring_point >= s) & (ring_point < s + len(p)) & (ring_tri >= 0)
            ignore = np.unique((ring_point[sel] - s).astype(np.int64) * nt + ring_tri[sel])
            rot = random_rotations(len(p), rng)
            dirs = np.einsum("pij,kj->pki", rot, base)                  # P x K x 3
            cos = np.einsum("pki,pi->pk", dirs, nr)
            pi_, ki = np.nonzero(cos > 0)
            dd = dirs[pi_, ki]
            org = p[pi_] + nr[pi_] * EPS
            rm = None if mouth is None or not mouth[s:s + chunk].any() else mouth[s:s + chunk][pi_]
            vis = self.visibility(org, dd, pi_, ignore, rm)
            wgt = vis * cos[pi_, ki]
            acc = np.zeros((len(p), 4))
            np.add.at(acc[:, 0], pi_, wgt * Y00)
            for c in range(3):
                np.add.at(acc[:, 1 + c], pi_, wgt * Y1 * dd[:, c])
            out[s:s + chunk] = acc * (4.0 * np.pi / len(base))
        return out


# ---- welding and smoothing -----------------------------------------------------------------------

def weld(meshes, recv, pos_tol=1e-3, cos_min=0.7):
    """Group the receiving vertices of all meshes that share a position (within pos_tol) and
    face the same way (normals within acos(cos_min)): (group of each (mesh, vertex), groups'
    positions and normals)."""
    keys, pos, nrm, owner = [], [], [], []
    for mi in recv:
        m = meshes[mi]
        q = np.round(m["pos"] / pos_tol).astype(np.int64)
        keys.append(q)
        pos.append(m["pos"])
        nrm.append(m["normal"])
        owner.append(np.c_[np.full(len(q), mi), np.arange(len(q))])
    keys, pos, nrm, owner = (np.concatenate(x) for x in (keys, pos, nrm, owner))
    _, cell = np.unique(keys, axis=0, return_inverse=True)
    cell = cell.ravel()
    order = np.argsort(cell, kind="stable")
    group = np.empty(len(cell), np.int64)
    gpos, gnrm = [], []
    bounds = np.r_[0, np.nonzero(np.diff(cell[order]))[0] + 1, len(order)]
    for a, b in zip(bounds[:-1], bounds[1:]):
        idx = order[a:b]
        heads = []          # (group id, normal sum)
        for i in idx:
            for gi, s in heads:
                if np.dot(s / np.linalg.norm(s), nrm[i]) >= cos_min:
                    group[i] = gi
                    s += nrm[i]
                    break
            else:
                gi = len(gpos)
                gpos.append(pos[i])
                gnrm.append(nrm[i].copy())
                heads.append((gi, gnrm[gi]))
                group[i] = gi
    gnrm = np.array(gnrm)
    gnrm /= np.maximum(np.linalg.norm(gnrm, axis=1, keepdims=True), 1e-12)
    vgroup = {}
    for (mi, vi), g in zip(owner, group):
        vgroup.setdefault(int(mi), np.zeros(len(meshes[int(mi)]["pos"]), np.int64))[int(vi)] = g
    return vgroup, np.array(gpos), gnrm


def compute(meshes, mats, alphas, note=print):
    """{mesh index: SH (n x 4) per vertex} for the receiving meshes."""
    rng = np.random.default_rng(SEED)
    tracer = Tracer(meshes, mats, alphas)
    recv = [i for i, m in enumerate(meshes) if not m["eye"] and len(m["faces"])]
    vgroup, gpos, gnrm = weld(meshes, recv)
    t0 = time.time()
    # each welded vertex's own faces (its rays pass them), and each face's: those sharing a
    # vertex with it
    gp, gt = [], []
    for mi in recv:
        f = meshes[mi]["faces"]
        for c in range(3):
            gp.append(vgroup[mi][f[:, c]])
            gt.append(tracer.prim_of[mi])
    gp, gt = np.concatenate(gp), np.concatenate(gt)
    order = np.argsort(gp, kind="stable")
    gp, gt = gp[order], gt[order]
    # a welded vertex is the mouth's when all its vertices are
    g_mouth = np.ones(len(gpos), bool)
    for mi in recv:
        np.logical_and.at(g_mouth, vgroup[mi], meshes[mi]["mouth"])
    g_sh = tracer.sh(gpos, gnrm, rng, gp, gt, g_mouth)
    ptr = np.searchsorted(gp, np.arange(len(gpos) + 1))
    # the faces' centres, each with its vertices' summed normal (SmoothResults)
    fpos, fnrm, fang, fgrp, fmouth = [], [], [], [], []
    for mi in recv:
        m = meshes[mi]
        f = m["faces"]
        p = m["pos"][f]
        fpos.append(p.mean(1))
        s = m["normal"][f].sum(1)
        fnrm.append(s / np.maximum(np.linalg.norm(s, axis=1, keepdims=True), 1e-12))
        ang = np.zeros((len(f), 3))
        for c in range(3):
            e1 = p[:, (c + 1) % 3] - p[:, c]
            e2 = p[:, (c + 2) % 3] - p[:, c]
            e1 /= np.maximum(np.linalg.norm(e1, axis=1, keepdims=True), 1e-12)
            e2 /= np.maximum(np.linalg.norm(e2, axis=1, keepdims=True), 1e-12)
            ang[:, c] = np.arccos(np.clip(np.einsum("ij,ij->i", e1, e2), -1.0, 1.0))
        fang.append(ang)
        fgrp.append(vgroup[mi][f])
        fmouth.append(np.full(len(f), m["mouth"]))
    fpos, fnrm, fang, fgrp, fmouth = (np.concatenate(x) for x in (fpos, fnrm, fang, fgrp, fmouth))
    fp, ft = [], []
    for c in range(3):
        g = fgrp[:, c]
        cnt = ptr[g + 1] - ptr[g]
        fp.append(np.repeat(np.arange(len(g)), cnt))
        starts = np.repeat(ptr[g], cnt)
        within = np.arange(int(cnt.sum())) - np.repeat(np.cumsum(cnt) - cnt, cnt)
        ft.append(gt[starts + within])
    fp, ft = np.concatenate(fp), np.concatenate(ft)
    f_sh = tracer.sh(fpos, fnrm, rng, fp, ft, fmouth)
    acc = np.zeros_like(g_sh)
    tot = np.zeros(len(g_sh))
    for c in range(3):
        np.add.at(acc, fgrp[:, c], f_sh * fang[:, c:c + 1])
        np.add.at(tot, fgrp[:, c], fang[:, c])
    has = tot > 0
    g_final = g_sh.copy()
    g_final[has] = 0.5 * (acc[has] / tot[has, None] + g_sh[has])
    note(f"  ao: {len(gpos)} welded vertices and {len(fpos)} faces of {len(recv)} meshes, "
         f"{len(tracer.tris)} casting triangles, {time.time() - t0:.1f} s")
    return {mi: g_final[vgroup[mi]] for mi in recv}


# ---- writing -------------------------------------------------------------------------------------

def pack(sh):
    """Vertex colour words (as the file has them, big-endian ARGB: A = x, R = the constant
    term, G = y, B = z) from SH values, clamped as RB3's tool does."""
    r = np.clip(sh[:, 0], 0.0, 1.0)
    lin = np.clip(sh[:, 1:], -1.0, 1.0) * 0.5 + 0.5
    b = lambda x: np.clip(np.round(x * 255.0), 0, 255).astype(np.uint32)  # noqa: E731
    return (b(lin[:, 0]) << 24) | (b(r) << 16) | (b(lin[:, 1]) << 8) | b(lin[:, 2])


def bake(milo_path, glb=None, note=print, write=True):
    """Bake and write; returns {mesh name: (ao mean, ao 5th percentile)} (ao = R / 0.886)."""
    raw, meshes, mats = load(milo_path)
    if glb is None:
        cand = os.path.splitext(milo_path)[0] + ".glb"
        glb = cand if os.path.isfile(cand) else None
    cut = {m["mat"] for m in meshes if mats.get(m["mat"], {}).get("alpha_cut")}
    alphas = alpha_maps(glb, cut) if glb and cut else {}
    if cut and not glb:
        note(f"  ao: no glb for {os.path.basename(milo_path)}: alpha-cut Mats cast as opaque")
    bind_normal = [m["normal"] for m in meshes]
    sh = compute(meshes, mats, alphas, note)
    if open_jaw(meshes) is None:
        note(f"  ao: {os.path.basename(milo_path)}: no jaw joint, baked with the mouth as bound")
    else:
        # each vertex keeps the less occluded of the two poses: the open jaw lights the teeth
        # and the mouth's insides, the bind keeps the chin, beard and lips out of the crease
        # the opened jaw makes against what doesn't follow it
        opened = compute(meshes, mats, alphas, note)
        for mi in sh:
            o = close_jaw_sh(meshes[mi], opened[mi])
            sh[mi] = np.where((o[:, 0] > sh[mi][:, 0])[:, None], o, sh[mi])
    out = bytearray(raw)
    stats = {}
    for mi, m in enumerate(meshes):
        if mi in sh:
            s = sh[mi]
            if m["eye_verts"].any():
                # eyeballs in a mesh with the head (GH3's Izzy 2, Morello): unoccluded
                s = s.copy()
                s[m["eye_verts"]] = np.c_[np.full(int(m["eye_verts"].sum()), UNOCCLUDED),
                                          (2.0 * np.pi / 3.0) * Y1 * bind_normal[mi][m["eye_verts"]]]
                sh[mi] = s
            words = pack(sh[mi])
            flag = 1
            ao = sh[mi][:, 0] / UNOCCLUDED
            stats[m["name"]] = (round(float(ao.mean()), 3), round(float(np.percentile(ao, 5)), 3))
        else:
            words = np.full(len(m["pos"]), 0xFFFFFFFF, np.uint32)
            flag = 0
            stats[m["name"]] = None
        for i, w in enumerate(words):
            struct.pack_into(">I", out, m["verts_at"] + 36 * i + 12, int(w))
        out[m["tail_at"] + 1] = flag
    check(raw, bytes(out), meshes)
    if write:
        with open(milo_path, "wb") as f:
            f.write(out)
    eyes = [m["name"] for m in meshes if m["eye"]]
    mouth = [m["name"] for m in meshes if m["mouth"] and not m["eye"]]
    note(f"  ao: {os.path.basename(milo_path)}: {len(sh)} meshes baked"
         + (f", eyes left white: {', '.join(eyes)}" if eyes else "")
         + (f", the mouth's own: {', '.join(mouth)}" if mouth else ""))
    return stats


def check(before, after, meshes):
    """Only the vertex colours and has_ao_calculation bytes differ."""
    if len(before) != len(after):
        raise AssertionError("the milo's length changed")
    mask = np.zeros(len(before), bool)
    for m in meshes:
        for i in range(len(m["pos"])):
            o = m["verts_at"] + 36 * i + 12
            mask[o:o + 4] = True
        mask[m["tail_at"] + 1] = True
    a = np.frombuffer(before, np.uint8)
    b = np.frombuffer(after, np.uint8)
    diff = np.nonzero(a != b)[0]
    if len(diff) and mask[diff].min() == 0:
        raise AssertionError(f"bytes outside the vertex colours changed at {diff[~mask[diff]][:5]}")


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    glb = None
    if "--glb" in sys.argv:
        glb = sys.argv[sys.argv.index("--glb") + 1]
        args = [a for a in args if a != glb]
    stats = bake(args[0], glb, write="--dry" not in sys.argv)
    for nm, s in stats.items():
        print(f"  {nm:40s} " + (f"AO mean {s[0]:.3f}  5th pct {s[1]:.3f}" if s else "white (eyes)"))


if __name__ == "__main__":
    main()

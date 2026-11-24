"""Assemble a Guitar Hero World Tour Create-A-Rocker preset (a story character) and export it as
a skinned .glb, the talents' way (ghwtgltf.Exporter).

usage: carbuild.py <preset, e.g. axel> <out.glb> [--extract DIR] [--no-face] [--no-physique]
                   [--no-removal] [--keep-all-body]

A preset (car.py) names a CAR body (MODELS/CAR/<Sex>/car_<sex>_body.skin), face slider values,
body bone transforms and parts (hair, torso, legs, shoes, accessories), each its own .skin/.tex
skinned to the same rocker skeleton (GH_Rocker_Male/Female, 128 bones). Here (GHWT_FORMAT_NOTES.md,
"Create-A-Rocker assembly"):

- parts: every slot's option `mesh` (+ its `deform_mesh`), materials and textures merged;
- polygon removal: each skin ends in a table (magic 02 14 00 FE, u32 count, u32 0x14, u64 the
  skin's own removal mask, then per removable triangle u64 mask, u32 mesh<<16|v0, u32 v1<<16|v2,
  u32 index offset). A triangle goes when its mask meets another equipped part's mask (the hair
  takes the scalp under it, a vest the trouser waist under it, shoes the trouser hems);
- face sliders: baked into the vertices through the deform rig (GH_Male_Deform / Face_deform,
  the _def meshes weighted to it), as GHWT's cas_part_reskin: each slider's linear map
  (from/to over the group's or entry's min..max, default 0..1, car_rocker_bones.qb) scales,
  translates or turns helper bones; the main skeleton's face bones follow
  (modelupdatemainrigforreskinning);
- physique (additional_bone_transforms, Height/Physique sliders): baked through the main
  skeleton in its bind pose (cas_main_skel_scale), the bones' new positions kept for the bind;
- texture swaps (`replace`/`with` on the body, eyes and age options) substitute the textures.
"""
import argparse
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import car  # noqa: E402
import chnk  # noqa: E402
import ghwtgltf  # noqa: E402
import wtqb  # noqa: E402
import wtskel  # noqa: E402
import wtskin  # noqa: E402
import wttex  # noqa: E402

TAIL_MAGIC = b"\x02\x14\x00\xfe"
# slider values outside their group's min..max (Axel's MouthPosition -1 on a 0..1 group): clamp
# (the editor's reading, cas_get_bone_slider_value) or extrapolate the linear map
CLAMP = True
k = wtqb.qbkey


# ---------------------------------------------------------------- skins and their removal tables
def skin_blocks_end(b, s):
    """The end of the last uv/index/vertex block: where the removal table starts."""
    end = 0
    for m in s.meshes:
        uv_off = struct.unpack_from(">i", b, m.offset + 0x10)[0]
        idx_off, vtx_off = struct.unpack_from(">ii", b, m.offset + 0x58)
        if uv_off >= 0:
            end = max(end, s.scene + uv_off + 32 + m.uv_len)
        if idx_off >= 0:
            end = max(end, s.scene + idx_off + 32 + 2 * m.index_count)
        if vtx_off >= 0:
            q = s.scene + vtx_off
            n1, n2, n3 = struct.unpack_from(">3I", b, q + 0x14)
            q += 0x20
            for _ in range(n1 + n2 + n3):
                q += 16 + 32 * struct.unpack_from(">I", b, q)[0]
            end = max(end, q)
    return end


class Removal:
    """A skin's polygon-removal table: its own mask and its removable triangles."""

    def __init__(self, b, s):
        p = skin_blocks_end(b, s)
        if b[p:p + 4] != TAIL_MAGIC:
            raise ValueError(f"no removal table at {p:#x}")
        n, hs = struct.unpack_from(">II", b, p + 4)
        if hs != 0x14:
            raise ValueError(f"removal table header size {hs:#x}")
        self.mask = struct.unpack_from(">Q", b, p + 12)[0]
        e = np.frombuffer(b, ">u4", n * 5, p + 20).reshape(n, 5).astype(np.int64)
        self.tri_mask = (e[:, 0].astype(np.uint64) << np.uint64(32)) | e[:, 1].astype(np.uint64)
        self.mesh = e[:, 2] >> 16
        self.tri = np.stack([e[:, 2] & 0xFFFF, e[:, 3] >> 16, e[:, 3] & 0xFFFF], 1)


class SkinFile:
    def __init__(self, path):
        self.path = path
        self.b = chnk.load(path)
        self.skin = wtskin.Skin(self.b)
        self.removal = Removal(self.b, self.skin)


class Part:
    def __init__(self, db, slot, desc_id, opt, item):
        self.slot, self.desc_id, self.opt, self.item = slot, desc_id, opt, item
        mesh = opt.get("mesh")
        self.name = os.path.basename(str(mesh)).split(".")[0].lower()
        self.file = SkinFile(car.mesh_file(db, str(mesh)))
        dm = opt.get("deform_mesh")
        self.deform = SkinFile(car.mesh_file(db, str(dm))) if dm else None
        tex = self.file.path[:-len(".skin.xen")] + ".tex.xen"
        self.tex = wttex.load(tex) if os.path.isfile(tex) else None


# ---------------------------------------------------------------- bone transforms
def qmat(q):
    """GH quaternion (x, y, z, w) -> the row-form local rotation (rows are the bone's axes; the
    .ske's locals rebuild its inverse binds to 1e-6 this way)."""
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def euler_rows(deg):
    """Row-vector rotation by Euler degrees about the bone's own X, then Y, then Z."""
    ax, ay, az = np.radians(deg)
    cx, sx, cy, sy, cz, sz = np.cos(ax), np.sin(ax), np.cos(ay), np.sin(ay), np.cos(az), np.sin(az)
    rx = np.array([[1, 0, 0], [0, cx, sx], [0, -sx, cx]])
    ry = np.array([[cy, 0, -sy], [0, 1, 0], [sy, 0, cy]])
    rz = np.array([[cz, sz, 0], [-sz, cz, 0], [0, 0, 1]])
    return rx @ ry @ rz


class Edit:
    def __init__(self):
        self.scale = np.zeros(3)
        self.scale_prop = True
        self.trans = np.zeros(3)
        self.trans_prop = True
        self.rot = np.zeros(3)
        self.rot_prop = True
        self.sources = []


def _vec(v):
    if v is None:
        return np.zeros(3)
    if isinstance(v, tuple):
        return np.array(v, float)
    return np.full(3, float(v))


def mapped_value(spec, slider, group):
    """GetBoneMappedValue as cas_get_slider_linearmap_values sets it up: `from` (0 when absent)
    at the slider's min, `to` at its max (the entry's min/max, else the group's, else 0..1:
    cas_get_min/max_bone_slider's defaults), linear in between and beyond."""
    if slider == "value_only":
        return _vec(spec.get("value"))
    lo = spec.get("min", group.get("min", 0.0) if group is not None else 0.0)
    hi = spec.get("max", group.get("max", 1.0) if group is not None else 1.0)
    a, b = _vec(spec.get("from")), _vec(spec.get("to"))
    t = (float(slider) - float(lo)) / (float(hi) - float(lo))
    return a + t * (b - a)


def add_edit(edits, db, bone_info, slider, group, note):
    bone = int(bone_info.get("bone"))
    e = edits.setdefault(bone, Edit())
    for kind in ("scaling", "translation", "rotation"):
        spec = bone_info.get(kind)
        if spec is None:
            continue
        flags = {db.name(f) for f in spec.flags()}
        v = mapped_value(spec, slider, group)
        prop = "no_propagate" not in flags
        if "model_space" in flags or "bone_space" in flags:
            note(f"  {db.name(bone)} {kind}: flags {sorted(flags)} not handled (treated as local)")
        if kind == "scaling":
            e.scale += v
            e.scale_prop = e.scale_prop and prop
        elif kind == "translation":
            e.trans += v
            e.trans_prop = e.trans_prop and prop
        else:
            e.rot += v
            e.rot_prop = e.rot_prop and prop
        e.sources.append(f"{kind} {np.round(v, 4).tolist()}{'' if prop else ' np'}")


def slider_edits(db, table, values, note):
    """Edits from a slider table (CAR_Bones_Male_Face, ...) and a preset's `bones` struct."""
    edits = {}
    vals = {int(kk): v for kk, v in values} if values else {}
    for group in db.roots[k(table)]:
        g = int(group.get("group_name"))
        if g not in vals:
            continue
        lo, hi = group.get("min", 0.0), group.get("max", 1.0)
        s = float(vals[g])
        out = ""
        if not lo <= s <= hi:
            if CLAMP:
                out = f" (outside {lo:g}..{hi:g}: clamped, as cas_get_bone_slider_value reads it)"
                s = min(max(s, lo), hi)
            else:
                out = f" (outside {lo:g}..{hi:g}: extrapolated)"
        note(f"slider {db.name(g)} = {s:g}{out}")
        for bi in group.get("bones") or []:
            add_edit(edits, db, bi, s, group, note)
    return edits


def transform_edits(db, transforms, note):
    edits = {}
    for t in transforms or []:
        add_edit(edits, db, t, "value_only", None, note)
    return edits


def pose(sk, edits, trans_space="local"):
    """(K, W): per bone the row-vector skinning matrix (bind -> edited) and the edited world
    without the bone's own non-propagating parts, from the skeleton's bind locals.
    Scale is in the bone's frame (X along the bone); translation adds to the local translation
    (the parent's frame); rotation turns the bone in its own frame. A non-propagating edit moves
    only the bone's own vertices, not its children."""
    n = sk.n
    Wb = sk.world
    W = [None] * n          # world the children hang from
    K = np.zeros((n, 4, 4))
    order = sorted(range(n), key=lambda i: len(sk.ancestors(i)))
    for i in order:
        e = edits.get(sk.keys[i])
        Lb = Wb[i] @ (np.linalg.inv(Wb[sk.parent[i]]) if sk.parent[i] >= 0 else np.eye(4))
        R = Lb[:3, :3].copy()
        t = Lb[3, :3].copy()
        own_extra = np.eye(4)
        if e is not None:
            dR = euler_rows(e.rot)
            if e.rot_prop:
                R = dR @ R
            else:
                own_extra[:3, :3] = dR @ own_extra[:3, :3]
        P = W[sk.parent[i]] if sk.parent[i] >= 0 else np.eye(4)
        dt = np.zeros(3)
        if e is not None and e.trans.any():
            ts = trans_space(sk, i) if callable(trans_space) else trans_space
            if ts == "own":
                dt = e.trans @ R
            elif ts == "model":
                dt = e.trans @ np.linalg.inv(P[:3, :3])
            else:
                dt = e.trans.copy()
            if e.trans_prop:
                t = t + dt
        L = np.eye(4)
        L[:3, :3] = R
        L[3, :3] = t
        Wi = L @ P
        S = np.eye(4)
        if e is not None:
            S[:3, :3] = np.diag(1.0 + e.scale)
        own = own_extra @ S @ Wi
        if e is not None and not e.trans_prop:
            own = own.copy()
            own[3, :3] += dt @ P[:3, :3]
        W[i] = (S @ Wi) if (e is not None and e.scale_prop) else Wi
        K[i] = np.linalg.inv(Wb[i]) @ own
    return K, W


def skin_vertices(pos, nrm, bones, weights, K):
    """Linear blend with row-vector matrices; normals through the blended 3x3's inverse transpose."""
    M = np.einsum("vk,vkij->vij", weights, K[bones])
    p = np.einsum("vi,vij->vj", np.c_[pos, np.ones(len(pos))], M)[:, :3]
    A = M[:, :3, :3]
    n = np.einsum("vi,vij->vj", nrm, np.linalg.inv(A).transpose(0, 2, 1))
    n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
    return p, n


def match_vertices(src, dst):
    """For each dst vertex the index of the src vertex at the same position (the _def meshes hold
    the same vertices in another order)."""
    key = {}
    for i, p in enumerate(np.round(src, 5).tolist()):
        key.setdefault(tuple(p), i)
    out = np.full(len(dst), -1, np.int64)
    miss = []
    for i, p in enumerate(np.round(dst, 5).tolist()):
        j = key.get(tuple(p))
        if j is None:
            miss.append(i)
        else:
            out[i] = j
    for i in miss:
        out[i] = int(np.argmin(((src - dst[i]) ** 2).sum(1)))
    return out, len(miss)


# ---------------------------------------------------------------- the assembled model
class AsmMesh:
    """A part's mesh with baked positions/normals and its removed triangles dropped."""

    def __init__(self, m, keep):
        for a in ("material", "single_bone", "vertex_count", "uv", "uv_sets", "bones", "weights",
                  "pieces", "colors", "flags", "uv_stride", "prim"):
            setattr(self, a, getattr(m, a, None))
        self.pos = m.pos.copy()
        self.normal = m.normal.copy()
        self._tris = m.triangles()
        self.keep = keep

    def triangles(self):
        return self._tris if self.keep is None else self._tris[self.keep]


class AsmSkin:
    def __init__(self):
        self.materials, self.meshes, self.mat_by_checksum = [], [], {}
        self.sources = []       # (part label, mesh index in its skin)


class SwappedTexture:
    def __init__(self, checksum, img):
        self.checksum = checksum
        self._t = img
        self.gpu_format = img.gpu_format
        self.format_name = img.format_name
        self.width, self.height = img.width, img.height

    def decode(self):
        return self._t.decode()

    def __repr__(self):
        return f"<swap {self.checksum:08x} <- {self._t!r}>"


def swap_keys(path):
    p = str(path)
    out = set()
    for v in (p, p.replace("/", "\\"), p.replace("\\", "/"), p.replace("\\\\", "\\")):
        out.add(k(v))
    return out


class Assembly:
    def __init__(self, preset, extract=car.DEFAULT_EXTRACT, face=True, physique=True, removal=True, log=None):
        self.log = log if log is not None else []
        self.db = db = car.Db(extract)
        self.p = db.preset(preset)
        self.preset = str(self.p.get("name"))
        app = self.p.get("appearance")
        body_item = app.get("cas_body")
        self.body_opt = db.option("cas_body", body_item.get("desc_id"))
        self.female = bool(self.body_opt.get("is_female"))
        self.gender = "female" if self.female else "male"
        self.note(f"preset {self.preset}: body {body_item.get('desc_id')!r} ({self.gender})")
        self.parts = [Part(db, "cas_body", body_item.get("desc_id"), self.body_opt, body_item)]
        self.swaps = {}         # texture key -> img path
        self._add_swaps(self.body_opt, "body")
        for slot, d, opt, item in car.appearance_rows(db, self.p):
            if slot in ("cas_body", "cas_physique") or d is None or str(d) == "None":
                continue
            if opt is None:
                self.note(f"{slot} {d!r}: option not found; skipped")
                continue
            self._add_swaps(opt, slot)
            if opt.get("mesh"):
                self.parts.append(Part(db, slot, d, opt, item))
                pt = self.parts[-1]
                self.note(f"part {slot}: {d!r} -> {pt.name} ({len(pt.file.skin.meshes)} meshes, mask "
                          f"{pt.file.removal.mask:016x}, {len(pt.file.removal.tri)} removable tris"
                          f"{', deform mesh' if pt.deform else ''})")
            if item.get("chosen_materials") or item.get("cap"):
                self.note(f"  {slot}: colour swaps/cap layers present: NOT applied yet")
        self.skel_name = str(self.body_opt.get("skeleton"))
        self.gsk = wtskel.load(name=self.skel_name)
        self.deform_skel = wtskel.load(name=db.name(self.body_opt.get("deform_skel")))
        self.keep = self.removal() if removal else {}
        self.baked = {}     # (part index, mesh index) -> (pos, normal)
        if face:
            self.bake_face()
        if physique:
            self.bake_physique()

    def note(self, s):
        self.log.append(s)

    def _add_swaps(self, opt, label):
        for kk in ("replace", "replace2", "replace3", "replace4", "replace5"):
            r = opt.get(kk)
            if not r:
                continue
            w = opt.get("with" + kk[7:])
            f = car.tex_file(self.db, str(w))
            if f is None:
                self.note(f"swap {label}: {w} not found")
                continue
            for key in swap_keys(r):
                self.swaps[key] = f
            self.note(f"swap {label}: {os.path.basename(str(r))} -> {os.path.basename(f)}")

    # ------------------------------------------------------------ removal
    def removal(self):
        keep = {}
        masks = [pt.file.removal.mask for pt in self.parts]
        for pi, pt in enumerate(self.parts):
            other = 0
            for pj, m in enumerate(masks):
                if pj != pi:
                    other |= m
            rem = pt.file.removal
            hit = (rem.tri_mask & np.uint64(other)) != 0
            for mi, m in enumerate(pt.file.skin.meshes):
                tris = m.triangles()
                kp = np.ones(len(tris), bool)
                sel = hit & (rem.mesh == mi)
                if sel.any():
                    look = {tuple(sorted(t)): j for j, t in enumerate(tris.tolist())}
                    for t in rem.tri[sel].tolist():
                        j = look.get(tuple(sorted(t)))
                        if j is not None:
                            kp[j] = False
                keep[pi, mi] = kp
                if (~kp).any():
                    self.note(f"removal: {pt.name} mesh {mi}: {int((~kp).sum())} of {len(tris)} triangles "
                              f"hidden by the other parts' masks")
        return keep

    # ------------------------------------------------------------ face sliders
    def bake_face(self):
        db = self.db
        body_item = self.parts[0].item
        table = db.name(self.body_opt.get("deform_bones"))
        edits = slider_edits(db, table, body_item.get("bones"), self.note)
        if not edits:
            self.note("face: no sliders")
            return
        dsk = self.deform_skel
        for bk, e in edits.items():
            self.note(f"  deform {db.name(bk)}: " + "; ".join(e.sources))
        K, _ = pose(dsk, edits)
        for pi, pt in enumerate(self.parts):
            if pt.deform is None:
                continue
            for mi, m in enumerate(pt.file.skin.meshes):
                d = pt.deform.skin.meshes[mi]
                dp, dn = skin_vertices(d.pos, d.normal, d.bones, d.weights, K)
                idx, miss = match_vertices(d.pos, m.pos)
                pos, nrm = self.current(pi, mi)
                disp = dp[idx] - d.pos[idx]
                # normals: the change of the def normal applied as a rotation is overkill here;
                # take the deformed def normal where the base normals agree
                same = (np.abs(d.normal[idx] - nrm).sum(1) < 1e-3)
                new_n = np.where(same[:, None], dn[idx], nrm)
                self.baked[pi, mi] = (pos + disp, new_n)
                self.note(f"face: {pt.name} mesh {mi}: max move {np.abs(disp).max() * 39.37:.2f} in"
                          f"{f', {miss} vertices matched by nearest' if miss else ''}")
        # the main skeleton's face bones follow their deform-rig twins
        moved = 0
        worlds = self.gsk.world.copy()
        for i, kk in enumerate(self.gsk.keys):
            j = dsk.index.get(kk)
            if j is None or i == 0:
                continue
            p = np.r_[worlds[i][3, :3], 1.0] @ K[j]
            if np.linalg.norm(p[:3] - worlds[i][3, :3]) > 1e-6:
                moved += 1
                worlds[i][3, :3] = p[:3]
        # bones without a twin under the head (accessories) ride with the head's twin
        self._set_worlds(worlds)
        self.note(f"face: {moved} main-skeleton bones moved with their deform-rig twins")

    def _set_worlds(self, worlds):
        """New bind worlds for the main skeleton (pose() takes the locals from the worlds)."""
        sk = self.gsk
        sk.world = np.array(worlds)
        sk.ibm = np.stack([np.linalg.inv(w) for w in sk.world])

    def current(self, pi, mi):
        if (pi, mi) in self.baked:
            return self.baked[pi, mi]
        m = self.parts[pi].file.skin.meshes[mi]
        return m.pos.copy(), m.normal.copy()

    # ------------------------------------------------------------ physique
    def bake_physique(self):
        db = self.db
        phys = self.p.get("appearance").get("cas_physique")
        if phys is None:
            return
        popt = db.option("cas_physique", phys.get("desc_id"))
        edits = {}
        if phys.get("bones") and popt is not None and popt.get("deform_bones"):
            edits.update(slider_edits(db, db.name(popt.get("deform_bones")), phys.get("bones"), self.note))
        for bk, e in transform_edits(db, phys.get("additional_bone_transforms"), self.note).items():
            if bk in edits:
                a = edits[bk]
                a.scale += e.scale
                a.trans += e.trans
                a.rot += e.rot
                a.scale_prop &= e.scale_prop
                a.trans_prop &= e.trans_prop
                a.rot_prop &= e.rot_prop
                a.sources += e.sources
            else:
                edits[bk] = e
        if not edits:
            self.note("physique: none")
            return
        for bk, e in edits.items():
            self.note(f"  physique {db.name(bk)}: " + "; ".join(e.sources))
        K, W = pose(self.gsk, edits)
        for pi, pt in enumerate(self.parts):
            for mi, m in enumerate(pt.file.skin.meshes):
                pos, nrm = self.current(pi, mi)
                p, n = skin_vertices(pos, nrm, m.bones, m.weights, K)
                self.baked[pi, mi] = (p, n)
        # the bind: each bone where the edits put it (its own non-propagating scale/turn left
        # out: the mesh carries those), orientation re-orthonormalised
        worlds = []
        for i in range(self.gsk.n):
            w = np.array(W[i])
            for r in range(3):
                w[r, :3] /= np.linalg.norm(w[r, :3])
            worlds.append(w)
        before = self.gsk.world.copy()
        self._set_worlds(worlds)
        mv = np.linalg.norm(self.gsk.world[:, 3, :3] - before[:, 3, :3], axis=1) * 39.37
        top = np.argsort(-mv)[:6]
        self.note("physique: bones moved (in): " + ", ".join(
            f"{db.name(self.gsk.keys[i])} {mv[i]:.2f}" for i in top if mv[i] > 0.005))

    # ------------------------------------------------------------ assembled skin
    def assembled(self):
        s = AsmSkin()
        seen = set()
        for pi, pt in enumerate(self.parts):
            for m in pt.file.skin.materials:
                if m.checksum in seen:
                    continue
                seen.add(m.checksum)
                s.materials.append(m)
                s.mat_by_checksum[m.checksum] = m
            for mi, m in enumerate(pt.file.skin.meshes):
                am = AsmMesh(m, self.keep.get((pi, mi)))
                if (pi, mi) in self.baked:
                    am.pos, am.normal = self.baked[pi, mi]
                if len(am.triangles()) == 0:
                    self.note(f"{pt.name} mesh {mi}: every triangle removed; left out")
                    continue
                s.meshes.append(am)
                s.sources.append((pt.name, mi))
        return s

    def texdicts(self):
        out = [pt.tex for pt in self.parts if pt.tex is not None]
        return out


class CarExporter(ghwtgltf.Exporter):
    def __init__(self, asm, rb3, ghwt_global, bind="gh3", global_tex=wttex.DEFAULT_GLOBAL_TEX, **kw):
        body = asm.parts[0].file.path
        super().__init__(body, rb3, ghwt_global, bind, skel_name=asm.skel_name, global_tex=global_tex,
                         log=asm.log, **kw)
        self.asm = asm
        self.path = body
        self.outfit = asm.preset.lower().replace(" ", "")
        self.skin = asm.assembled()
        self.texdicts = asm.texdicts() + (wttex.load_global(global_tex) if global_tex else [])
        self.gsk = asm.gsk
        self.baked_normals = {}
        self._second_uv_set()
        self._swapped = {}
        for key, f in asm.swaps.items():
            self._swapped[key] = SwappedTexture(key, wttex.load_img(f))
        self.note(f"assembled {asm.preset}: {len(self.skin.meshes)} meshes, {len(self.skin.materials)} materials "
                  f"from {', '.join(pt.name for pt in asm.parts)}")

    def texture(self, checksum):
        t = getattr(self, "_swapped", {}).get(checksum)
        if t is not None:
            return t
        return super().texture(checksum)


def export(preset, out, extract=car.DEFAULT_EXTRACT, rb3_skeleton=ghwtgltf.DEFAULT_SKELETON, face=True,
           physique=True, removal=True, **kw):
    log = []
    asm = Assembly(preset, extract, face=face, physique=physique, removal=removal, log=log)
    rb3 = ghwtgltf.Skeleton(rb3_skeleton, asm.gender)
    gpak = os.path.join(extract, "DATA", "COMPRESSED", "ZONES", "global.pak.xen")
    gtex = os.path.join(extract, "DATA", "COMPRESSED", "PAK", "global_model_tex.pak.xen")
    ex = CarExporter(asm, rb3, gpak, "gh3", global_tex=gtex, names=car.wtnames.load(), **kw)
    ex.note(f"gender rest: {asm.gender}")
    ex.export(out)
    rep = os.path.splitext(out)[0] + ".report.txt"
    with open(rep, "w", encoding="utf-8") as f:
        f.write("\n".join(ex.log) + "\n")
    return ex


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("preset")
    ap.add_argument("out")
    ap.add_argument("--extract", default=car.DEFAULT_EXTRACT)
    ap.add_argument("--no-face", action="store_true")
    ap.add_argument("--no-physique", action="store_true")
    ap.add_argument("--no-removal", action="store_true")
    ap.add_argument("--reweight")
    ap.add_argument("--extrapolate", action="store_true", help="slider values past min..max extrapolate")
    a = ap.parse_args()
    global CLAMP
    CLAMP = not a.extrapolate
    ex = export(a.preset, a.out, a.extract, face=not a.no_face, physique=not a.no_physique,
                removal=not a.no_removal, reweight=a.reweight)
    print("\n".join(ex.log))


if __name__ == "__main__":
    main()

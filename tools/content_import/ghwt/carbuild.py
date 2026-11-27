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
import gh3gltf  # noqa: E402  (tools/gh3 is on the path through ghwtgltf)
import wtqb  # noqa: E402
import wtskel  # noqa: E402
import wtskin  # noqa: E402
import wttex  # noqa: E402

TAIL_MAGIC = b"\x02\x14\x00\xfe"
# slider values outside their group's min..max (Axel's MouthPosition -1 on a 0..1 group): clamp
# (the editor's reading, cas_get_bone_slider_value) or extrapolate the linear map
CLAMP = True
# albedo gains fitted by colourfit.py (medians over the 17 preset photos; see its docstring)
HAIR_GAIN = 1.9
SKIN_GAIN = 1.12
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


MOUTH_WORDS = ("mouth", "lip")


def group_touches_mouth(db, group):
    return any(any(w in db.name(bi.get("bone")).lower() for w in MOUTH_WORDS) for bi in group.get("bones") or [])


def slider_edits(db, table, values, note, keep=None):
    """Edits from a slider table (CAR_Bones_Male_Face, ...) and a preset's `bones` struct.
    keep(group) -> False drops a group."""
    edits = {}
    vals = {int(kk): v for kk, v in values} if values else {}
    for group in db.roots[k(table)]:
        g = int(group.get("group_name"))
        if g not in vals:
            continue
        if keep is not None and not keep(group):
            note(f"slider {db.name(g)} = {float(vals[g]):g}: left out (--face nomouth)")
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


class _ImgTexture:
    """A baked diffuse (RGBA array) standing in for a texture."""

    def __init__(self, checksum, rgba, like):
        self.checksum = checksum
        self._a = rgba
        self.gpu_format = like.gpu_format
        self.format_name = like.format_name + "+baked"
        self.height, self.width = rgba.shape[:2]

    def decode(self):
        return self._a


def swap_keys(path):
    p = str(path)
    out = set()
    for v in (p, p.replace("/", "\\"), p.replace("\\", "/"), p.replace("\\\\", "\\")):
        out.add(k(v))
    return out


class Assembly:
    def __init__(self, preset, extract=car.DEFAULT_EXTRACT, face="nomouth", physique=True, removal=True, log=None,
                 db=None, acc_pak=None):
        self.log = log if log is not None else []
        if face is True:
            face = "all"
        self.face_mode = face or "none"
        self.db = db = db if db is not None else car.Db(extract)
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
            if item.get("cap"):
                self.note(f"  {slot}: cap layers present: NOT applied")
        gpak = os.path.join(extract, "DATA", "COMPRESSED", "ZONES", "global.pak.xen")
        self.skel_name = str(self.body_opt.get("skeleton"))
        self.gsk = wtskel.load(gpak, name=self.skel_name)
        self._acc_skeletons(extract, acc_pak=acc_pak)
        self.deform_skel = wtskel.load(gpak, name=db.name(self.body_opt.get("deform_skel")))
        self.keep = self.removal() if removal else {}
        self.baked = {}     # (part index, mesh index) -> (pos, normal)
        if self.face_mode != "none":
            self.bake_face()
        self.note(f"face mode: {self.face_mode}")
        if physique:
            self.bake_physique()

    def note(self, s):
        self.log.append(s)

    def _acc_skeletons(self, extract, acc_pak=None):
        """A part with accessory bones (hair strands, coat tails, skirt panels) names its own
        skeleton (`acc_skeleton`, PAK/cas_acc_bones.pak: a full 128-bone .ske in a GZ wrapper,
        "GZ\\0\\0", u32 size, u32, u32 0, raw deflate). Its `acc_bones` take that skeleton's parents
        and binds: GH_Rocker_Male's own accessory bones hang elsewhere (folded into the pelvis,
        Axel's hair moved with his hips)."""
        import zlib
        import wtpak
        gh_dir = os.path.normpath(os.path.join(HERE, "..", "gh"))
        if gh_dir not in sys.path:
            sys.path.insert(0, gh_dir)
        import skeleton as gh3skel
        pak = acc_pak
        for pt in self.parts:
            name = pt.opt.get("acc_skeleton")
            bones = pt.opt.get("acc_bones") or []
            if not name or not bones:
                continue
            if pak is None:
                pak = {e.full: e for e in wtpak.Pak(os.path.join(extract, "DATA", "COMPRESSED", "PAK",
                                                                 "cas_acc_bones.pak.xen")).entries if e.ext() == ".ske"}
            e = pak.get(int(name) if isinstance(name, wtqb.Key) else k(str(name)))
            if e is None:
                self.note(f"{pt.name}: accessory skeleton {self.db.name(name)} not found")
                continue
            d = e.data
            if d[:2] == b"GZ":
                d = zlib.decompressobj(-15).decompress(d[16:])
            ask = gh3skel.Skeleton(d, self.db.name(name))
            moved = []
            for b in bones:
                i = self.gsk.index.get(int(b))
                j = ask.index.get(int(b))
                if i is None or j is None:
                    continue
                pj = ask.parent[j]
                self.gsk.parent[i] = self.gsk.index.get(ask.keys[pj], -1) if pj >= 0 else -1
                self.gsk.world[i] = ask.world[j]
                self.gsk.ibm[i] = ask.ibm[j]
                moved.append(f"{self.db.name(b)}<{self.db.name(ask.keys[pj]) if pj >= 0 else '-'}")
            self.note(f"{pt.name}: accessory bones from {self.db.name(name)}: " + ", ".join(moved))

    def chosen_colours(self):
        """material checksum -> 0..1 RGB from the preset's chosen_materials: on the body by
        material group (`skin`, `Eyes`: the body's material_groups), on a part `materialN` is
        the Nth name of the option's `materials` list (all its materials when the option says
        modify_all_materials or lists none). The colour's `diffuse` replaces the material's
        diffuse colour register (car_shaders.qb: m_psPass0MaterialColor, the hair's
        m_psDiffuseColor)."""
        db = self.db
        out = {}
        for pt in self.parts:
            # the option's own chosen_materials are its defaults (F_Rock_Hair_Bass's purple, Judy's
            # red/purple-blue); the preset's override them key by key
            cm = wtqb.Struct()
            own = pt.item.get("chosen_materials") or []
            keys = {int(kk) for kk, _ in own}
            for kk, v in (pt.opt.get("chosen_materials") or []):
                if int(kk) not in keys:
                    cm.append((kk, v))
            cm.extend(own)
            if not cm:
                continue
            mats = pt.file.skin.materials
            by_name = {m.checksum: m for m in mats}     # a material's key is its name's
            n_given = len([1 for kk, _ in cm if db.name(kk).startswith("material")])
            for kk, colour in cm:
                slot = db.name(kk)
                rgb = db.color(colour)
                if rgb is None:
                    self.note(f"colour {slot}={colour!r} on {pt.name}: not in color_lookup_table")
                    continue
                targets = []
                if pt.slot == "cas_body":
                    for g in pt.opt.get("material_groups") or []:
                        if db.name(g.get("desc_id")).lower() == slot.lower() or str(g.get("desc_id")).lower() == slot.lower():
                            targets = [by_name.get(int(k(str(n))) if not isinstance(n, wtqb.Key) else int(n))
                                       for n in g.get("materials")]
                else:
                    names = pt.opt.get("materials") or []
                    idx = int(slot[8:]) if slot.startswith("material") and slot[8:].isdigit() else None
                    if not names:
                        # no list (hair, modify_all_materials): one colour takes every material,
                        # several go to the skin's materials in order
                        if n_given <= 1:
                            targets = list(mats)
                        elif idx is not None and idx <= len(mats):
                            targets = [mats[idx - 1]]
                    elif idx is not None and idx <= len(names):
                        n = names[idx - 1]
                        targets = [by_name.get(int(n) if isinstance(n, wtqb.Key) else k(str(n)))]
                    elif idx is not None:
                        # past the list (Judy's skirt material3): <part>_Primary's sibling by name
                        first = db.name(names[0]) if isinstance(names[0], wtqb.Key) else str(names[0])
                        suff = {1: "_Primary", 2: "_Secondary", 3: "_Tertiary", 4: "_Quaternary"}.get(idx)
                        if suff and first.endswith("_Primary"):
                            targets = [by_name.get(k(first[:-len("_Primary")] + suff))]
                targets = [m for m in targets if m is not None]
                for m in targets:
                    out[m.checksum] = (rgb, f"{slot}={colour!r}")
                self.note(f"colour {pt.name} {slot}={colour!r} {np.round(rgb, 3).tolist()} -> "
                          f"{len(targets)} materials")
        return out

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
        dsk = self.deform_skel
        keep = None
        if self.face_mode == "nomouth":
            keep = self._nomouth_filter(table)
        edits = slider_edits(db, table, body_item.get("bones"), self.note, keep)
        if not edits:
            self.note("face: no sliders")
            return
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

    CORNER_LIMIT = 0.04     # inches a group may change distances round the lip corners

    def _nomouth_filter(self, table):
        """--face nomouth: drop the groups on mouth/lip helper bones, and any other group that
        (at this preset's value) changes distances among the head mesh's vertices within 1.2 cm
        of the mouth corners by more than CORNER_LIMIT (the corners part otherwise)."""
        db, dsk = self.db, self.deform_skel
        body = self.parts[0]
        dmeshes = body.deform.skin.meshes
        head = max(dmeshes, key=lambda m: len(set(m.bones[m.weights > 0].tolist())))
        corners = [self.gsk.world[self.gsk.index[k(b)]][3, :3] for b in ("Bone_Mouth_L", "Bone_Mouth_R")]
        sel = np.zeros(len(head.pos), bool)
        for c in corners:
            sel |= np.linalg.norm(head.pos - c, axis=1) < 0.012
        P = head.pos[sel]
        D0 = np.linalg.norm(P[:, None] - P[None], axis=-1)
        vals = {int(kk): v for kk, v in (body.item.get("bones") or [])}

        def keep(group):
            name = db.name(group.get("group_name"))
            if group_touches_mouth(db, group):
                self.note(f"  nomouth: {name} moves mouth/lip bones")
                return False
            sub = wtqb.Struct([(int(group.get("group_name")), vals[int(group.get("group_name"))])])
            e = slider_edits(db, table, sub, lambda s: None)
            K, _ = pose(dsk, e)
            hp, _ = skin_vertices(head.pos[sel], head.normal[sel], head.bones[sel], head.weights[sel], K)
            D1 = np.linalg.norm(hp[:, None] - hp[None], axis=-1)
            off = D0 > 1e-4
            s = float(np.median(D1[off] / D0[off])) if off.any() else 1.0
            d = float(np.abs(D1 - s * D0).max()) * 39.37      # a uniform scale doesn't count
            if d > self.CORNER_LIMIT:
                self.note(f"  nomouth: {name} stretches the lip corners {d:.3f} in")
                return False
            return True
        return keep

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
    def __init__(self, asm, rb3, ghwt_global, bind="gh3", global_tex=wttex.DEFAULT_GLOBAL_TEX,
                 global_tex_dicts=None, **kw):
        body = asm.parts[0].file.path
        # hair physics needs the assembled skin and skeleton: found after they're in place
        hair = kw.pop("hair", "rigid")
        super().__init__(body, rb3, ghwt_global, bind, skel_name=asm.skel_name, global_tex=global_tex,
                         global_tex_dicts=global_tex_dicts, log=asm.log, **kw)
        self.asm = asm
        self.path = body
        self.outfit = asm.preset.lower().replace(" ", "")
        self.skin = asm.assembled()
        if global_tex_dicts is not None:
            self.texdicts = asm.texdicts() + list(global_tex_dicts)
        else:
            self.texdicts = asm.texdicts() + (wttex.load_global(global_tex) if global_tex else [])
        self.gsk = asm.gsk
        self.baked_normals = {}
        self._second_uv_set()
        self._swapped = {}
        for key, f in asm.swaps.items():
            self._swapped[key] = SwappedTexture(key, wttex.load_img(f))
        self.note(f"assembled {asm.preset}: {len(self.skin.meshes)} meshes, {len(self.skin.materials)} materials "
                  f"from {', '.join(pt.name for pt in asm.parts)}")
        self._bake_colours()
        if hair == "physics":
            self.hair = "physics"
            self.hair_joint, self.hair_chains, self.hair_share, self.hair_lines = {}, [], {}, []
            self.find_hair_chains()

    def _colour_register(self, m):
        if m.ps is None:
            return None
        if m.template == gh3gltf.TEMPLATE_HAIR:
            return 1 if len(m.ps) > 1 else None
        if m.template in ghwtgltf.PS_SHIFT_TEMPLATES:
            return 0
        return None

    def _bake_colours(self):
        """Each material's diffuse colour (its own register, or the preset's chosen colour) and
        tattoo overlay (a swapped 4th texture, read through UV set 3) baked into a copy of its
        diffuse texture; the register then set to white so the Mat doesn't tint it again."""
        import copy
        chosen = self.asm.chosen_colours()
        self._synth = {}
        self._kind = {}
        db = self.asm.db
        for pt in self.asm.parts:
            if pt.slot.endswith("Hair"):
                for m in pt.file.skin.materials:
                    self._kind[m.checksum] = "hair"
            elif pt.slot == "cas_body":
                for g in pt.opt.get("material_groups") or []:
                    if str(db.name(g.get("desc_id"))).lower() == "skin":
                        for n in g.get("materials") or []:
                            self._kind[int(n) if isinstance(n, wtqb.Key) else k(str(n))] = "skin"
        # the hair shader cuts by the diffuse's alpha whatever the material's blend says (Johnny's
        # mohawk, blend 0 and no alpha-test bit, drew as solid planks): hair materials get the
        # cutout (the exporter's MASK, which only applies where the texture has alpha)
        for i, m in enumerate(self.skin.materials):
            if m.template == gh3gltf.TEMPLATE_HAIR and m.blend != gh3gltf.BLEND_ALPHA:
                nm = copy.copy(m)
                nm.blend = gh3gltf.BLEND_ALPHA
                self.skin.materials[i] = nm
                self.skin.mat_by_checksum[m.checksum] = nm
                self.note(f"hair material {m.checksum:08x}: blend {m.blend} -> cutout")
        for i, m in enumerate(self.skin.materials):
            reg = self._colour_register(m)
            if reg is None or len(m.textures) < 2:
                continue
            base = self.texture(m.textures[1])
            if base is None:
                continue
            rgb = np.array(m.ps[reg][:3], float)
            why = "own"
            if m.checksum in chosen:
                rgb, why = np.array(chosen[m.checksum][0]), chosen[m.checksum][1]
            overlay = None
            if len(m.textures) >= 4 and m.textures[3] in self.asm.swaps:
                overlay = self._swapped[m.textures[3]]
            if np.allclose(rgb, 1.0) and overlay is None and self._kind.get(m.checksum) is None:
                continue
            img = base.decode().astype(np.float64)
            # albedo = texture x colour register (GHWT's SkinShader/HairShader, as GH3's: the same
            # shader names and constants; GH3's were disassembled). GHWT shows them under brighter
            # lights than RB3's, so one gain per kind, fitted by colourfit.py against all 17 preset
            # photos (medians), brings them to GHWT's look: hair parts HAIR_GAIN, the body's skin
            # materials SKIN_GAIN
            kind = self._kind.get(m.checksum)
            gain = HAIR_GAIN if kind == "hair" else SKIN_GAIN if kind == "skin" else 1.0
            why += f", gain {gain:g}" if gain != 1.0 else ""
            img[..., :3] *= rgb * gain
            if gain > 1:
                # past white: scale the texel down whole (keeps a red mohawk red, not orange)
                mx = img[..., :3].max(-1, keepdims=True)
                img[..., :3] *= np.where(mx > 255, 255 / np.maximum(mx, 1e-6), 1.0)
            if overlay is not None:
                img = self._overlay(m, img, overlay.decode())
            key = (k(f"car_tint_{self.outfit}_{m.checksum:08x}") & 0xFFFFFFFF)
            self._synth[key] = _ImgTexture(key, np.clip(img + 0.5, 0, 255).astype(np.uint8), base)
            nm = copy.copy(m)
            nm.textures = list(m.textures)
            nm.textures[1] = key
            nm.ps = m.ps.copy()
            nm.ps[reg][:3] = 1.0
            self.skin.materials[i] = nm
            self.skin.mat_by_checksum[m.checksum] = nm
            self.note(f"colour baked: {m.checksum:08x} diffuse {m.textures[1]:08x} x {np.round(rgb, 3).tolist()} ({why})"
                      + (f" + tattoo overlay {m.textures[3]:08x}" if overlay is not None else ""))

    def _overlay(self, m, img, tat):
        """Composite the tattoo layer (A8R8G8B8, alpha = ink) over the diffuse: every triangle of
        the material's meshes rasterised in the diffuse's UV layout (set 1 = set 0), the tattoo
        sampled at the same point through UV set 3."""
        H, W = img.shape[:2]
        th, tw = tat.shape[:2]
        tatf = tat.astype(np.float64)
        acc = np.zeros((H, W, 4))
        hit = np.zeros((H, W), bool)
        for am in self.skin.meshes:
            if am.material != m.checksum or len(am.uv_sets) < 4:
                continue
            uv0, uv3 = am.uv_sets[1], am.uv_sets[3]
            for a, b, c in am.triangles():
                P = (uv0[[a, b, c]] % 1.0) * [W, H]
                if np.ptp(P[:, 0]) > W / 2 or np.ptp(P[:, 1]) > H / 2:
                    continue
                x0, y0 = np.floor(P.min(0)).astype(int)
                x1, y1 = np.ceil(P.max(0)).astype(int)
                xs, ys = np.meshgrid(np.arange(max(x0, 0), min(x1 + 1, W)), np.arange(max(y0, 0), min(y1 + 1, H)))
                q = np.stack([xs.ravel() + 0.5, ys.ravel() + 0.5], 1)
                v0, v1 = P[1] - P[0], P[2] - P[0]
                den = v0[0] * v1[1] - v1[0] * v0[1]
                if abs(den) < 1e-9:
                    continue
                d = q - P[0]
                l1 = (d[:, 0] * v1[1] - v1[0] * d[:, 1]) / den
                l2 = (v0[0] * d[:, 1] - d[:, 0] * v0[1]) / den
                l0 = 1 - l1 - l2
                ins = (l0 >= -0.01) & (l1 >= -0.01) & (l2 >= -0.01)
                if not ins.any():
                    continue
                s = (l0[ins, None] * uv3[a] + l1[ins, None] * uv3[b] + l2[ins, None] * uv3[c]) % 1.0
                sx = np.clip((s[:, 0] * tw).astype(int), 0, tw - 1)
                sy = np.clip((s[:, 1] * th).astype(int), 0, th - 1)
                px, py = q[ins, 0].astype(int), q[ins, 1].astype(int)
                acc[py, px] = tatf[sy, sx]
                hit[py, px] = True
        al = acc[..., 3:4] / 255.0
        out = img.copy()
        out[..., :3] = np.where(hit[..., None], img[..., :3] * (1 - al) + acc[..., :3] * al, img[..., :3])
        self.note(f"tattoo overlay on {m.checksum:08x}: {int(hit.sum())} texels covered, "
                  f"{int((al[..., 0] > 0.05).sum())} inked")
        return out

    WRIST_PASSES = 4

    def build(self):
        prims = super().build()
        self._smooth_wrists(prims)
        return prims

    def _smooth_wrists(self, prims):
        """Cuffs and gloves (Clive's jacket cuff 34x, Casey's glove 17x in game): their vertices
        go from the forearm twist to the hand across a triangle or two, and RB3's wrist twist
        tears that edge. On the materials that aren't skin, the forearm/twist/hand weights of
        every vertex that has some are spread over its mesh neighbours (WRIST_PASSES passes, half
        own, each vertex keeps its share on that set; fingers untouched), as _smooth_panels does
        for the legs."""
        moved = 0
        for side in ("L", "R"):
            joints = {f"bone_{side}-foreArm.mesh", f"bone_{side}-foreTwist1.mesh", f"bone_{side}-foreTwist2.mesh",
                      f"bone_{side}-hand.mesh"}
            for ck, p in prims.items():
                if self.skin_like.get(ck) or self.material_name(ck, 0).endswith("_skin"):
                    continue
                inf = p["inf"]
                has = np.array([any(j in acc for j in joints) for acc in inf])
                if not has.any():
                    continue
                hand = np.array([acc.get(f"bone_{side}-hand.mesh", 0.0) > 0 for acc in inf])
                if not hand.any() or hand.all():
                    continue
                faces = np.concatenate(p["idx"])
                nb = [set() for _ in inf]
                for a, b, c in np.asarray(faces, int):
                    nb[a].update((b, c))
                    nb[b].update((a, c))
                    nb[c].update((a, b))
                groups = {}
                for v, key in enumerate(map(tuple, np.round(np.concatenate(p["pos"]), 3))):
                    groups.setdefault(key, []).append(v)
                for g in groups.values():
                    if len(g) > 1:
                        ring = set().union(*(nb[v] for v in g)) | set(g)
                        for v in g:
                            nb[v] |= ring - {v}
                sel = np.nonzero(has)[0]
                for _ in range(self.WRIST_PASSES):
                    mix = []
                    for acc in inf:
                        tot = sum(w for j, w in acc.items() if j in joints)
                        mix.append({j: w / tot for j, w in acc.items() if j in joints} if tot > 0 else None)
                    for v in sel:
                        own = mix[v]
                        others = [mix[u] for u in sorted(nb[v]) if mix[u] is not None]
                        if own is None or not others:
                            continue
                        avg = {}
                        for o in others:
                            for j, w in o.items():
                                avg[j] = avg.get(j, 0.0) + w / len(others)
                        acc = inf[v]
                        tot = sum(w for j, w in acc.items() if j in joints)
                        for j in [j for j in acc if j in joints]:
                            del acc[j]
                        for j in sorted(set(own) | set(avg)):
                            w = 0.5 * own.get(j, 0.0) + 0.5 * avg.get(j, 0.0)
                            if w > 0:
                                acc[j] = acc.get(j, 0.0) + tot * w
                moved += len(sel)
        self.note(f"wrist smoothing: forearm/twist/hand weights spread over {moved} cuff and glove vertices "
                  f"({self.WRIST_PASSES} passes)")

    def texture(self, checksum):
        t = getattr(self, "_synth", {}).get(checksum)
        if t is not None:
            return t
        t = getattr(self, "_swapped", {}).get(checksum)
        if t is not None:
            return t
        return super().texture(checksum)


def export(preset, out, extract=car.DEFAULT_EXTRACT, rb3_skeleton=ghwtgltf.DEFAULT_SKELETON, face="nomouth",
           physique=True, removal=True, db=None, names=None, acc_pak=None, global_tex_dicts=None, **kw):
    log = []
    asm = Assembly(preset, extract, face=face, physique=physique, removal=removal, log=log,
                   db=db, acc_pak=acc_pak)
    rb3 = ghwtgltf.Skeleton(rb3_skeleton, asm.gender)
    gpak = os.path.join(extract, "DATA", "COMPRESSED", "ZONES", "global.pak.xen")
    gtex = os.path.join(extract, "DATA", "COMPRESSED", "PAK", "global_model_tex.pak.xen")
    nm = names if names is not None else asm.db.names
    ex = CarExporter(asm, rb3, gpak, "gh3", global_tex=gtex, global_tex_dicts=global_tex_dicts, names=nm, **kw)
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
    ap.add_argument("--face", choices=("all", "nomouth", "none"), default="nomouth")
    ap.add_argument("--no-physique", action="store_true")
    ap.add_argument("--no-removal", action="store_true")
    ap.add_argument("--reweight")
    ap.add_argument("--extrapolate", action="store_true", help="slider values past min..max extrapolate")
    ap.add_argument("--hair", choices=("rigid", "physics"), default="rigid")
    a = ap.parse_args()
    global CLAMP
    CLAMP = not a.extrapolate
    ex = export(a.preset, a.out, a.extract, face=a.face, physique=not a.no_physique,
                removal=not a.no_removal, reweight=a.reweight, hair=a.hair)
    print("\n".join(ex.log))


if __name__ == "__main__":
    main()

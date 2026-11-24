"""Export a Guitar Hero World Tour (Xbox 360) talent model as a skinned .glb for glTFMilo.

usage: ghwtgltf.py <talent, e.g. ozzy | path to ozzy.skin.xen> <out.glb>
                   [--bind gh|rb3|retarget] [--alpha mask|blend] [--skeleton-name NAME]
                   [--extract <x_ghwt dir>] [--rb3-skeleton <RB3 skeleton.milo_xbox>]
                   [--gender male|female|skeleton] [--names <QB key name list>]
                   [--face-fit eyes|rb3] [--eye-weight W] [--lip-damp W] [--no-hand-fit]

The glb has the shape tools/gh3/gh3gltf.py's takes (this is its Exporter, subclassed): Milo space,
joints named and parented as RB3's bones, one skin, one material per GHWT material (normal,
diffuse and specular maps), <out>.light.json for matlight.py and <out>.report.txt. Talent models
are whole-body skins (DATA/COMPRESSED/MODELS/TALENT/<name>.skin.xen + .tex.xen); the textures
every character shares (mouth, lashes' normal/specular, eyes' normal/specular) come from
PAK/global_model_tex.pak.xen. The skeleton is the talent's own (wtskel.TALENT_SKELETON, as GHWT's
car_rocker_full_body.qb assigns it) from ZONES/global.pak.

GHWT bones map to RB3's through tools/ghwt/bone_map.json (GHWT_FORMAT_NOTES.md, "Bone map"):
face rules from the user (2026-11-23): eyes, lids, jaw, head, neck directly; lips 7+5 onto RB3's
5+3; brows 5 onto 5 of RB3's 7; tongue into the jaw; cheeks and nose into the head.

Binds (gh3gltf's, renamed): `gh` (default; gh3gltf's "gh3": RB3 joints at their GHWT twins'
positions, RB3's rest orientation swung onto GHWT's bone directions, face joints at RB3's offsets
from a head joint fitted so RB3's eye joints land on GHWT's eye bones, hands fitted to RB3's
finger layout), `rb3` (RB3's rest, mesh unchanged), `retarget` (mesh posed onto RB3's rest).
Hair and cloth stay rigid in this milestone (accessory bones fold into their mapped ancestors).
"""
import argparse
import json
import os
import sys
from collections import Counter

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "gh3"))
sys.path.insert(0, os.path.join(HERE, "..", "gh2"))
import gh3gltf  # noqa: E402
import matlight  # noqa: E402
import names as wtnames  # noqa: E402
import wtskel  # noqa: E402
import wtskin  # noqa: E402
import wttex  # noqa: E402
from gh2gltf import DEFAULT_SKELETON, Skeleton  # noqa: E402

DEFAULT_EXTRACT = r"C:\Users\Virtual\Desktop\rb-imports\extract\x_ghwt"
BONE_MAP = os.path.join(HERE, "bone_map.json")

# GHWT's character templates (QB keys of the names, as GH3's): SkinShader 852105c8,
# SkinShader_VertexColor acd09a98, SkinShaderEnvMap 96a8d9b5 (+ _VertexColor 9c2d3c81), hair
# 6f3f03f3; and 4ec03414 (the hands of Ozzy and Jimi, unnamed: a fourth 64x64 DXT5 map after the
# usual normal, diffuse, specular). All list normal, diffuse, specular first (checked on Ozzy's
# decoded maps).
TEMPLATE_HANDS = 0x4EC03414
gh3gltf.TEMPLATE_NDS = gh3gltf.TEMPLATE_NDS | {TEMPLATE_HANDS}
# Pixel-shader constants: the hair template keeps GH3's registers; the skin templates' list
# starts one register later than GH3's (ps[0] = GH3's c1 m_psPass0MaterialColor, ps[6] the
# specular power, ps[7] the specular colour; inferred from the values: 11 entries against GH3's
# 12, the power at [6] = 5..100, edge colour/power/amount at [8]..[10] as GH3's [9]..[11]).
# (MaterialLibrary.bin.xen's names: 852105c8 SkinShader, acd09a98 SkinShader_VertexColor, 96a8d9b5
# SkinShaderEnvMap, 4ec03414 SkinShader_Pass1, 185e808f SkinShader_VertexColor_Pass1 (the CAR
# female head), 6f3f03f3 HairShader)
TEMPLATE_SKIN_VC_PASS1 = 0x185E808F
PS_SHIFT_TEMPLATES = {0x852105C8, 0xACD09A98, 0x96A8D9B5, 0x9C2D3C81, TEMPLATE_HANDS, TEMPLATE_SKIN_VC_PASS1}
SKIN_TEMPLATES = {0x852105C8, 0xACD09A98, TEMPLATE_HANDS, TEMPLATE_SKIN_VC_PASS1}

TALENT_GENDER = {"hayleywilliams": "female"}

# --brows: where GHWT's outer and inner brow bones go (bone_map.json's `what` -> RB3 joint).
# outer3: by nearest position (bone_map.json as written); outer2: as Deluxe's Ozzy (brow2 outer,
# brow1 inner; brow3 unweighted).
BROWS = {
    "outer3": {},
    "outer2": {"left brow, outer": "bone_L-brow2.mesh", "right brow, outer": "bone_R-brow2.mesh"},
}
DEFAULT_BROWS = "outer3"
DEFAULT_COAT_PELVIS = 0.0


def find_skin(arg, extract):
    if os.path.isfile(arg):
        return arg
    d = os.path.join(extract, "DATA", "COMPRESSED", "MODELS", "TALENT")
    want = arg.lower() + ".skin.xen"
    for n in os.listdir(d):
        if n.lower() == want:
            return os.path.join(d, n)
    raise FileNotFoundError(f"{want} not in {d}")


class _Baked:
    """A texture whose decode() returns a rebaked image (the normal map in UV set 1's layout)."""

    def __init__(self, t, rgb):
        self.__dict__.update({k: getattr(t, k) for k in ("checksum", "gpu_format", "format_name")
                              if hasattr(t, k)})
        self.height, self.width = rgb.shape[:2]
        self._rgba = np.dstack([rgb, np.full(rgb.shape[:2], 255, np.uint8)])

    def decode(self):
        return self._rgba


class _PsShifted:
    """A material seen through GH3's register numbering (ps[0] -> ps[1], ...)."""

    def __init__(self, m):
        self.__dict__.update(m.__dict__)
        if m.ps is not None:
            self.ps = np.vstack([np.zeros((1, 4)), m.ps])


class Exporter(gh3gltf.Exporter):
    PREFIX = "ghwt"
    # --cloth physics: GHWT hangs coat tails, skirts and kilts on accessory bones off the pelvis,
    # thighs and knees; the strands hang off the pelvis, which doesn't turn with either leg
    CLOTH_ROOT = "bone_pelvis.mesh"
    CLOTH_SHARE_OK = {"bone_pelvis.mesh", "bone_spine1.mesh"}

    def is_accessory_bone(self, i):
        """GHWT's 17 accessory bones (ACC_Head_01..09, ACC_Torso_01..04, ACC_Legs_01..04): each
        talent hangs its own things on them (hair strands, coat tails, skirts, a beard)."""
        w = self.what.get(self.gsk.keys[i], "")
        return w.startswith(("head accessory", "torso accessory", "legs accessory"))

    def __init__(self, skin_path, rb3, ghwt_global, bind="gh3", alpha="mask", skel_name=None,
                 names=None, log=None, face_fit="eyes", eye_weight=0.5, hand_fit=True, lip_damp=0.5,
                 reweight=None, global_tex=wttex.DEFAULT_GLOBAL_TEX, brows=DEFAULT_BROWS,
                 coat_pelvis=DEFAULT_COAT_PELVIS, hair="rigid", cloth="rigid", leg_smooth=0):
        self.path = skin_path
        self.coat_pelvis = coat_pelvis
        self.leg_smooth = leg_smooth
        self.reweight = reweight
        if hair not in ("rigid", "physics") or cloth not in ("rigid", "physics"):
            raise ValueError("hair/cloth: rigid or physics")
        if "physics" in (hair, cloth) and bind != "gh3":
            raise ValueError("hair/cloth physics needs the gh bind")
        self.hair = hair
        self.cloth = cloth
        self.hair_spec = None
        self.light_spec = None
        self.rb3 = rb3
        self.bind = bind
        self.alpha = alpha
        self.face_fit = face_fit
        self.eye_weight = eye_weight
        self.lip_damp = lip_damp
        self.head_shift = None
        self.face_offsets = {}
        self.hand_fit = hand_fit
        self.log = log if log is not None else []
        self.names = names or {}
        self.outfit = os.path.basename(skin_path).split(".")[0].lower()
        self.skin = wtskin.load(skin_path)
        tex_path = skin_path[:-len(".skin.xen")] + ".tex.xen"
        self.texdicts = [wttex.load(tex_path)] if os.path.isfile(tex_path) else []
        if global_tex and os.path.isfile(global_tex):
            self.texdicts += wttex.load_global(global_tex)
        skel_name = skel_name or wtskel.TALENT_SKELETON.get(self.outfit, "GH_Rocker_Male")
        self.gsk = wtskel.load(ghwt_global, skel_name)
        self.note(f"GHWT talent {os.path.basename(skin_path)}; skeleton {skel_name} ({self.gsk.n} bones); "
                  f"skin: {len(self.skin.materials)} materials, {len(self.skin.meshes)} meshes")
        with open(BONE_MAP, encoding="utf-8") as f:
            bm = json.load(f)
        self.map, self.folds = {}, set()
        for b in bm["bones"]:
            k = int(b["key"], 16)
            if b["rb3"]:
                if b["rb3"] not in self.rb3.world:
                    raise ValueError(f"bone map target {b['rb3']} not in RB3's skeleton")
                self.map[k] = b["rb3"]
                if b.get("fold"):
                    self.folds.add(k)
        self.what = {int(b["key"], 16): b["what"] for b in bm["bones"]}
        for what, target in BROWS[brows].items():
            k = next(k for k, w in self.what.items() if w == what)
            self.map[k] = target
            self.note(f"brows {brows}: {what} -> {target}")
        if list(self.gsk.keys) != [int(b["key"], 16) for b in bm["bones"]]:
            raise ValueError(f"{skel_name}: bone keys differ from bone_map.json's")
        self.hair_joint, self.hair_chains, self.hair_share, self.hair_lines = {}, [], {}, []
        self.cloth_joint, self.cloth_fold, self.cloth_chains, self.cloth_lines = {}, {}, [], []
        self.acc_vertices = set()
        self.baked_normals = {}     # normal texture key -> RGB array rebaked into UV set 1
        self._second_uv_set()
        if self.hair == "physics":
            self.find_hair_chains()
        if self.cloth == "physics":
            self.find_cloth_chains()

    # ------------------------------------------------------------ second UV set
    def _second_uv_set(self):
        """GHWT's skin shaders sample the diffuse and specular maps with UV set 1 and the normal
        map with set 0. On almost every mesh the sets are equal; Travis Barker's torso (59a26744)
        has a mirrored set 0 (one half of the body's normal map serves both sides) and its own
        set 1 for the tattoos: read with set 0, his chest showed the plain skin of the mirrored
        layout and his back the chest piece. Such a mesh is exported with set 1 (glTFMilo reads
        one UV set) and its normal map rebaked from set 0 into set 1's layout."""
        for i, m in enumerate(self.skin.meshes):
            sets = getattr(m, "uv_sets", [m.uv])
            mat = self.skin.mat_by_checksum.get(m.material)
            if (len(sets) < 2 or np.allclose(sets[0], sets[1], atol=1e-3) or mat is None
                    or mat.template not in SKIN_TEMPLATES or len(mat.textures) < 2):
                continue
            others = [j for j, o in enumerate(self.skin.meshes) if o.material == m.material and j != i]
            if others:
                raise ValueError(f"material {m.material:08x} shared by meshes {[i] + others} with a second UV set")
            uv0, uv1 = sets[0], sets[1]
            m.uv = uv1
            nt = self.texture(mat.textures[0])
            if nt is not None and nt.gpu_format == wttex.GPU_DXN:
                self.baked_normals[mat.textures[0]] = self._rebake_normal(m, nt.decode()[..., :3], uv0, uv1)
            self.note(f"mesh {i} ({m.material:08x}): diffuse/specular on UV set 1; normal map "
                      f"{mat.textures[0]:08x} rebaked from set 0 into set 1's layout")

    @staticmethod
    def _frames(pos, nrm, uv, tri):
        """Per triangle: tangent and bitangent (the dP/du, dP/dv directions, as the exporter's
        tangents() derives them), orthonormalised against the face's mean normal."""
        p0, p1, p2 = pos[tri[:, 0]], pos[tri[:, 1]], pos[tri[:, 2]]
        t0, t1, t2 = uv[tri[:, 0]], uv[tri[:, 1]], uv[tri[:, 2]]
        e1, e2 = p1 - p0, p2 - p0
        d1, d2 = t1 - t0, t2 - t0
        r = d1[:, 0] * d2[:, 1] - d2[:, 0] * d1[:, 1]
        r = np.where(np.abs(r) < 1e-12, 1e-12, r)
        T = (e1 * d2[:, 1:2] - e2 * d1[:, 1:2]) / r[:, None]
        B = (e2 * d1[:, 0:1] - e1 * d2[:, 0:1]) / r[:, None]
        N = nrm[tri].mean(1)
        N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-9)
        T = T - N * (T * N).sum(1, keepdims=True)
        T /= np.maximum(np.linalg.norm(T, axis=1, keepdims=True), 1e-9)
        B = B - N * (B * N).sum(1, keepdims=True) - T * (B * T).sum(1, keepdims=True)
        B /= np.maximum(np.linalg.norm(B, axis=1, keepdims=True), 1e-9)
        return T, B, N

    def _rebake_normal(self, m, src, uv0, uv1, size=None):
        """The tangent-space normal map, read through UV set 0, written into UV set 1's layout:
        each set-1 texel's triangle gives its set-0 coordinate (barycentric), the source normal
        is taken to object space in set 0's per-triangle frame and back out in set 1's."""
        tri = m.triangles()
        pos, nrm = m.pos, m.normal
        H0, W0 = src.shape[:2]
        H, W = size or (H0, W0 * 2 if W0 == H0 else W0)
        T0, B0, N = self._frames(pos, nrm, uv0, tri)
        T1, B1, _ = self._frames(pos, nrm, uv1, tri)
        out = np.zeros((H, W, 3), np.float64)
        out[...] = (0.5, 0.5, 1.0)
        filled = np.zeros((H, W), bool)
        srcf = src.astype(np.float64) / 255.0 * 2.0 - 1.0
        u1 = (uv1 % 1.0) * [W, H]
        for k, (a, b, c) in enumerate(tri):
            P = u1[[a, b, c]]
            if np.ptp(P[:, 0]) > W / 2 or np.ptp(P[:, 1]) > H / 2:
                continue            # spans the wrap: not in this layout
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
            ins = (l0 >= -0.02) & (l1 >= -0.02) & (l2 >= -0.02)
            if not ins.any():
                continue
            s0 = (l0[ins, None] * uv0[a] + l1[ins, None] * uv0[b] + l2[ins, None] * uv0[c]) % 1.0
            sx = np.clip((s0[:, 0] * W0).astype(int), 0, W0 - 1)
            sy = np.clip((s0[:, 1] * H0).astype(int), 0, H0 - 1)
            n_ts = srcf[sy, sx]
            n_obj = n_ts[:, 0:1] * T0[k] + n_ts[:, 1:2] * B0[k] + n_ts[:, 2:3] * N[k]
            n1 = np.stack([n_obj @ T1[k], n_obj @ B1[k], n_obj @ N[k]], 1)
            n1 /= np.maximum(np.linalg.norm(n1, axis=1, keepdims=True), 1e-9)
            px, py = q[ins, 0].astype(int), q[ins, 1].astype(int)
            out[py, px] = n1 * 0.5 + 0.5
            filled[py, px] = True
        # bleed the filled texels a few pixels outward (mip/seam safety)
        for _ in range(4):
            grow = filled.copy()
            acc = np.zeros_like(out)
            cnt = np.zeros((H, W))
            for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
                sh = np.roll(np.roll(filled, dy, 0), dx, 1)
                shv = np.roll(np.roll(out, dy, 0), dx, 1)
                take = sh & ~filled
                acc[take] += shv[take]
                cnt[take] += 1
                grow |= take
            new = grow & ~filled
            out[new] = acc[new] / cnt[new][:, None]
            filled = grow
        return np.clip(out * 255.0 + 0.5, 0, 255).astype(np.uint8)

    def texture(self, checksum):
        t = super().texture(checksum)
        baked = getattr(self, "baked_normals", {}).get(checksum)
        if baked is not None and t is not None:
            return _Baked(t, baked)
        return t

    # ------------------------------------------------------------ coat tails, skirts (--cloth physics)
    CLOTH_KIND_PHYSICS = {
        # a coat tail, kilt or skirt panel: soft, slow (RB3's capes 0.04 / inertia 0.7; GH3's
        # feather layer 0.12 / 0.5)
        "cape": {"stiffness": 0.15, "torsion": 0.5, "inertia": 0.45, "gravity": 1.0, "weight": 0.7,
                 "friction": 0.0, "min_slack": 0.0, "max_slack": 0.0},
        "wing": gh3gltf.CLOTH_PHYSICS["wing"],
    }
    CLOTH_PHYSICS = CLOTH_KIND_PHYSICS
    WAIST_BELOW = 2.0       # a panel bone further than this below the pelvis joint gets a waist joint above it
    MAX_BEND = 30.0         # a chain bending more than this (degrees) at a joint stays rigid
    # panels hang from these (their first mapped ancestor); accessory bones on the chest or
    # stomach (necklaces, lapels: Jimi, Sting, Ted, Zakk) stay rigid where they are
    CLOTH_ON = {"bone_pelvis.mesh", "bone_L-thigh.mesh", "bone_R-thigh.mesh", "bone_L-knee.mesh",
                "bone_R-knee.mesh"}

    def resample_cloth(self, prims):
        """GHWT's own cloth: the accessory bones on the pelvis, thighs and knees are the panels
        its ragdoll (the talent's .rag) swings, and the mesh is blended between them and the leg
        they hang by. Folded into the legs (the rigid build) the cloth between the legs tears. Here
        each panel chain becomes a CharHair strand on the pelvis: a panel bone well below the
        waist (Billy's skirt bones at the knees) gets a waist joint straight above it, so the
        panel swings from the waist; the vertices keep their blend between the panel and the leg
        (no body-held rule, unlike Grim's wings: the blend is GHWT's design), so a leg's thigh
        and knee collides push the panel's joints and the blend follows. Chains that bend more
        than MAX_BEND at a joint stay rigid (CharHair straightens a strand)."""
        import hairphys
        allpos = np.concatenate([np.concatenate(p["pos"]) for p in prims.values()])
        allinf = [acc for p in prims.values() for acc in p["inf"]]
        twin = self.gh3_twin()
        pelvis_z = float(self.gsk.milo_pos(twin[self.CLOTH_ROOT])[2])
        out, used = [], Counter()
        for ch in self.cloth_chains:
            temp, bones = ch["temp"], ch["bones"]
            pos = [self.gsk.milo_pos(i) for i in bones]
            share = np.array([sum(acc.get(t, 0.0) for t in temp) for acc in allinf])
            sel = np.nonzero(share > 0)[0]
            waist = None
            if pos[0][2] < pelvis_z - self.WAIST_BELOW:
                waist = np.array([pos[0][0], pos[0][1], pelvis_z])
            joints = ([waist] if waist is not None else []) + pos
            # the tip: straight on from the last segment (or down from a lone joint) as far as the
            # vertices the last bone leads reach along it
            if len(joints) > 1:
                d = joints[-1] - joints[-2]
            else:
                d = np.array([0.0, 0.0, -1.0])
            d = d / np.linalg.norm(d)
            w_last = np.array([acc.get(temp[-1], 0.0) for acc in allinf])
            lead = w_last >= 0.3
            ln = float(np.percentile((allpos[lead] - joints[-1]) @ d, 90)) if lead.sum() >= 3 else 1.0
            ln = max(ln, 1.0)
            poly = np.array(joints + [joints[-1] + d * ln])
            segs = np.diff(poly, axis=0)
            segs /= np.linalg.norm(segs, axis=1, keepdims=True)
            bends = [float(np.degrees(np.arccos(np.clip(segs[k] @ segs[k + 1], -1, 1))))
                     for k in range(len(segs) - 1)]
            length = float(gh3gltf._cum_len(poly))
            drop = float(poly[0][2] - poly[-1][2]) / length
            kind = "cape" if drop >= self.CLOTH_WING_DROP else "wing"
            side = "L" if float(np.mean(poly[:, 0])) < 0 else "R"
            why = None
            on = self._fold_target(bones[0])
            if on not in self.CLOTH_ON:
                why = f"hangs from {on[5:-5]}, not the hips or legs (a necklace, lapel or chest piece)"
            elif bends and max(bends) > self.MAX_BEND:
                why = f"bends {max(bends):.0f} deg at a joint: CharHair would straighten it"
            elif share.sum() < self.CLOTH_MIN_WEIGHT:
                why = f"leads only {share.sum():.1f} of skin weight (the mesh hardly follows it)"
            elif kind == "wing":
                why = f"sticks out (drop {drop:.2f} of its length): not a hanging panel"
            line = {"label": ch["label"], "kind": kind, "poly": poly, "length": length, "drop": drop,
                    "weight": float(share.sum()), "kept": float(share.sum()), "held_vertices": 0, "why": why}
            self.cloth_lines.append(line)
            if why:
                for v in sel:
                    a = allinf[v]
                    for t in temp:
                        if t in a:
                            a[self.cloth_fold[t]] = a.get(self.cloth_fold[t], 0.0) + a.pop(t)
                self.note(f"cloth chain {ch['label']} ({length:.1f} in): rigid: {why}")
                continue
            used[kind, side] += 1
            tag = f"{kind}_{side}" + (str(used[kind, side]) if used[kind, side] > 1 else "")
            names = [f"{gh3gltf.CLOTH_PREFIX}{tag}-{k + 1:02d}" for k in range(len(joints))]
            bone_names = names[1:] if waist is not None else names
            for v in sel:
                a = allinf[v]
                for t, n in zip(temp, bone_names):
                    if t in a:
                        a[n] = a.get(n, 0.0) + a.pop(t)
            line["names"] = names
            out.append({"tag": tag, "kind": kind, "names": names, "joints": joints, "tip_dir": d, "tip": ln,
                        "parent": self.CLOTH_ROOT, "poly": poly})
            self.note(f"cloth chain {ch['label']}: {kind} {tag}, {len(names)} joints"
                      f"{' (a waist joint added above)' if waist is not None else ''}, {length:.1f} in "
                      f"(drop {drop:.2f}), on {self.CLOTH_ROOT}; {len(sel)} vertices, {float(share.sum()):.1f} weight")
        self.cloth_chains = out
        if not out:
            self.note("cloth (--cloth physics): no chain simulates; rigid")
            self.cloth = "rigid"

    def gh3_twin(self):
        """RB3 joint -> GHWT bone that places it: bone_map's `fold` entries (tongue, lip corners)
        put weight on a neighbour's joint but don't place it."""
        twin = {}
        for i, k in enumerate(self.gsk.keys):
            t = self.map.get(k)
            if t and t not in twin and k not in self.folds:
                twin[t] = i
        return twin

    def build(self):
        """gh3gltf's, with GHWT's own test for skin materials (the `_skin` Mat suffix matlight's
        pore detail keys on): GH3's (30% of the weight on face/finger joints) misses Ozzy's head,
        weighted mostly to the head joint, and takes his chain-and-rings mesh. Here: a skin-shader
        mesh of over 600 vertices with most of its weight on the head, face, hands or fingers."""
        prims = super().build()
        if self.coat_pelvis > 0:
            self._coat_to_pelvis(prims)
        if self.leg_smooth > 0:
            panel = {i for i in range(self.gsk.n)
                     if self.is_accessory_bone(i) and self._fold_target(i) in self.CLOTH_ON}
            masks = {}
            for p in prims.values():
                parts = []
                for mi in p["meshes"]:
                    m = self.skin.meshes[mi]
                    parts.append(np.array([any(m.weights[v, s] > 0 and int(m.bones[v, s]) in panel
                                               for s in range(4)) for v in range(m.vertex_count)], bool))
                masks[id(p)] = np.concatenate(parts)
            self._smooth_panels(prims, masks)
        rb3_part = {}
        for i, k in enumerate(self.gsk.keys):
            t = self.map.get(k)
            if t:
                rb3_part[i] = (t == gh3gltf.HEAD or self.rb3.under_head(t) or "hand" in t or "finger" in t
                               or "thumb" in t or "pinky" in t or "index0" in t)
        self.skin_like = Counter()
        for m in self.skin.meshes:
            mat = self.skin.mat_by_checksum.get(m.material)
            if mat is None or mat.template not in SKIN_TEMPLATES or m.vertex_count <= 600:
                continue
            tot = float(m.weights.sum()) or 1.0
            part = sum(float(w) for b, w in zip(m.bones.reshape(-1), m.weights.reshape(-1))
                       if w > 0 and self._skin_part(int(b), rb3_part))
            if part / tot > 0.5:
                self.skin_like[m.material] += 1
        return prims

    LEG_JOINTS = ("bone_pelvis.mesh", "bone_spine1.mesh", "bone_L-thigh.mesh", "bone_R-thigh.mesh",
                  "bone_L-knee.mesh", "bone_R-knee.mesh")

    def _smooth_panels(self, prims, panel_v):
        """--cloth smooth: GHWT blends coat tails, kilts and skirts between their panel bones and
        the legs; folded into the legs (the rigid build) the cloth between the legs goes from one
        leg's weights to the other's over a triangle or two and tears when they part. Here the
        legs' and pelvis' weights are spread over the panel vertices' mesh neighbours
        (leg_smooth passes, half own; each vertex keeps its share on that set, only the split
        changes), within PANEL_RINGS rings of the vertices GHWT put on a panel bone."""
        joints = set(self.LEG_JOINTS)
        moved = 0
        for p in prims.values():
            mask0 = panel_v.get(id(p))
            if mask0 is None or not mask0.any():
                continue
            faces = np.concatenate(p["idx"])
            pos = np.concatenate(p["pos"])
            inf = p["inf"]
            n = len(inf)
            nb = [set() for _ in range(n)]
            for a, b, c in np.asarray(faces, int):
                nb[a].update((b, c))
                nb[b].update((a, c))
                nb[c].update((a, b))
            groups = {}
            for v, key in enumerate(map(tuple, np.round(pos, 3))):
                groups.setdefault(key, []).append(v)
            for g in groups.values():
                if len(g) > 1:
                    ring = set().union(*(nb[v] for v in g))
                    for v in g:
                        nb[v] |= ring - {v}
            mask = mask0.copy()
            for _ in range(self.PANEL_RINGS):
                grow = mask.copy()
                for v in np.nonzero(mask)[0]:
                    grow[list(nb[v])] = True
                mask = grow
            for _ in range(self.leg_smooth):
                mix = []
                for v, acc in enumerate(inf):
                    tot = sum(w for j, w in acc.items() if j in joints)
                    mix.append({j: w / tot for j, w in acc.items() if j in joints} if tot > 0 else None)
                for v in np.nonzero(mask)[0]:
                    own = mix[v]
                    if own is None:
                        continue
                    others = [mix[u] for u in sorted(nb[v]) if mix[u] is not None]
                    if not others:
                        continue
                    avg = {}
                    for o in others:
                        for j, w in sorted(o.items()):
                            avg[j] = avg.get(j, 0.0) + w / len(others)
                    acc = inf[v]
                    tot = sum(w for j, w in acc.items() if j in joints)
                    for j in list(acc):
                        if j in joints:
                            del acc[j]
                    for j in sorted(set(own) | set(avg)):
                        w = 0.5 * own.get(j, 0.0) + 0.5 * avg.get(j, 0.0)
                        if w > 0:
                            acc[j] = acc.get(j, 0.0) + tot * w
            moved += int(mask.sum())
        self.note(f"cloth smooth: legs' and pelvis' weights spread over {moved} panel-region vertices "
                  f"({self.leg_smooth} passes, {self.PANEL_RINGS} rings round the panel vertices)")

    PANEL_RINGS = 3

    def _coat_to_pelvis(self, prims):
        """--coat-pelvis S: of the weight GHWT's torso accessory bones (ACC_Torso_*: Ozzy's coat
        tails, which hang off the thighs) fold into their thigh, a share S goes to the pelvis
        instead. Folded wholly into the thighs, a coat panel follows a raised knee and the cloth
        between it and the other panel tears (ghcheck: ozzy_m09 [L-butt, L-thigh] in the guitar
        clips; in game the jeans/coat crotch edges stretched 12-22x)."""
        acc = {i for i, k in enumerate(self.gsk.keys) if self.what.get(k, "").startswith("torso accessory")}
        moved = 0
        for p in prims.values():
            k0 = 0
            for mi in p["meshes"]:
                m = self.skin.meshes[mi]
                for v in range(m.vertex_count):
                    w = sum(float(m.weights[v, s]) for s in range(4)
                            if m.weights[v, s] > 0 and int(m.bones[v, s]) in acc)
                    if w <= 0:
                        continue
                    inf = p["inf"][k0 + v]
                    # each accessory folds into the thigh it hangs from (its mapped ancestor)
                    for s in range(4):
                        b = int(m.bones[v, s])
                        if m.weights[v, s] <= 0 or b not in acc:
                            continue
                        t = self.resolve(b, Counter())
                        share = float(m.weights[v, s]) * self.coat_pelvis
                        share = min(share, inf.get(t, 0.0))
                        if share > 0:
                            inf[t] -= share
                            inf["bone_pelvis.mesh"] += share
                            moved += 1
                k0 += m.vertex_count
        self.note(f"coat to pelvis: {self.coat_pelvis:.2f} of the torso accessories' thigh weight moved to "
                  f"the pelvis ({moved} influences)")

    def _skin_part(self, i, rb3_part):
        while i >= 0:
            if i in rb3_part:
                return rb3_part[i]
            i = self.gsk.parent[i]
        return False

    def light_entry(self, name, m, has_spec, gloss=1.0):
        if m is not None and m.template in PS_SHIFT_TEMPLATES:
            m = _PsShifted(m)
        return super().light_entry(name, m, has_spec, gloss)

    def coverage(self):
        """(mapped, folded-by-rule, folded-to-ancestor) GHWT bones that carry weight, by name."""
        used = Counter()
        for m in self.skin.meshes:
            for b, w in zip(m.bones.reshape(-1), m.weights.reshape(-1)):
                if w > 0:
                    used[int(b)] += 1
        out = {"mapped": [], "fold": [], "ancestor": []}
        for i, n in sorted(used.items()):
            k = self.gsk.keys[i]
            lab = f"{self.bone_label(i)} ({n})"
            if k in self.folds:
                out["fold"].append(lab)
            elif k in self.map:
                out["mapped"].append(lab)
            else:
                out["ancestor"].append(lab)
        return out


def export(source, out, extract=DEFAULT_EXTRACT, bind="gh3", rb3_skeleton=DEFAULT_SKELETON, gender=None,
           names_path=None, **kw):
    skin_path = find_skin(source, extract)
    talent = os.path.basename(skin_path).split(".")[0].lower()
    gender = gender or TALENT_GENDER.get(talent, "male")
    rb3 = Skeleton(rb3_skeleton, None if gender == "skeleton" else gender)
    gpak = os.path.join(extract, "DATA", "COMPRESSED", "ZONES", "global.pak.xen")
    gtex = os.path.join(extract, "DATA", "COMPRESSED", "PAK", "global_model_tex.pak.xen")
    nm = wtnames.load(names_path) if names_path else wtnames.load()
    ex = Exporter(skin_path, rb3, gpak, bind, global_tex=gtex, names=nm, **kw)
    ex.note(f"gender rest: {gender}")
    ex.export(out)
    cov = ex.coverage()
    ex.note(f"weighted GHWT bones: {len(cov['mapped'])} mapped, {len(cov['fold'])} folded onto a "
            f"neighbour's joint, {len(cov['ancestor'])} folded into their mapped ancestor")
    for k in ("fold", "ancestor"):
        ex.note(f"  {k}: " + ", ".join(cov[k]))
    rep = os.path.splitext(out)[0] + ".report.txt"
    with open(rep, "w", encoding="utf-8") as f:
        f.write("\n".join(ex.log) + "\n")
    return ex


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("source")
    ap.add_argument("out")
    ap.add_argument("--bind", choices=("gh", "rb3", "retarget"), default="gh")
    ap.add_argument("--alpha", choices=("mask", "blend"), default="mask")
    ap.add_argument("--skeleton-name")
    ap.add_argument("--extract", default=DEFAULT_EXTRACT)
    ap.add_argument("--rb3-skeleton", default=DEFAULT_SKELETON)
    ap.add_argument("--gender", choices=("male", "female", "skeleton"))
    ap.add_argument("--names", help="QB key -> name list (outside the repo; default: built from the dbg pak)")
    ap.add_argument("--face-fit", choices=("eyes", "rb3"), default="eyes")
    ap.add_argument("--eye-weight", type=float, default=0.5)
    ap.add_argument("--lip-damp", type=float, default=0.5)
    ap.add_argument("--no-hand-fit", action="store_true")
    ap.add_argument("--reweight")
    ap.add_argument("--brows", choices=sorted(BROWS), default=DEFAULT_BROWS)
    ap.add_argument("--hair", choices=("rigid", "physics"), default="rigid")
    ap.add_argument("--cloth", choices=("rigid", "physics"), default="rigid")
    ap.add_argument("--coat-pelvis", type=float, default=DEFAULT_COAT_PELVIS,
                    help="share of the torso accessories' (coat tails') thigh weight moved to the pelvis")
    a = ap.parse_args()
    ex = export(a.source, a.out, a.extract, "gh3" if a.bind == "gh" else a.bind, a.rb3_skeleton, a.gender,
                a.names, alpha=a.alpha, skel_name=a.skeleton_name, face_fit=a.face_fit,
                eye_weight=a.eye_weight, hand_fit=not a.no_hand_fit, lip_damp=a.lip_damp, reweight=a.reweight,
                brows=a.brows, coat_pelvis=a.coat_pelvis, hair=a.hair, cloth=a.cloth)
    print("\n".join(ex.log))


if __name__ == "__main__":
    main()

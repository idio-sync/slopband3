"""Export a Guitar Hero III (Xbox 360) character pak as a skinned .glb for glTFMilo.

usage: gh3gltf.py <character pak, e.g. axel_1 | path to axel_1.pak.xen> <out.glb>
                  [--bind gh3|rb3|retarget] [--alpha mask|blend] [--skeleton-name NAME]
                  [--extract <x_gh3 dir>] [--rb3-skeleton <RB3 skeleton.milo_xbox>]
                  [--names <QB key name list, kept outside the repo>] [--reweight PRESET|RULES.json]

The glb follows tools/gh2/GLTFMILO_NOTES.md like gh2gltf.py does: Milo space (inches, Z up,
facing +Y, the character's left at -X), joint nodes named exactly like RB3's bones and
parented along RB3's skeleton, one skin, bind pose = the joints' node world matrices (with
matching inverseBindMatrices), mesh nodes named gltf_* at identity, one material per GH3
material with a unique name, at most 4 influences, tangents, base colour + normal map. PNGs
are written beside the glb as well. <out>.report.txt lists what was mapped and folded.

GH3 bones map to RB3's through tools/gh3/bone_map.json; bones with no RB3 twin (hair,
accessories, twist helpers) fold their weights into the nearest mapped ancestor.

Bind modes:
  gh3       (default; the equivalent of gh2gltf's "gh2" bind) every RB3 joint at the position
            of its GH3 twin, its orientation RB3's rest orientation swung so that the bone
            points where GH3's does (joint -> main child). In game RB3's skeleton then pulls
            each part to RB3's joint positions; parts keep GH3's sizes. Face joints (RB3
            descendants of bone_head) sit at RB3's head-relative offsets carried by the head,
            so the face is rigid with the head at rest; with --face-fit eyes (default) the
            head joint is bound where those offsets put the eye joints on GH3's eyeball
            centres. Hands are fitted to RB3's finger layout (gh2gltf.hand_fit_transforms;
            --no-hand-fit for GH3's own) and half of the eyeballs' weight goes to the head
            (--eye-weight); half of each lip joint's weight goes to the head or jaw
            (--lip-damp, as gh2gltf's), since the lip joints turn about RB3's pivots, 0.5-1.9
            in off GH3's. GH3_FORMAT_NOTES.md, "Fixes" and "Batch".
  rb3       joints at RB3's rest pose, mesh unchanged (GH3's shape bending at RB3's pivots).
  retarget  the mesh deformed into RB3's rest pose: each GH3 limb segment is moved onto RB3's
            and scaled along its bone to RB3's length (linear blend skinning with the gh3
            bind's joints as the bind and RB3's rest pose, plus that scale), then bound at
            RB3's rest pose. Shoulders and limbs then meet RB3's joints exactly.
"""
import argparse
import json
import os
import re
import sys
from collections import Counter, defaultdict

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "gh2"))
import pak  # noqa: E402
import skeleton as gh3skel  # noqa: E402
import skin as gh3skin  # noqa: E402
import tex as gh3tex  # noqa: E402
from gh2gltf import (DEFAULT_SKELETON, GlbWriter, Skeleton, clean_affine, deform_prims,  # noqa: E402
                     hand_fit_transforms, mat_list, mesh_node_name, orthonormal, retarget_transforms,
                     swing, tangents)
from gh2gltf import Exporter as _Gh2Exporter  # noqa: E402

# lip joint -> the RB3 parent that takes --lip-damp of its weight (upper lip and corners the
# head, lower lip the jaw), as gh2gltf's
LIP_PARENT = _Gh2Exporter.LIP_PARENT

DEFAULT_EXTRACT = r"C:\Users\Virtual\Desktop\rb-imports\extract\x_gh3"
BONE_MAP = os.path.join(HERE, "bone_map.json")
HEAD = "bone_head.mesh"
HAIR_ROOT = "bone_hair.mesh"
EYES =("bone_L-eye.mesh", "bone_R-eye.mesh")

# Character material templates whose texture list starts (normal, diffuse, specular): hair,
# SkinShader, SkinShader_VertexColor, SkinShaderEnvMap (+ _VertexColor), SkinShader_VertexColor_Pass1
# (template ids as the GH3 modding community's NXTools names them). Two more seen on the disc
# with the same first three slots (a DXN normal map, the diffuse, the specular), unnamed:
# f650e1a3 (Judy's skin and clothes, a fourth 64x64 DXT5 after them) and dd4d7730 (Johnny 1's
# face, five UV sets, two more maps after them).
TEMPLATE_NDS = {0x6F3F03F3, 0x852105C8, 0xACD09A98, 0x96A8D9B5, 0x9C2D3C81, 0x185E808F,
                0xF650E1A3, 0xDD4D7730}
TEMPLATE_HAIR = 0x6F3F03F3
BLEND_ALPHA = 3

# Main child that sets a joint's direction (RB3 names without bone_/.mesh); other joints
# use their only mapped child, and leaves keep their parent's swing.
DIR_CHILD = {"pelvis": "spine1", "spine1": "spine2", "spine2": "spine3", "spine3": "neck",
             "neck": "head", "L-clavicle": "L-upperArm", "R-clavicle": "R-upperArm",
             "L-upperArm": "L-foreArm", "R-upperArm": "R-foreArm", "L-foreArm": "L-hand",
             "R-foreArm": "R-hand", "L-hand": "L-middlefinger01", "R-hand": "R-middlefinger01",
             "L-thigh": "L-knee", "R-thigh": "R-knee", "L-knee": "L-ankle", "R-knee": "R-ankle",
             "L-ankle": "L-toe", "R-ankle": "R-toe", "L-upperTwist1": "L-upperTwist2",
             "R-upperTwist1": "R-upperTwist2", "L-foreTwist1": "L-foreTwist2",
             "R-foreTwist1": "R-foreTwist2"}
# Keep RB3's rest orientation (no swing): heads face forward in both, and feet stand flat in
# both while their ankle->toe lines differ (RB3's toe joint is on the sole, GH3's mid-foot).
NO_SWING = {"head", "L-ankle", "R-ankle", "L-toe", "R-toe"}
# Helpers whose GH3 twin sits somewhere else (GH3's buttock bones are at the hip joints, RB3's
# behind the pelvis): bound at RB3's offset from their parent, like the face joints.
PARENT_RELATIVE = {"L-butt", "R-butt"}


def rb3name(short):
    return f"bone_{short}.mesh"


def find_pak(arg, extract):
    if os.path.isfile(arg):
        return arg
    d = os.path.join(extract, "DATA", "COMPRESSED", "PAK")
    want = arg.lower() + ".pak.xen"
    for n in os.listdir(d):
        if n.lower() == want:
            return os.path.join(d, n)
    raise FileNotFoundError(f"{want} not in {d}")


def with_rot(rot, pos):
    m = np.eye(4)
    m[:3, :3] = rot
    m[3, :3] = pos
    return m


class Exporter:
    def __init__(self, pak_path, rb3, gh3_global, bind="gh3", alpha="mask", skel_name=None,
                 names=None, log=None, face_fit="eyes", eye_weight=0.5, hand_fit=True, lip_damp=0.5,
                 reweight=None, hair="rigid"):
        self.path = pak_path
        self.reweight = reweight
        if hair not in ("rigid", "physics"):
            raise ValueError(f"hair {hair!r}: rigid or physics")
        if hair == "physics" and bind != "gh3":
            raise ValueError("--hair physics needs the gh3 bind")
        self.hair = hair
        self.hair_spec = None       # the hairphys spec written beside the glb (--hair physics)
        self.rb3 = rb3
        self.bind = bind
        self.alpha = alpha
        self.face_fit = face_fit
        self.eye_weight = eye_weight
        self.lip_damp = lip_damp
        self.head_shift = None      # the face fit's move of the head joint (in), if any
        self.face_offsets = {}      # face joint -> distance from its GH3 bone at the bind (in)
        self.hand_fit = hand_fit
        self.log = log if log is not None else []
        self.names = names or {}
        self.outfit = os.path.basename(pak_path).split(".")[0].lower()
        self.pak = pak.Pak(pak_path)
        skins = self.pak.by_ext(".skin")
        if len(skins) != 1:
            raise ValueError(f"{len(skins)} .skin files in {pak_path}")
        self.skin = gh3skin.Skin(skins[0].data)
        self.texdicts = [gh3tex.TexDict(e.data) for e in self.pak.by_ext(".tex")]
        if skel_name:
            self.gsk = gh3skel.load(gh3_global, skel_name)
        else:
            self.gsk = None
            for cand in gh3skel.skeleton_candidates(self.outfit):
                try:
                    self.gsk = gh3skel.load(gh3_global, cand)
                    skel_name = cand
                    break
                except KeyError:
                    continue
            if self.gsk is None:
                raise KeyError(f"no skeleton found for {self.outfit}; pass --skeleton-name")
        self.note(f"GH3 pak {os.path.basename(pak_path)}; skeleton {skel_name} ({self.gsk.n} bones); "
                  f"skin: {len(self.skin.materials)} materials, {len(self.skin.meshes)} meshes")
        with open(BONE_MAP, encoding="utf-8") as f:
            bm = json.load(f)
        self.map = {}
        for b in bm["bones"]:
            k = int(b["key"], 16)
            if b["rb3"]:
                if b["rb3"] not in self.rb3.world:
                    raise ValueError(f"bone map target {b['rb3']} not in RB3's skeleton")
                self.map[k] = b["rb3"]
        self.what = {int(b["key"], 16): b["what"] for b in bm["bones"]}
        self.hair_joint = {}        # GH3 hair bone index -> its bone_hair_* joint (--hair physics)
        self.hair_chains = []       # [[GH3 bone index, ...]] root first
        if hair == "physics":
            self.find_hair_chains()

    # ------------------------------------------------------------ hair strands
    def is_accessory_bone(self, i):
        """GH3's 15 accessory bones (bone_map.json: "hair ..." and "torso accessory ...",
        ACC_01..15): each character hangs its own things on them, with its own parents
        (Axel's and Casey's hair, Grim Ripper's wings, Lou's tail)."""
        w = self.what.get(self.gsk.keys[i], "")
        return w.startswith("hair") or w.startswith("torso accessory")

    def find_hair_chains(self):
        """The accessory bones that hang off GH3's head (this character's own hierarchy) as
        chains root first, each named bone_hair_<where>-<n> by where it hangs around GH3's
        head (back, L/R side, front-L/R), so glTFMilo makes them CharHair strands
        (tools/gh2/hairphys.py). Chains without weights are left out; the rest of the
        accessory bones still fold into their parents."""
        weighted = set()
        for m in self.skin.meshes:
            weighted.update(int(b) for b in np.unique(m.bones[m.weights > 0]))
        head = next((i for i in range(self.gsk.n) if self.map.get(self.gsk.keys[i]) == HEAD), None)
        acc = [i for i in range(self.gsk.n) if self.is_accessory_bone(i)]
        hair = []
        for i in acc:       # under the head through accessory bones only
            p = self.gsk.parent[i]
            while p in acc:
                p = self.gsk.parent[p]
            if p == head:
                hair.append(i)
        kids = defaultdict(list)
        for i in hair:
            kids[self.gsk.parent[i]].append(i)
        hp = self.gsk.milo_pos(head)
        used = Counter()
        for root in (i for i in hair if self.gsk.parent[i] == head):
            chain = [root]
            while kids.get(chain[-1]):
                if len(kids[chain[-1]]) > 1:
                    raise ValueError(f"hair bone {self.bone_label(chain[-1])} branches; not handled")
                chain.append(kids[chain[-1]][0])
            if not weighted.intersection(chain):
                continue
            rel = np.mean([self.gsk.milo_pos(i) for i in chain], axis=0) - hp
            side = "L" if rel[0] < 0 else "R"
            where = (f"front-{side}" if rel[1] > 2.5 else "back" if rel[1] < -1.0 and abs(rel[0]) < 3.0
                     else side)
            used[where] += 1
            tag = where if used[where] == 1 else f"{where}{used[where]}"
            for k, i in enumerate(chain):
                self.hair_joint[i] = f"bone_hair_{tag}-{k + 1:02d}"
            self.hair_chains.append(chain)
        if not self.hair_chains:
            self.note("hair strands (--hair physics): no weighted hair bones; hair stays rigid")
            self.hair = "rigid"
            return
        self.note("hair strands (--hair physics): " + "; ".join(
            " > ".join(f"{self.hair_joint[i]} ({self.bone_label(i)})" for i in ch) for ch in self.hair_chains))

    def hair_worlds(self, worlds, prims):
        """Bind worlds of the hair joints (GH3's positions, Y along the strand as CharHair
        simulates it: hairphys.chain_frames) and each chain's length past its last joint, from
        the vertices that joint leads."""
        import hairphys
        allpos = np.concatenate([np.concatenate(p["pos"]) for p in prims.values()])
        allinf = [acc for p in prims.values() for acc in p["inf"]]
        out, tips = {}, {}
        for ch in self.hair_chains:
            names = [self.hair_joint[i] for i in ch]
            pos = [self.gsk.milo_pos(i) for i in ch]
            w_tip = np.array([acc.get(names[-1], 0.0) for acc in allinf])
            prev = pos[-1] - pos[-2] if len(pos) > 1 else pos[-1] - worlds[HEAD][3, :3]
            d, ln = hairphys.tip_extent(pos[-1], prev, allpos, w_tip)
            for n, m in zip(names, hairphys.chain_frames(pos, d)):
                out[n] = m
            tips[names[-1]] = ln
        return out, tips

    def note(self, s):
        self.log.append(s)

    def bone_label(self, i):
        k = self.gsk.keys[i]
        return self.names.get(k) or f"{self.what.get(k, '?')} [0x{k:08x}]"

    # ------------------------------------------------------------ bones
    def resolve(self, i, stats):
        """GH3 bone index -> RB3 joint, following GH3's parents to the first mapped bone."""
        if i in self.hair_joint:
            return self.hair_joint[i]
        n, first = i, True
        while n >= 0:
            t = self.map.get(self.gsk.keys[n])
            if t:
                if not first:
                    stats[f"{self.bone_label(i)} -> {t} (folded to ancestor)"] += 1
                return t
            first = False
            n = self.gsk.parent[n]
        stats[f"{self.bone_label(i)} -> bone_pelvis.mesh (no mapped ancestor)"] += 1
        return "bone_pelvis.mesh"

    def gh3_twin(self):
        """RB3 joint -> GH3 bone index that defines its position (first in skeleton order)."""
        twin = {}
        for i, k in enumerate(self.gsk.keys):
            t = self.map.get(k)
            if t and t not in twin:
                twin[t] = i
        return twin

    def gh3_joint_worlds(self, joints):
        """The gh3 bind: RB3 rest orientation swung to GH3's bone directions, GH3 positions."""
        twin = self.gh3_twin()
        rbw = {j: orthonormal(self.rb3.world[j]) for j in joints}
        gpos = {j: self.gsk.milo_pos(twin[j]) for j in joints if j in twin}
        jset = set(joints)
        out, swings = {}, {}

        def mapped_parent(j):
            return next((a for a in self.rb3.ancestors(j) if a in jset), None)

        def dir_child(j):
            short = j[len("bone_"):-len(".mesh")]
            c = DIR_CHILD.get(short)
            if c:
                return rb3name(c) if rb3name(c) in jset else None
            kids = [k for k in jset if mapped_parent(k) == j]
            return kids[0] if len(kids) == 1 else None

        order = sorted(joints, key=lambda j: len(self.rb3.ancestors(j)))
        for j in order:
            if self.rb3.under_head(j):
                continue
            short = j[len("bone_"):-len(".mesh")]
            c = dir_child(j)
            if short in NO_SWING:
                s = np.eye(3)
            elif c and j in gpos and c in gpos and np.linalg.norm(gpos[c] - gpos[j]) > 0.2:
                d_rb3 = rbw[c][3, :3] - rbw[j][3, :3]
                d_gh3 = gpos[c] - gpos[j]
                s = swing(d_rb3, d_gh3)
            else:
                p = mapped_parent(j)
                s = swings.get(p, np.eye(3))
            swings[j] = s
            pos = gpos.get(j)
            if pos is None or short in PARENT_RELATIVE:
                # no GH3 twin, or a helper whose GH3 twin sits elsewhere: RB3's own offset from
                # the mapped parent, carried by the parent (rigid with it at rest)
                p = mapped_parent(j)
                rel = rbw[j] @ np.linalg.inv(rbw[p])
                out[j] = orthonormal(rel @ out[p])
                continue
            out[j] = with_rot(rbw[j][:3, :3] @ s, pos)
        if HEAD in out:
            if self.face_fit == "eyes":
                # In game every face joint sits at RB3's offset from the head joint, so RB3's eye
                # joints can only turn the eyeballs about their own centres if the head joint is
                # bound where RB3's eye offsets put the eyes on GH3's (as Deluxe's GH3 Casey does).
                # GH3's eye bones sit at the eyeball centres. The head mesh then sits that much
                # lower/back on the neck in game.
                ds = []
                for e in ("bone_L-eye.mesh", "bone_R-eye.mesh"):
                    if e in gpos:
                        rel = rbw[e] @ np.linalg.inv(rbw[HEAD])
                        ds.append(gpos[e] - (rel @ out[HEAD])[3, :3])
                if ds:
                    d = np.mean(ds, axis=0)
                    out[HEAD] = out[HEAD].copy()
                    out[HEAD][3, :3] += d
                    self.head_shift = d
                    self.note(f"face fit: head joint bound {np.round(d, 2).tolist()} in "
                              f"(|{np.linalg.norm(d):.2f}|) off GH3's head so RB3's eye joints land on "
                              f"GH3's eyeball centres (left/right residual "
                              f"{np.linalg.norm(ds[0] - d):.2f} in)")
            for j in joints:
                if self.rb3.under_head(j):
                    rel = rbw[j] @ np.linalg.inv(rbw[HEAD])
                    out[j] = orthonormal(rel @ out[HEAD])
            off = {j: float(np.linalg.norm(out[j][3, :3] - gpos[j])) for j in joints
                   if self.rb3.under_head(j) and j in gpos}
            if off:
                self.face_offsets = off
                self.note("face joints bound this far from their GH3 bones (in): " +
                          ", ".join(f"{j[5:-5]} {d:.2f}" for j, d in sorted(off.items())))
        self.swings = swings
        return out

    def hand_fit_transforms(self, gh3_worlds, joints):
        """GH3 hands are bigger than RB3's (Axel's +42%): see gh2gltf.hand_fit_transforms."""
        return hand_fit_transforms(self.rb3, joints, gh3_worlds, self.note)

    def retarget_transforms(self, gh3_worlds, joints):
        """Per joint: GH3-bind -> RB3-rest; limb segments also scaled along the bone to RB3's
        length (about the joint), so they meet RB3's next joint (gh2gltf.retarget_transforms)."""
        return retarget_transforms(self.rb3, joints, gh3_worlds, self.note)

    # ------------------------------------------------------------ textures
    def texture(self, checksum):
        for td in self.texdicts:
            t = td.get(checksum)
            if t is not None:
                return t
        return None

    # ------------------------------------------------------------ build
    def build(self):
        stats = Counter()
        prims = defaultdict(lambda: {"pos": [], "nrm": [], "uv": [], "inf": [], "idx": [], "n": 0, "meshes": []})
        face_bones = set()
        for i in range(self.gsk.n):
            t = self.map.get(self.gsk.keys[i])
            if t and (self.rb3.under_head(t) or "finger" in t or "thumb" in t or "pinky" in t or "index0" in t):
                face_bones.add(i)
        self.skin_like = Counter()
        for mi, m in enumerate(self.skin.meshes):
            if m.single_bone != 255:
                raise ValueError("rigid GH3 meshes are not handled")
            pos = gh3skel.points_to_milo(m.pos)
            nrm = gh3skel.dirs_to_milo(m.normal)
            tris = m.triangles()
            fn = np.cross(pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]])
            agree = float(np.mean((fn * nrm[tris].sum(1)).sum(1) > 0)) if len(tris) else 1.0
            if agree < 0.5:
                tris = tris[:, [0, 2, 1]]
                agree = 1.0 - agree
            infl = []
            fw = 0.0
            for v in range(m.vertex_count):
                acc = defaultdict(float)
                for k in range(4):
                    w = m.weights[v, k]
                    if w <= 0:
                        continue
                    b = int(m.bones[v, k])
                    if b in face_bones:
                        fw += w
                    acc[self.resolve(b, stats)] += float(w)
                if self.eye_weight < 1.0:
                    for e in EYES:
                        if e in acc:
                            moved = acc[e] * (1.0 - self.eye_weight)
                            acc[e] -= moved
                            acc[HEAD] += moved
                            stats[f"{e}: {1 - self.eye_weight:.2f} of its weight moved to {HEAD}"] += 1
                if self.lip_damp > 0:
                    # the lip joints turn about RB3's pivots, inches off GH3's: as gh2gltf
                    for j, par in LIP_PARENT.items():
                        if acc.get(j, 0.0) > 0:
                            moved = acc[j] * self.lip_damp
                            acc[j] -= moved
                            acc[par] += moved
                            stats[f"lip damp: {self.lip_damp:.2f} of {j} moved to {par}"] += 1
                infl.append(acc)
            if m.vertex_count > 300 and fw / m.vertex_count > 0.3:   # head and hands, not eyes/lashes
                self.skin_like[m.material] += 1
            p = prims[m.material]
            p["idx"].append(tris + p["n"])
            p["pos"].append(pos)
            p["nrm"].append(nrm)
            p["uv"].append(m.uv)
            p["inf"] += infl
            p["n"] += m.vertex_count
            p["meshes"].append(mi)
            self.note(f"GH3 mesh {mi}: material {m.material:08x}, {m.vertex_count} verts, {len(tris)} tris "
                      f"(winding agrees with normals: {agree:.3f}), {len(m.pieces)} weight pieces")
        self.stats = stats
        return prims

    def material_name(self, checksum, index):
        m = self.skin.mat_by_checksum.get(checksum)
        kind = ""
        if m is not None and m.template == TEMPLATE_HAIR:
            kind = "_hair"
        elif self.skin_like.get(checksum):
            kind = "_skin"
        return f"gh3_{self.outfit}_m{index:02d}{kind}"

    def export(self, out_glb):
        prims = self.build()
        out_dir = os.path.dirname(os.path.abspath(out_glb))
        os.makedirs(out_dir, exist_ok=True)
        stem = f"gh3_{self.outfit}"

        used = set()
        for p in prims.values():
            for acc in p["inf"]:
                used.update(acc)
        joints = set(used) | set(self.map.values())
        hair_parent = {}
        if self.hair == "physics":
            # each strand's root hangs off RB3's bone_hair (at the head joint, unturned), as
            # RB3's own hair strands do
            joints.add(HAIR_ROOT)
            for ch in self.hair_chains:
                names = [self.hair_joint[i] for i in ch]
                joints.update(names)
                for k, n in enumerate(names):
                    hair_parent[n] = names[k - 1] if k else HAIR_ROOT

        def depth(j):
            return depth(hair_parent[j]) + 1 if j in hair_parent else len(self.rb3.ancestors(j))

        joints = sorted(joints, key=lambda j: (depth(j), j))
        jindex = {j: i for i, j in enumerate(joints)}
        jparent = {j: hair_parent.get(j) or next((a for a in self.rb3.ancestors(j) if a in jindex), None)
                   for j in joints}
        rb3_joints = [j for j in joints if j not in hair_parent]

        gh3w = self.gh3_joint_worlds(rb3_joints)
        if self.hand_fit and self.bind != "rb3":
            hxf, htarget = self.hand_fit_transforms(gh3w, rb3_joints)
            if hxf:
                deform_prims(prims, hxf)
                gh3w.update(htarget)
        mat_names = {}
        for i, (c, p) in enumerate(sorted(prims.items(), key=lambda kv: kv[1]["meshes"][0])):
            mat_names[c] = self.material_name(c, i)
        if self.reweight:
            import reweight
            reweight.apply(prims, gh3w, reweight.load(self.reweight), mat_names, self.note)
        hair_tips = None
        if hair_parent:
            hw, hair_tips = self.hair_worlds(gh3w, prims)
            gh3w.update(hw)
        if self.bind == "gh3":
            jworld = gh3w
        else:
            jworld = {j: orthonormal(self.rb3.world[j]) for j in joints}
        if self.bind == "retarget":
            deform_prims(prims, self.retarget_transforms(gh3w, joints))

        g = GlbWriter()
        nodes = []
        for j in joints:
            pw = jworld[jparent[j]] if jparent[j] else np.eye(4)
            nodes.append({"name": j, "matrix": mat_list(jworld[j] @ np.linalg.inv(pw))})
        for j in joints:
            if jparent[j]:
                nodes[jindex[jparent[j]]].setdefault("children", []).append(jindex[j])
        if hair_parent:
            import hairphys
            # glTFMilo reads the CharHair's physics from the first hair joint's extras;
            # hairphys.patch sets them again with the rest
            first = self.hair_joint[self.hair_chains[0][0]]
            nodes[jindex[first]]["extras"] = {f"milo_hair_{k}": v for k, v in hairphys.PHYSICS.items()
                                              if k in ("stiffness", "torsion", "inertia", "gravity",
                                                       "friction", "weight")}
        ibm = np.stack([clean_affine(np.linalg.inv(jworld[j])) for j in joints]).astype(np.float32)
        ibm_acc = g.accessor(ibm.reshape(len(joints), 16), "MAT4", 5126)
        roots = [jindex[j] for j in joints if not jparent[j]]
        skin = {"name": f"{stem}_skin", "joints": list(range(len(joints))),
                "inverseBindMatrices": ibm_acc, "skeleton": roots[0]}

        img_index, textures, images, materials, mat_index = {}, [], [], [], {}
        from PIL import Image

        def add_image(key, arr):
            if key in img_index:
                return img_index[key]
            png_path = os.path.join(out_dir, f"{stem}_{key}.png")
            Image.fromarray(arr, "RGBA" if arr.shape[2] == 4 else "RGB").save(png_path)
            with open(png_path, "rb") as f:
                bv = g.view(f.read())
            images.append({"name": key, "bufferView": bv, "mimeType": "image/png"})
            textures.append({"source": len(images) - 1, "sampler": 0})
            img_index[key] = len(textures) - 1
            return img_index[key]

        def decoded(checksum):
            t = self.texture(checksum)
            if t is None:
                return None, None
            return t, t.decode()

        def material(checksum):
            if checksum in mat_index:
                return mat_index[checksum]
            m = self.skin.mat_by_checksum.get(checksum)
            name = self.material_name(checksum, len(materials))
            gm = {"name": name, "pbrMetallicRoughness": {"metallicFactor": 0.0, "roughnessFactor": 1.0}}
            texs = m.textures if m else []
            if m is not None and m.template in TEMPLATE_NDS and len(texs) >= 2:
                normal_c, diffuse_c = texs[0], texs[1]
                spec_c = texs[2] if len(texs) > 2 else None
            else:
                fmts = [(c, self.texture(c)) for c in texs]
                if len(fmts) >= 2 and fmts[0][1] and fmts[0][1].gpu_format == gh3tex.GPU_DXN:
                    normal_c, diffuse_c = texs[0], texs[1]    # the skin-shader order
                else:
                    diffuse_c = next((c for c, t in fmts if t and t.gpu_format != gh3tex.GPU_DXN), None)
                    normal_c = next((c for c, t in fmts if t and t.gpu_format == gh3tex.GPU_DXN), None)
                spec_c = None
                self.note(f"material {checksum:08x}: template {m.template if m else 0:08x} not known; "
                          f"guessed diffuse {diffuse_c or 0:08x}, normal {normal_c or 0:08x}")
            dt, diff = decoded(diffuse_c) if diffuse_c else (None, None)
            if diff is None:
                arr = np.full((4, 4, 3), 128, np.uint8)
                key = f"m{len(materials):02d}_grey"
                self.note(f"material {checksum:08x}: no diffuse texture; grey")
            else:
                arr, key = diff, f"{diffuse_c:08x}"
                has_alpha = arr[..., 3].min() < 255
                if m is not None and m.blend == BLEND_ALPHA and has_alpha:
                    gm["alphaMode"] = "MASK" if self.alpha == "mask" else "BLEND"
                    if self.alpha == "mask":
                        gm["alphaCutoff"] = 0.5
                else:
                    arr = np.ascontiguousarray(arr[..., :3])
                    if has_alpha:
                        key += "_rgb"
            gm["pbrMetallicRoughness"]["baseColorTexture"] = {"index": add_image(key, arr)}
            nt, nm = decoded(normal_c) if normal_c else (None, None)
            if nm is not None and nt.gpu_format == gh3tex.GPU_DXN:
                gm["normalTexture"] = {"index": add_image(f"{normal_c:08x}", np.ascontiguousarray(nm[..., :3]))}
            elif normal_c:
                self.note(f"material {checksum:08x}: normal slot {normal_c:08x} is not a DXN texture; skipped")
            if spec_c:
                st, sp = decoded(spec_c)
                if sp is not None:
                    Image.fromarray(sp).save(os.path.join(out_dir, f"{stem}_{spec_c:08x}_spec.png"))
            gm["doubleSided"] = bool(m is not None and m.flags & 0x1 and m.blend == BLEND_ALPHA)
            materials.append(gm)
            mat_index[checksum] = len(materials) - 1
            self.note(f"material {name}: GH3 {checksum:08x} template "
                      f"{(m.template if m else 0):08x} blend {m.blend if m else '?'} flags "
                      f"{(m.flags if m else 0):#x} diffuse {diffuse_c and f'{diffuse_c:08x}'} "
                      f"({dt.width}x{dt.height} {dt.format_name})" if dt else f"material {name}: GH3 {checksum:08x}")
            return mat_index[checksum]

        meshes_json, mesh_nodes, inf_hist = [], [], Counter()
        for checksum, p in sorted(prims.items(), key=lambda kv: kv[1]["meshes"][0]):
            pos = np.concatenate(p["pos"]).astype(np.float32)
            nrm = np.concatenate(p["nrm"]).astype(np.float32)
            uv = np.concatenate(p["uv"]).astype(np.float32)
            idx = np.concatenate(p["idx"])
            J = np.zeros((len(pos), 4), np.uint16)
            Wt = np.zeros((len(pos), 4), np.float32)
            for i, acc in enumerate(p["inf"]):
                top = sorted(acc.items(), key=lambda kv: -kv[1])
                inf_hist[len(top)] += 1
                top = top[:4]
                s = sum(w for _, w in top) or 1.0
                for k, (j, w) in enumerate(top):
                    J[i, k] = jindex[j]
                    Wt[i, k] = w / s
            mi = material(checksum)
            short = materials[mi]["name"][len(f"gh3_{self.outfit}_"):]
            node_name = mesh_node_name(f"{self.outfit}_{short}")
            attrs = {
                "POSITION": g.accessor(pos, "VEC3", 5126, minmax=True),
                "NORMAL": g.accessor(nrm, "VEC3", 5126),
                "TANGENT": g.accessor(tangents(pos.astype(np.float64), nrm.astype(np.float64),
                                               uv.astype(np.float64), idx).astype(np.float32), "VEC4", 5126),
                "TEXCOORD_0": g.accessor(uv, "VEC2", 5126),
                "JOINTS_0": g.accessor(J, "VEC4", 5123),
                "WEIGHTS_0": g.accessor(Wt, "VEC4", 5126),
            }
            itype = 5123 if len(pos) < 65536 else 5125
            ind = g.accessor(idx.reshape(-1).astype(np.uint16 if itype == 5123 else np.uint32),
                             "SCALAR", itype, target=34963)
            meshes_json.append({"name": node_name, "primitives": [
                {"attributes": attrs, "indices": ind, "material": mi, "mode": 4}]})
            nodes.append({"name": node_name, "mesh": len(meshes_json) - 1, "skin": 0})
            mesh_nodes.append(len(nodes) - 1)
            self.note(f"node {node_name}: GH3 meshes {p['meshes']}, {len(pos)} verts, {len(idx)} tris")
        self.note("influences per vertex before trimming: " +
                  ", ".join(f"{k}: {v}" for k, v in sorted(inf_hist.items())))
        for s, c in sorted(self.stats.items()):
            self.note(f"remap {s}: {c} influences")
        gltf = {
            "asset": {"version": "2.0", "generator": "band3 tools/gh3/gh3gltf.py"},
            "scene": 0,
            "scenes": [{"name": stem, "nodes": roots + mesh_nodes}],
            "nodes": nodes,
            "meshes": meshes_json,
            "skins": [skin],
            "materials": materials,
            "textures": textures,
            "images": images,
            "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}],
            "extras": {"gh3_source": os.path.basename(self.path), "bind": self.bind},
        }
        g.write(out_glb, gltf)
        self.note(f"joints {len(joints)}; wrote {out_glb}")
        if hair_parent:
            self.write_hair_spec(out_glb, prims, jworld, mat_names, hair_tips)
        return out_glb

    def write_hair_spec(self, out_glb, prims, jworld, mat_names, tips):
        """<stem>.hair.json for hairphys.patch: the strands and RB3's collides fitted to this
        body (the bind's vertices, hair meshes left out, each led by its heaviest joint)."""
        import hairphys
        pts, dom = [], []
        for c, p in prims.items():
            if "_hair" in mat_names[c]:
                continue
            pts.append(np.concatenate(p["pos"]))
            dom += [max(acc.items(), key=lambda kv: kv[1])[0] if acc else "" for acc in p["inf"]]
        pts = np.concatenate(pts)
        gender = self.rb3.gender or "male"
        templates = hairphys.rb3_templates(gender)
        collides = hairphys.fit_collides(templates, self.rb3.world, self.rb3.ancestors, jworld, pts, dom,
                                         self.rb3.ancestors, self.note)
        chains = [[self.hair_joint[i] for i in ch] for ch in self.hair_chains]
        spec = hairphys.build_spec(chains, jworld, HAIR_ROOT, tips, jworld[HEAD], collides, note=self.note)
        spec["prefab"] = os.path.splitext(os.path.basename(out_glb))[0]
        spec["gender"] = gender
        path = os.path.splitext(out_glb)[0] + ".hair.json"
        with open(path, "w", encoding="utf-8") as f:
            json.dump(spec, f, indent=1)
        self.hair_spec = path
        self.note(f"wrote {path}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("source")
    ap.add_argument("out")
    ap.add_argument("--bind", choices=("gh3", "rb3", "retarget"), default="gh3")
    ap.add_argument("--reweight", help="tools/gh2/reweight.py preset or rules file, before the bind")
    ap.add_argument("--alpha", choices=("mask", "blend"), default="mask")
    ap.add_argument("--skeleton-name")
    ap.add_argument("--extract", default=DEFAULT_EXTRACT)
    ap.add_argument("--rb3-skeleton", default=DEFAULT_SKELETON)
    ap.add_argument("--names", help="QB key -> name list (outside the repo), for the report")
    ap.add_argument("--face-fit", choices=("eyes", "rb3"), default="eyes",
                    help="eyes (default): head joint bound so RB3's eye joints sit on GH3's eyeball "
                         "centres; rb3: face joints at RB3's offsets from GH3's head (before 2026-11-19)")
    ap.add_argument("--eye-weight", type=float, default=0.5,
                    help="share of the eyeballs' weight left on the eye joints, the rest moved to "
                         "the head (Deluxe's GH3 Casey: 0.5; 1 = before)")
    ap.add_argument("--no-hand-fit", action="store_true",
                    help="keep GH3's hands and finger joints as they are (before 2026-11-19)")
    ap.add_argument("--lip-damp", type=float, default=0.5,
                    help="share of each lip joint's weight moved to the head (upper lip, corners) "
                         "or the jaw (lower lip), as gh2gltf's; 0 = none (before 2026-11-19)")
    ap.add_argument("--gender", choices=("male", "female", "skeleton"),
                    help="bind against the game's rest for this gender (deform clip + viseme "
                         "Base, gh2gltf.Skeleton); default: gh3_meta.gender() of the pak; "
                         "'skeleton' = skeleton.milo's rest as before 2026-11-20")
    ap.add_argument("--hair", choices=("rigid", "physics"), default="rigid",
                    help="rigid (default): hair strand bones folded into the head; physics: kept as "
                         "bone_hair_* chains for glTFMilo's CharHair, with <out>.hair.json for "
                         "tools/gh2/hairphys.py patch (RB3's long-hair physics and collides)")
    a = ap.parse_args()
    if a.gender is None:
        import gh3_meta
        a.gender = gh3_meta.gender(os.path.basename(a.source).split(".")[0])
    rb3 = Skeleton(a.rb3_skeleton, None if a.gender == "skeleton" else a.gender)
    gpak = os.path.join(a.extract, "DATA", "COMPRESSED", "ZONES", "global.pak.xen")
    ex = Exporter(find_pak(a.source, a.extract), rb3, gpak, a.bind, a.alpha, a.skeleton_name,
                  gh3skel.load_names(a.names), face_fit=a.face_fit, eye_weight=a.eye_weight,
                  hand_fit=not a.no_hand_fit, lip_damp=a.lip_damp, reweight=a.reweight, hair=a.hair)
    ex.export(a.out)
    rep = os.path.splitext(a.out)[0] + ".report.txt"
    with open(rep, "w", encoding="utf-8") as f:
        f.write("\n".join(ex.log) + "\n")
    print("\n".join(ex.log))


if __name__ == "__main__":
    main()

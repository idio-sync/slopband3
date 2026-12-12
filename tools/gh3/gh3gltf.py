"""Export a Guitar Hero III (Xbox 360) character pak as a skinned .glb for glTFMilo.

usage: gh3gltf.py <character pak, e.g. axel_1 | path to axel_1.pak.xen> <out.glb>
                  [--bind gh3|rb3|retarget] [--alpha mask|blend] [--skeleton-name NAME]
                  [--extract <x_gh3 dir>] [--rb3-skeleton <RB3 skeleton.milo_xbox>]
                  [--names <QB key name list, kept outside the repo>] [--reweight PRESET|RULES.json]

The glb follows tools/gh2/GLTFMILO_NOTES.md like gh2gltf.py does: Milo space (inches, Z up,
facing +Y, the character's left at -X), joint nodes named exactly like RB3's bones and
parented along RB3's skeleton, one skin, bind pose = the joints' node world matrices (with
matching inverseBindMatrices), mesh nodes named gltf_* at identity, one material per GH3
material with a unique name, at most 4 influences, tangents, base colour, normal and specular
maps (the specular as KHR_materials_specular's colour texture). PNGs are written beside the glb
as well; <out>.light.json each Mat's specular colour and power, diffuse colour, rim and hair
sheen from the GH3 material's constants, for matlight.py after glTFMilo. <out>.report.txt lists
what was mapped and folded.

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
import matlight  # noqa: E402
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

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_EXTRACT = rb_imports.path(r"extract\x_gh3")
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
TEMPLATE_HAIR_SET = {TEMPLATE_HAIR}
# SkinShaderEnvMap and SkinShaderEnvMap_VertexColor (QB keys of the names): GH3's metal, with a
# small reflection map as a fourth texture (Judy 1 and 2's, Slash's; 3 of the 23 outfits)
TEMPLATE_ENV = {0x96A8D9B5, 0x9C2D3C81}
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
# Per skeleton, bone_map.json targets changed by the bone's "what" (None: fold into the ancestor).
# Lou (gh3_guitarist_satan) stands on hooves: GH3's ankle is his hock, 14 in up the leg, and his
# toe bone the pastern, 3.3 in above the hoof's sole, with the hoof hanging below it. RB3's clips
# turn the ankle for a foot whose toe joint lies on the sole 7 in ahead: on Lou's 11.7 in hock to
# pastern they swung the hoof 3-6 in under the stage when the heel lifts (tools/ghcheck/ownlen.py
# floor: his lowest vertex spread -2.8..+1.2 in about the floor against the cast's -1.3..+0.2).
# So the hock folds into the knee (the shin and cannon bone rigid, the hock's angle as modelled),
# RB3's ankle is bound at the pastern and RB3's toe joint at RB3's offset from it (nothing on it):
# the hoof turns about the pastern, low as RB3's ankle, as an RB3 foot does.
MAP_OVERRIDE = {
    "gh3_guitarist_satan": {"left ankle": None, "right ankle": None,
                            "left toe": "bone_L-ankle.mesh", "right toe": "bone_R-ankle.mesh"},
}

# --cloth physics: accessory chains hung off the body (Grim Ripper's wings) as simulated
# CharHair strands. GH3_FORMAT_NOTES.md, "Wings".
CLOTH_PREFIX = "bone_hair_cloth_"   # still bone_hair_* for glTFMilo, told apart by the tools (as gh2gltf's)
CLOTH_ROOT = "bone_spine3.mesh"     # the strands' RB3 parent: the clavicles turn with the arms, and the
                                    # wing roots on them tore at the shoulders (reweight.py's "far" rule)
# the body bones a wing/cape vertex may share with its strand; weight a strand leads on a vertex
# that holds 10% or more on any other body bone (a sleeve, the robe's front) stays where the
# rigid build puts it
CLOTH_SHARE_OK = {"bone_spine3.mesh", "bone_L-clavicle.mesh", "bone_R-clavicle.mesh"}
CLOTH_BODY_HELD = 0.1
CLOTH_MIN_WEIGHT = 8.0     # a strand leading less skin weight than this stays rigid
CLOTH_WING_DROP = 0.8      # a strand falling less than this share of its length sticks out (a wing:
                           # Grim's upper wing arms fall 0.68, at ~45 deg; his feather layer and
                           # RB3's capes 0.87-1.0)
CLOTH_LEGS_WITHIN = 12.0   # a strand reaching this far above the pelvis hooks the legs' collides too
# CharHair physics per kind. RB3's CharHair (the decompilation's SimulateInternal) pulls each
# point by `stiffness` towards straight on from its parent segment (the first point towards the
# bind direction in the root's parent's frame), keeps `inertia` of the last step's motion and
# drops gravity 3.86 in/s^2 * gravity a step: a point sags gravity * 0.064 / stiffness in off its
# rest. RB3's own strands that stick out hold with stiffness 0.3 (feathers) to 0.7 (a scarf),
# its capes hang at 0.04 / inertia 0.7.
# Chosen with tools/ghcheck/clothsim.py over RB3's guitar and drum clips (2026-11-22): wings at
# 0.15 / inertia 0.6 swung round in front of the body in the jumps (7 vertices ahead of
# spine3; rigid 0) and stretched faces past 3x; 0.3 / 0.4 keeps them behind and still swings
# (p99 3.5 in a frame, up to 18.8 in); the feather layer 0.12 / 0.5.
CLOTH_PHYSICS = {
    "wing": {"stiffness": 0.3, "torsion": 0.8, "inertia": 0.4, "gravity": 1.0, "weight": 0.7,
             "friction": 0.0, "min_slack": 0.0, "max_slack": 0.0},
    "cape": {"stiffness": 0.12, "torsion": 0.5, "inertia": 0.5, "gravity": 1.0, "weight": 0.7,
             "friction": 0.0, "min_slack": 0.0, "max_slack": 0.0},
}
CLOTH_RADIUS = {"wing": (1.0, 0.0), "cape": (1.0, 0.0)}
# outfits whose accessory chains simulate in tools/gh3/dropin.py (--cloth auto)
CLOTH_DEFAULT = {"ripper_1"}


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


def _cum_len(poly):
    return np.sum(np.linalg.norm(np.diff(np.asarray(poly, float), axis=0), axis=1))


def with_rot(rot, pos):
    m = np.eye(4)
    m[:3, :3] = rot
    m[3, :3] = pos
    return m


class Exporter:
    # names of the glb's stem, Mats and mesh nodes (<PREFIX>_<outfit>_m00...); GHWT's exporter
    # (tools/ghwt/ghwtgltf.py) subclasses this with "ghwt"
    PREFIX = "gh3"
    CLOTH_ROOT = CLOTH_ROOT
    CLOTH_SHARE_OK = CLOTH_SHARE_OK
    CLOTH_BODY_HELD = CLOTH_BODY_HELD
    CLOTH_MIN_WEIGHT = CLOTH_MIN_WEIGHT
    CLOTH_WING_DROP = CLOTH_WING_DROP
    CLOTH_LEGS_WITHIN = CLOTH_LEGS_WITHIN
    CLOTH_PHYSICS = CLOTH_PHYSICS
    CLOTH_RADIUS = CLOTH_RADIUS

    def __init__(self, pak_path, rb3, gh3_global, bind="gh3", alpha="mask", skel_name=None,
                 names=None, log=None, face_fit="eyes", eye_weight=0.5, hand_fit=True, lip_damp=0.5,
                 reweight=None, hair="rigid", cloth="rigid"):
        self.path = pak_path
        self.reweight = reweight
        if hair not in ("rigid", "physics"):
            raise ValueError(f"hair {hair!r}: rigid or physics")
        if hair == "physics" and bind != "gh3":
            raise ValueError("--hair physics needs the gh3 bind")
        if cloth not in ("rigid", "physics"):
            raise ValueError(f"cloth {cloth!r}: rigid or physics")
        if cloth == "physics" and bind != "gh3":
            raise ValueError("--cloth physics needs the gh3 bind")
        self.hair = hair
        self.cloth = cloth
        self.hair_spec = None       # the hairphys spec written beside the glb (--hair physics)
        self.light_spec = None      # matlight's sidecar written beside the glb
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
        if not skins:
            raise ValueError(f"no .skin in {pak_path}")
        # GH3's character paks hold one skin; Guitar Hero: Aerosmith's can add props as skins of
        # their own (Joe Perry's talk-box tube from his mouth to the floor, JoeP_2's guitars on
        # the guitar bones). The body is the biggest: the rest are left out.
        skins = sorted(skins, key=lambda e: len(e.data), reverse=True)
        self.skin = gh3skin.Skin(skins[0].data)
        for e in skins[1:]:
            extra = gh3skin.Skin(e.data)
            self.note(f"left out skin {e.full:#010x}: {len(extra.meshes)} meshes, "
                      f"{sum(m.vertex_count for m in extra.meshes)} vertices (a prop beside the body)")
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
        for what, target in MAP_OVERRIDE.get(skel_name, {}).items():
            k = next(k for k, w in self.what.items() if w == what)
            if target is None:
                self.map.pop(k, None)
            else:
                self.map[k] = target
            self.note(f"bone map for {skel_name}: {what} -> {target or 'folded into its ancestor'}")
        self.hair_joint = {}        # GH3 hair bone index -> its gh3hair_* name while reading the skin
        self.hair_chains = []       # [(tag, [GH3 bone index, ...] root first)]; after resample_hair
                                    # [{tag, names, joints, tip_dir, tip}] (--hair physics)
        self.hair_share = {}
        self.hair_lines = []        # each chain's line, its re-rooting or why it stays rigid
        self.cloth_joint = {}       # GH3 accessory bone index -> its gh3cloth_* name while reading the skin
        self.cloth_fold = {}        # gh3cloth_* name -> the RB3 joint the rigid build folds it into
        self.cloth_chains = []      # [{tag, kind, bones, temp, ...}]; after resample_cloth the kept ones
                                    # [{tag, kind, names, joints, tip_dir, tip, parent}]
        self.cloth_lines = []       # each chain, simulated or why it stays rigid
        self.acc_vertices = set()   # id() of the influence dicts with accessory weight (--cloth physics)
        if hair == "physics":
            self.find_hair_chains()
        if cloth == "physics":
            self.find_cloth_chains()

    # ------------------------------------------------------------ hair strands
    def is_accessory_bone(self, i):
        """GH3's 15 accessory bones (bone_map.json: "hair ..." and "torso accessory ...",
        ACC_01..15): each character hangs its own things on them, with its own parents
        (Axel's and Casey's hair, Grim Ripper's wings, Lou's tail)."""
        w = self.what.get(self.gsk.keys[i], "")
        return w.startswith("hair") or w.startswith("torso accessory")

    def find_hair_chains(self):
        """The accessory bones that hang off GH3's head (this character's own hierarchy) as
        chains root first, tagged by where they hang around GH3's head (back, L/R side,
        front-L/R). Chains without weights are left out; the rest of the accessory bones still
        fold into their parents. The chains' bones are named gh3hair_<tag>-<n> while the skin
        is read; resample_hair then turns each into simulated bone_hair_<tag>-<n> joints (which
        glTFMilo makes CharHair strands, tools/gh2/hairphys.py) or folds it into the head."""
        weighted = set()
        hair_w, all_w = Counter(), Counter()     # each bone's weight in hair-template meshes, all
        for m in self.skin.meshes:
            weighted.update(int(b) for b in np.unique(m.bones[m.weights > 0]))
            mat = self.skin.mat_by_checksum.get(m.material)
            is_hair = mat is not None and mat.template in TEMPLATE_HAIR_SET
            for b, w in zip(m.bones.reshape(-1), m.weights.reshape(-1)):
                if w > 0:
                    all_w[int(b)] += float(w)
                    if is_hair:
                        hair_w[int(b)] += float(w)
        self.hair_share = {}        # chain tag -> share of its weight in hair-template meshes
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
            branched = False
            while kids.get(chain[-1]):
                if len(kids[chain[-1]]) > 1:
                    self.note(f"hair bone {self.bone_label(chain[-1])} branches; subtree stays rigid on the head")
                    branched = True
                    break
                chain.append(kids[chain[-1]][0])
            if branched or not weighted.intersection(chain):
                continue

            def hshare(bones):
                tot = sum(all_w[i] for i in bones)
                return sum(hair_w[i] for i in bones) / tot if tot else 0.0
            if hshare(chain) >= 0.5:
                # a hair chain whose last bones lead other meshes (Slash's third bones: his
                # jacket's lapels): those fold into the head as in the rigid build
                while len(chain) > 1 and hshare(chain[-1:]) < 0.5:
                    self.note(f"hair chain: {self.bone_label(chain[-1])} leads {hshare(chain[-1:]):.0%} hair-template "
                              f"weight; left off the strand")
                    chain = chain[:-1]
            rel = np.mean([self.gsk.milo_pos(i) for i in chain], axis=0) - hp
            side = "L" if rel[0] < 0 else "R"
            where = (f"front-{side}" if rel[1] > 2.5 else "back" if rel[1] < -1.0 and abs(rel[0]) < 3.0
                     else side)
            used[where] += 1
            tag = where if used[where] == 1 else f"{where}{used[where]}"
            for k, i in enumerate(chain):
                self.hair_joint[i] = f"gh3hair_{tag}-{k + 1:02d}"
            tot = sum(all_w[i] for i in chain)
            self.hair_share[tag] = sum(hair_w[i] for i in chain) / tot if tot else 0.0
            self.hair_chains.append((tag, chain))
        if not self.hair_chains:
            self.note("hair strands (--hair physics): no weighted hair bones; hair stays rigid")
            self.hair = "rigid"
            return
        self.note("hair chains (--hair physics): " + "; ".join(
            f"{tag} [{self.hair_share[tag]:.0%} in hair meshes]: " +
            " > ".join(f"{self.bone_label(i)}" for i in ch) for tag, ch in self.hair_chains))

    def resample_hair(self, prims):
        """Each GH3 hair chain (its bones and the tip past the last, from the vertices that bone
        leads) re-rooted as RB3's strands hang (hairphys.reroot): the simulation starts where
        the strand comes down to hairphys.ROOT_BELOW_EYES under GH3's eyes, in GH3_SEG-long
        bone_hair_<tag>-<n> joints; the chain's weight on each vertex moves to those joints by
        where the vertex lies along the strand (hairphys.strand_weights), above the root to the
        head. A chain that isn't hair (mostly outside hair-template meshes; not starting on the
        scalp; nothing hanging below the root level) folds into the head as in the rigid build.
        Sets self.hair_chains to [{tag, names, joints, tip_dir, tip}]."""
        import hairphys
        allpos = np.concatenate([np.concatenate(p["pos"]) for p in prims.values()])
        allinf = [acc for p in prims.values() for acc in p["inf"]]
        twin = self.gh3_twin()
        eyes = [self.gsk.milo_pos(twin[e]) for e in EYES if e in twin]
        head = twin.get(HEAD)
        if not eyes or head is None:
            raise ValueError("--hair physics needs GH3's eye and head bones")
        level = float(np.mean([e[2] for e in eyes])) - hairphys.ROOT_BELOW_EYES
        hp = self.gsk.milo_pos(head)
        out = []
        for tag, ch in self.hair_chains:
            old = [self.hair_joint[i] for i in ch]
            pos = [self.gsk.milo_pos(i) for i in ch]
            w_tip = np.array([acc.get(old[-1], 0.0) for acc in allinf])
            prev = pos[-1] - pos[-2] if len(pos) > 1 else pos[-1] - hp
            d, ln = hairphys.tip_extent(pos[-1], prev, allpos, w_tip)
            poly = np.array(pos + [pos[-1] + d * ln])
            share = np.array([sum(acc.get(o, 0.0) for o in old) for acc in allinf])
            sel = np.nonzero(share > 0)[0]
            plan, why = hairphys.reroot(poly, level, seg=hairphys.GH3_SEG)
            if plan is not None:
                # how the hanging part sits: its mean ahead of the eyes (Y; the ears are ~3 in
                # behind them), and how much of the mesh it leads is also held by the body
                free = np.array(plan["joints"] + [poly[-1]])
                ahead = float(np.mean(free[:, 1]) - np.mean([e[1] for e in eyes]))
                # of the weight that would swing (below the root), the part on vertices the body
                # also holds (>= 10% on a body joint): those tear where strand and body part
                hw0, _ = hairphys.strand_weights(hairphys.project(poly, allpos[sel])[0], plan)
                swing = share[sel] * (1.0 - hw0)
                held = np.array([sum(w for j, w in allinf[v].items() if j not in old and j != HEAD
                                     and not self.rb3.under_head(j)) / max(sum(allinf[v].values()), 1e-9)
                                 for v in sel])
                body = float(swing[held >= 0.1].sum() / max(swing.sum(), 1e-9))
                plan["ahead"], plan["body"] = ahead, body
            if plan is not None and hairphys.over_face(poly, plan["s_root"], eyes):
                plan, why = None, "hangs in front of the face"
            elif plan is not None and plan["ahead"] > -hairphys.EAR_BEHIND_EYES:
                plan, why = None, (f"hangs beside the face, {plan['ahead']:+.1f} in from the eyes, ahead of "
                                   f"the ears (a face-framing lock swings across the face)")
            elif plan is not None and self.hair_share[tag] < hairphys.MIN_HAIR_SHARE:
                plan, why = None, (f"leads {self.hair_share[tag]:.0%} hair-template weight: a skin-shaded "
                                   f"mesh the body also holds ({plan['body']:.0%} of its swing; Izzy 1's tore "
                                   f"at the shoulders)")
            elif plan is not None and plan["s_root"] > hairphys.MAX_RIGID_RATIO * plan["free"]:
                plan, why = None, (f"{plan['s_root']:.1f} in of it stays rigid above only {plan['free']:.1f} in that "
                                   f"would swing (a tied pigtail: its end hinges sideways at the root)")
            elif plan is not None and plan["free"] > hairphys.MAX_FREE:
                plan, why = None, (f"{plan['free']:.1f} in hang below the root level, longer than RB3's "
                                   f"longest strands (it whips round the neck)")
            if plan is not None and share.sum() < hairphys.MIN_STRAND_WEIGHT:
                plan, why = None, f"leads only {share.sum():.1f} of skin weight (the mesh hardly follows it)"
            self.hair_lines.append({"tag": tag, "poly": poly, "plan": plan, "why": why, "level": level})
            if plan is None:
                for v in sel:
                    acc = allinf[v]
                    for o in old:
                        acc.pop(o, None)
                    acc[HEAD] = acc.get(HEAD, 0.0) + float(share[v])
                self.note(f"hair chain {tag} ({len(ch)} bones, {float(_cum_len(poly)):.1f} in): rigid on the "
                          f"head: {why}")
                continue
            names = [f"bone_hair_{tag}-{k + 1:02d}" for k in range(len(plan["joints"]))]
            s, dist = hairphys.project(poly, allpos[sel])
            hw, W = hairphys.strand_weights(s, plan)
            for r, v in enumerate(sel):
                acc = allinf[v]
                for o in old:
                    acc.pop(o, None)
                c = float(share[v])
                if hw[r] > 0:
                    acc[HEAD] = acc.get(HEAD, 0.0) + c * float(hw[r])
                for k, n in enumerate(names):
                    if W[r, k] > 0:
                        acc[n] = acc.get(n, 0.0) + c * (1.0 - float(hw[r])) * float(W[r, k])
            moved = float(np.sum(share[sel] * (1 - hw)))
            out.append({"tag": tag, "names": names, "joints": plan["joints"], "tip_dir": plan["tip_dir"],
                        "tip": plan["tip"]})
            self.note(f"hair chain {tag}: {len(ch)} GH3 bones, {float(_cum_len(poly)):.1f} in; simulated from "
                      f"{plan['s_root']:.1f} in down (at {plan['joints'][0][2] - hp[2]:+.1f} in from the head joint, "
                      f"{plan['free']:.1f} in hanging, {plan['drop']:.1f} in drop, {plan['ahead']:+.1f} in from the "
                      f"eyes, {plan['body']:.0%} body-held) in {len(names)} points of "
                      f"{plan['step']:.2f} in; {len(sel)} vertices, {moved:.1f} of {float(share.sum()):.1f} weight "
                      f"on the strand, the rest on the head")
        self.hair_chains = out
        if not out:
            self.note("hair strands (--hair physics): no chain is hanging hair; hair stays rigid")
            self.hair = "rigid"
            return
        # cards bridging two strands (or a strand and the scalp) tear where they part: blend
        # the strands' and the head's weights over each mesh's neighbouring vertices
        jset = {HEAD} | {n for ch in out for n in ch["names"]}
        for p in prims.values():
            if not any(j in jset and j != HEAD for acc in p["inf"] for j in acc):
                continue
            hairphys.smooth_weights(np.concatenate(p["idx"]), p["inf"], jset, iters=hairphys.GH3_SMOOTH_ITERS,
                                    keep=hairphys.SMOOTH_KEEP, pos=np.concatenate(p["pos"]))
            # at most 4 influences reach the glb, and the export's cut (the 4 largest,
            # renormalised) would shift weight between the head/strands and a body joint where a
            # vertex has both (Izzy's hair keeps some on spine3 and the clavicles): fold the
            # smallest strand/head shares into the largest instead, so the body's share stands
            # (and slivers under 2%, which glTFMilo may drop and renormalise)
            for acc in p["inf"]:
                if all(j in jset for j in acc):
                    continue
                while True:
                    mine = sorted((w, j) for j, w in acc.items() if j in jset)
                    if len(mine) < 2 or (len(acc) <= 4 and mine[0][0] >= 0.02):
                        break
                    w, j = mine[0]
                    del acc[j]
                    acc[mine[-1][1]] += w
        self.note(f"hair strands: weights over the strands and the head smoothed across mesh neighbours "
                  f"({hairphys.GH3_SMOOTH_ITERS} passes, {hairphys.SMOOTH_KEEP:.0%} own)")

    # ------------------------------------------------------------ wings and capes (--cloth physics)
    def _fold_target(self, i):
        """The RB3 joint the rigid build folds GH3 bone i into (its first mapped ancestor)."""
        n = self.gsk.parent[i]
        while n >= 0:
            t = self.map.get(self.gsk.keys[n])
            if t:
                return t
            n = self.gsk.parent[n]
        return "bone_pelvis.mesh"

    def find_cloth_chains(self):
        """The accessory bones this character hangs off its body rather than its head (Grim
        Ripper's wings: ACC_01/02 on the collars, each branching into an upper wing arm
        ACC_07>08 / 09>10 and a lower, hanging feather layer ACC_03>04 / 05>06). An accessory
        root on a body bone that has children stays rigid (it folds where the rigid build puts
        it) and each child starts a chain down to its leaf; a root without children is a chain
        of its own. RB3's CharHair pulls each point towards straight on from its parent
        segment, so the chain's own bends would be straightened: a chain of more than two
        bones stays rigid, and a two-bone chain's tip lies straight on (the mesh rests as
        bound). The chains' bones are named gh3cloth_<n>-<k> while the skin is read;
        resample_cloth decides which simulate."""
        weight = Counter()
        for m in self.skin.meshes:
            for b, w in zip(m.bones.reshape(-1), m.weights.reshape(-1)):
                if w > 0:
                    weight[int(b)] += float(w)
        head = next((i for i in range(self.gsk.n) if self.map.get(self.gsk.keys[i]) == HEAD), None)
        acc = {i for i in range(self.gsk.n) if self.is_accessory_bone(i)}

        def anchor(i):
            p = self.gsk.parent[i]
            while p in acc:
                p = self.gsk.parent[p]
            return p

        def on_head(i):
            a = anchor(i)
            t = self.map.get(self.gsk.keys[a]) if a >= 0 else None
            return a == head or (t is not None and (t == HEAD or self.rb3.under_head(t)))
        body = sorted(i for i in acc if not on_head(i))
        kids = defaultdict(list)
        for i in body:
            if self.gsk.parent[i] in acc:
                kids[self.gsk.parent[i]].append(i)
        starts = []
        for root in (i for i in body if self.gsk.parent[i] not in acc):
            starts += kids[root] if kids[root] else [root]
        for s in starts:
            chain, ok = [s], True
            while kids.get(chain[-1]):
                if len(kids[chain[-1]]) > 1:
                    ok = False
                    break
                chain.append(kids[chain[-1]][0])
            label = " > ".join(self.bone_label(i) for i in chain)
            if not ok:
                self.note(f"cloth chain from {self.bone_label(s)} branches; rigid")
                continue
            if not sum(weight[i] for i in chain):
                continue
            n = len(self.cloth_chains) + 1
            temp = [f"gh3cloth_{n}-{k + 1:02d}" for k in range(len(chain))]
            for i, t in zip(chain, temp):
                self.cloth_joint[i] = t
                self.cloth_fold[t] = self._fold_target(i)
            self.cloth_chains.append({"bones": chain, "temp": temp, "anchor": anchor(s), "label": label})
        if not self.cloth_chains:
            self.note("cloth (--cloth physics): no weighted accessory chain on the body; rigid")
            self.cloth = "rigid"
            return
        self.note("cloth chains (--cloth physics): " + "; ".join(
            f"{ch['label']} (on {self.bone_label(ch['anchor'])}, {sum(weight[i] for i in ch['bones']):.1f} weight)"
            for ch in self.cloth_chains))

    def resample_cloth(self, prims):
        """Each body accessory chain as a CharHair strand of its own GH3 joints and weights
        under self.CLOTH_ROOT (spine3), or folded where the rigid build puts it. A strand's weight on
        a vertex the body also holds (10% or more on a bone other than spine3 and the
        clavicles: GH3 hangs part of Grim's robe sleeve on his right lower feathers) stays where
        the rigid build has it, so the sleeve doesn't follow the wing. A strand falling less
        than self.CLOTH_WING_DROP of its length is a wing (stiff), the rest capes (soft). Sets
        self.cloth_chains to [{tag, kind, names, joints, tip_dir, tip, parent}]."""
        import hairphys
        allpos = np.concatenate([np.concatenate(p["pos"]) for p in prims.values()])
        allinf = [acc for p in prims.values() for acc in p["inf"]]
        temps = {t for ch in self.cloth_chains for t in ch["temp"]}
        out, used = [], Counter()
        for ch in self.cloth_chains:
            temp, bones = ch["temp"], ch["bones"]
            pos = [self.gsk.milo_pos(i) for i in bones]
            share = np.array([sum(acc.get(t, 0.0) for t in temp) for acc in allinf])
            sel = np.nonzero(share > 0)[0]
            held = np.array([sum(w for j, w in allinf[v].items() if j not in temps and j not in self.CLOTH_SHARE_OK)
                             / max(sum(allinf[v].values()), 1e-9) >= self.CLOTH_BODY_HELD for v in sel], bool)
            kept = float(share[sel][~held].sum()) if len(sel) else 0.0
            w_tip = np.array([acc.get(temp[-1], 0.0) for acc in allinf])
            w_tip[sel[held]] = 0.0
            if len(bones) > 1:
                # straight on from the last segment, as far as the vertices the strand leads reach
                # along it (Grim's lower feathers hang 9 in past ACC_04, which leads nothing of them)
                d = pos[-1] - pos[-2]
                d = d / np.linalg.norm(d)
                w_all = share.copy()
                w_all[sel[held]] = 0.0
                lead = w_all >= 0.3
                ln = float(np.percentile((allpos[lead] - pos[-1]) @ d, 90)) if lead.sum() >= 3 else 1.0
            else:
                d, ln = hairphys.tip_extent(pos[-1], pos[-1] - self.gsk.milo_pos(ch["anchor"]), allpos, w_tip)
            ln = max(ln, 1.0)
            poly = np.array(pos + [pos[-1] + d * ln])
            length = float(_cum_len(poly))
            drop = float(poly[0][2] - poly[-1][2]) / length
            kind = "cape" if drop >= self.CLOTH_WING_DROP else "wing"
            side = "L" if float(np.mean(poly[:, 0])) < 0 else "R"
            why = None
            if len(bones) > 2:
                why = f"{len(bones)} bones: CharHair would straighten its bends"
            elif kept < self.CLOTH_MIN_WEIGHT:
                why = f"leads only {kept:.1f} of skin weight off the body (the mesh hardly follows it)"
            line = {"label": ch["label"], "kind": kind, "poly": poly, "length": length, "drop": drop,
                    "weight": float(share.sum()), "kept": kept, "held_vertices": int(held.sum()), "why": why}
            self.cloth_lines.append(line)
            # weight on body-held vertices (or the whole chain's) goes where the rigid build puts it
            fold_v = sel if why else sel[held]
            for v in fold_v:
                a = allinf[v]
                for t in temp:
                    if t in a:
                        w = a.pop(t)
                        a[self.cloth_fold[t]] = a.get(self.cloth_fold[t], 0.0) + w
            if why:
                self.note(f"cloth chain {ch['label']} ({kind}, {length:.1f} in): rigid: {why}")
                continue
            used[kind, side] += 1
            tag = f"{kind}_{side}" + (str(used[kind, side]) if used[kind, side] > 1 else "")
            names = [f"{CLOTH_PREFIX}{tag}-{k + 1:02d}" for k in range(len(bones))]
            for v in sel[~held]:
                a = allinf[v]
                for t, n in zip(temp, names):
                    if t in a:
                        a[n] = a.get(n, 0.0) + a.pop(t)
            line["names"] = names
            out.append({"tag": tag, "kind": kind, "names": names, "joints": pos, "tip_dir": d, "tip": ln,
                        "parent": self.CLOTH_ROOT, "poly": poly})
            self.note(f"cloth chain {ch['label']}: {kind} {tag}, {len(bones)} joints, {length:.1f} in "
                      f"(drop {drop:.2f}, tip {ln:.1f} in past the last joint), on {self.CLOTH_ROOT}; "
                      f"{len(sel) - int(held.sum())} vertices, {kept:.1f} of {float(share.sum()):.1f} weight on the "
                      f"strand ({int(held.sum())} body-held vertices keep the rigid build's weights)")
        self.cloth_chains = out
        if not out:
            self.note("cloth (--cloth physics): no chain simulates; rigid")
            self.cloth = "rigid"

    def hair_worlds(self):
        """Bind worlds of the hair and cloth joints (Y along the strand as CharHair simulates
        it: hairphys.chain_frames) and each strand's length past its last joint."""
        import hairphys
        out, tips = {}, {}
        for ch in self.hair_chains + self.cloth_chains:
            for n, m in zip(ch["names"], hairphys.chain_frames(ch["joints"], ch["tip_dir"])):
                out[n] = m
            tips[ch["names"][-1]] = ch["tip"]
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
        if i in self.cloth_joint:
            return self.cloth_joint[i]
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
                accw = 0.0
                for k in range(4):
                    w = m.weights[v, k]
                    if w <= 0:
                        continue
                    b = int(m.bones[v, k])
                    if b in face_bones:
                        fw += w
                    if self.cloth == "physics" and self.is_accessory_bone(b):
                        accw += float(w)
                    acc[self.resolve(b, stats)] += float(w)
                if accw >= 0.1:
                    # wing/cape vertices: not the body the collides are fitted to
                    self.acc_vertices.add(id(acc))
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
        if m is not None and m.template in TEMPLATE_HAIR_SET:
            kind = "_hair"
        elif self.skin_like.get(checksum):
            kind = "_skin"
        return f"{self.PREFIX}_{self.outfit}_m{index:02d}{kind}"

    def light_entry(self, name, m, has_spec, gloss=1.0):
        """matlight's entry from the GH3 material's pixel-shader constants (the registers of
        GH3's compiled shaders in FXFILES/MaterialLibrary.bin, by their constant tables). The
        character templates (TEMPLATE_NDS) share one layout: [1] m_psPass0MaterialColor, which the
        shader multiplies into the diffuse texture (rgb and alpha; GH3_FORMAT_NOTES.md, "Base
        colours"), [7] m_psSpecularPower, [8] m_psPass0SpecularColor (times the map). The hair
        template's: [1] m_psDiffuseColor (the same multiply), [2] m_psRColor and [4] m_psTRTColor,
        the broad and tight highlight colours ([3] and [5] their widths, 90 and 100, written for
        GH3's own model; the tight one goes in RB3's specular at RB3's hair power, the broad one
        in its specular2; [7] m_psMapInfluence is the normal map's strength)."""
        ps = m.ps if m is not None and m.template in TEMPLATE_NDS else None
        env = m is not None and m.template in TEMPLATE_ENV
        if ps is None:
            return matlight.entry(name, has_spec, environ=env)
        color = [*ps[1][:3], 1.0] if len(ps) > 1 else None
        if m.template in TEMPLATE_HAIR_SET and len(ps) > 4:
            return matlight.entry(name, has_spec, specular=[*ps[4][:3], matlight.RB3_HAIR_SPECULAR[3]],
                                  specular2=[*ps[2][:3], matlight.RB3_HAIR_SPECULAR2[3]], color=color)
        if len(ps) > 8:
            return matlight.entry(name, has_spec, specular=[*ps[8][:3], ps[7][0]], color=color, gloss=gloss,
                                  environ=env)
        return matlight.entry(name, has_spec, color=color, environ=env)

    def export(self, out_glb):
        prims = self.build()
        if self.hair == "physics":
            self.resample_hair(prims)
        if self.cloth == "physics":
            self.resample_cloth(prims)
        out_dir = os.path.dirname(os.path.abspath(out_glb))
        os.makedirs(out_dir, exist_ok=True)
        stem = f"{self.PREFIX}_{self.outfit}"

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
                names = ch["names"]
                joints.update(names)
                for k, n in enumerate(names):
                    hair_parent[n] = names[k - 1] if k else HAIR_ROOT
        if self.cloth == "physics":
            # wings and capes hang off their body bone (spine3) as RB3's capes do
            for ch in self.cloth_chains:
                names = ch["names"]
                joints.update(names)
                for k, n in enumerate(names):
                    hair_parent[n] = names[k - 1] if k else ch["parent"]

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
            hw, hair_tips = self.hair_worlds()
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
            if self.hair_chains:
                first, phys = self.hair_chains[0]["names"][0], hairphys.PHYSICS
            else:
                first, phys = self.cloth_chains[0]["names"][0], self.CLOTH_PHYSICS[self.cloth_chains[0]["kind"]]
            nodes[jindex[first]]["extras"] = {f"milo_hair_{k}": v for k, v in phys.items()
                                              if k in ("stiffness", "torsion", "inertia", "gravity",
                                                       "friction", "weight")}
        ibm = np.stack([clean_affine(np.linalg.inv(jworld[j])) for j in joints]).astype(np.float32)
        ibm_acc = g.accessor(ibm.reshape(len(joints), 16), "MAT4", 5126)
        roots = [jindex[j] for j in joints if not jparent[j]]
        skin = {"name": f"{stem}_skin", "joints": list(range(len(joints))),
                "inverseBindMatrices": ibm_acc, "skeleton": roots[0]}

        img_index, textures, images, materials, mat_index = {}, [], [], [], {}
        self.light = {}     # Mat name -> matlight's entry: <stem>.light.json beside the glb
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
            has_spec, gloss = False, 1.0
            if spec_c:
                st, sp = decoded(spec_c)
                if sp is not None:
                    # the specular map (alpha: RB3's gloss, its power's multiplier), for glTFMilo
                    sp = matlight.spec_map_image(sp)
                    gm["extensions"] = matlight.specular_extension(add_image(f"{spec_c:08x}_spec", sp))
                    has_spec, gloss = True, matlight.gloss_of(sp)
            self.light[name + ".mat"] = self.light_entry(name, m, has_spec, gloss)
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
            short = materials[mi]["name"][len(f"{self.PREFIX}_{self.outfit}_"):]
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
            "asset": {"version": "2.0", "generator": f"band3 tools/{self.PREFIX}/{self.PREFIX}gltf.py"},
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
        if any("extensions" in gm for gm in materials):
            gltf["extensionsUsed"] = ["KHR_materials_specular"]
        g.write(out_glb, gltf)
        self.note(f"joints {len(joints)}; wrote {out_glb}")
        self.light_spec = matlight.write(os.path.splitext(out_glb)[0] + matlight.EXT, self.light)
        if hair_parent:
            self.write_hair_spec(out_glb, prims, jworld, mat_names, hair_tips)
        return out_glb

    def cloth_hookup(self, ch, low):
        """A cloth strand's CharCollide flags: the back and its side's shoulder; a strand reaching
        down to the legs (`low`) the hips and thighs too."""
        import hairphys
        side = hairphys.F_LEFT if ch["tag"].split("_")[1].startswith("L") else hairphys.F_RIGHT
        hook = hairphys.F_BACK | side
        if low:
            hook |= hairphys.F_LEGS
        return hook

    def write_hair_spec(self, out_glb, prims, jworld, mat_names, tips):
        """<stem>.hair.json for hairphys.patch: the strands and RB3's collides fitted to this
        body (the bind's vertices, hair meshes left out, each led by its heaviest joint)."""
        import hairphys
        pts, dom = [], []
        strand = {n for ch in self.hair_chains + self.cloth_chains for n in ch["names"]}
        for c, p in prims.items():
            # hair meshes (by template, or led in good part by the strands: Izzy's hair uses a
            # skin template) aren't the body the collides stand for
            on_strand = np.mean([any(j in strand for j in acc) for acc in p["inf"]]) if p["inf"] else 0.0
            if "_hair" in mat_names[c] or on_strand > 0.2:
                continue
            keep = np.array([id(acc) not in self.acc_vertices for acc in p["inf"]], bool)
            if not keep.any():
                continue
            pts.append(np.concatenate(p["pos"])[keep])
            dom += [max(acc.items(), key=lambda kv: kv[1])[0] if acc else ""
                    for acc, k in zip(p["inf"], keep) if k]
        pts = np.concatenate(pts)
        gender = self.rb3.gender or "male"
        templates = hairphys.rb3_templates(gender)
        pelvis_z = float(jworld["bone_pelvis.mesh"][3, 2])
        low = [ch for ch in self.cloth_chains if float(ch["poly"][:, 2].min()) < pelvis_z + self.CLOTH_LEGS_WITHIN]
        if low:
            templates += hairphys.rb3_leg_templates(gender)
        collides = hairphys.fit_collides(templates, self.rb3.world, self.rb3.ancestors, jworld, pts, dom,
                                         self.rb3.ancestors, self.note)
        if self.cloth_chains:
            # several CharHairs (band3-hair-2): the hair (if any) in glTFMilo's hair.hair, then
            # one per cloth kind with its own physics
            objects = []
            if self.hair_chains:
                hs = []
                for ch in self.hair_chains:
                    kind = hairphys.strand_kind([jworld[n][3, :3] for n in ch["names"]], jworld[HEAD])
                    r, o = hairphys.POINT_RADIUS[kind.split("_")[0]]
                    hs.append({"joints": ch["names"], "parent": HAIR_ROOT, "kind": kind,
                               "hookup": hairphys.HOOKUP[kind], "radius": r, "outer": o})
                objects.append({"name": "hair.hair", "physics": dict(hairphys.PHYSICS), "strands": hs})
            for kind, oname in (("wing", "wings.hair"), ("cape", "cape.hair")):
                st = []
                for ch in self.cloth_chains:
                    if ch["kind"] != kind:
                        continue
                    hook = self.cloth_hookup(ch, any(ch is c for c in low))
                    r, o = self.CLOTH_RADIUS[kind]
                    st.append({"joints": ch["names"], "parent": ch["parent"], "kind": f"cloth_{kind}",
                               "hookup": hook, "radius": r, "outer": o})
                if st:
                    objects.append({"name": oname, "physics": dict(self.CLOTH_PHYSICS[kind]), "strands": st})
            spec = hairphys.build_spec_objects(objects, jworld, tips, jworld[HEAD], collides, note=self.note)
            spec["cloth_lines"] = [{k: (v.tolist() if isinstance(v, np.ndarray) else v) for k, v in ln.items()}
                                   for ln in self.cloth_lines]
        else:
            chains = [ch["names"] for ch in self.hair_chains]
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
                    help="rigid (default here; tools/gh3/dropin.py defaults to physics): hair strand "
                         "bones folded into the head; physics: GH3's hanging hair chains re-rooted where "
                         "they come down past the eyes, as RB3's strands hang, as bone_hair_* chains for "
                         "glTFMilo's CharHair (the part above rigid on the head), with <out>.hair.json for "
                         "tools/gh2/hairphys.py patch (RB3's long-hair physics and collides)")
    ap.add_argument("--cloth", choices=("rigid", "physics"), default="rigid",
                    help="rigid (default here; tools/gh3/dropin.py simulates gh3gltf.CLOTH_DEFAULT's outfits): "
                         "accessory chains on the body folded into their parents; physics: each simulated as a "
                         "CharHair strand of its own GH3 joints under spine3 (Grim Ripper's wings stiff, his "
                         "hanging feather layer soft), RB3's back, arm and leg collides fitted to the body")
    a = ap.parse_args()
    if a.gender is None:
        import gh3_meta
        a.gender = gh3_meta.gender(os.path.basename(a.source).split(".")[0])
    rb3 = Skeleton(a.rb3_skeleton, None if a.gender == "skeleton" else a.gender)
    gpak = os.path.join(a.extract, "DATA", "COMPRESSED", "ZONES", "global.pak.xen")
    ex = Exporter(find_pak(a.source, a.extract), rb3, gpak, a.bind, a.alpha, a.skeleton_name,
                  gh3skel.load_names(a.names), face_fit=a.face_fit, eye_weight=a.eye_weight,
                  hand_fit=not a.no_hand_fit, lip_damp=a.lip_damp, reweight=a.reweight, hair=a.hair,
                  cloth=a.cloth)
    ex.export(a.out)
    rep = os.path.splitext(a.out)[0] + ".report.txt"
    with open(rep, "w", encoding="utf-8") as f:
        f.write("\n".join(ex.log) + "\n")
    print("\n".join(ex.log))


if __name__ == "__main__":
    main()

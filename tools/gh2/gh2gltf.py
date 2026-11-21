"""Export a Guitar Hero II (Xbox 360) character milo as a skinned .glb for glTFMilo.

usage: gh2gltf.py <outfit dir name | path to <dir>.milo_xbox> <out.glb> [--bind gh2|rb3|retarget]
                  [--reweight PRESET|RULES.json]
                  [--extract <x_gh2 dir>] [--skeleton <RB3 skeleton.milo_xbox>]
                  [--alpha mask|blend] [--lod 0|1]

What it writes:
- One glTF node per GH2 mesh family and material (e.g. `gltf_metal1_body_skin`; glTFMilo
  names the Mesh after the node and adds no `gltf_` itself), material names unique per
  character (`gh2_<dir>_...`, since glTFMilo names Mats and Texs after them), no node or
  material extras (glTFMilo reads any as a full set: missing fields hide meshes or zero
  material settings). Vertices in Milo's own space (Z up, ~inch units, character facing +Y;
  `--type character` in glTFMilo does no coordinate conversion). Mesh nodes sit at the scene
  root with an identity
  transform, so the bone transforms glTFMilo derives are plain inverse(joint world).
- Joint nodes named exactly like RB3's bones (`bone_pelvis.mesh`, ...), parented along
  RB3's skeleton, one skin shared by all meshes, correct inverseBindMatrices.
- PNG textures embedded in the glb and also written beside it; the specular maps (at most
  512 a side) as KHR_materials_specular colour textures, which glTFMilo writes as RB3 specular
  maps.
- <out>.light.json: each Mat's specular colour and power (GH2's own power; glTF can't carry
  it), rim and hair sheen, for matlight.patch after glTFMilo (matlight.py).
- <out>.report.txt: meshes exported/skipped, bone remaps, influence stats.

Bind modes:
  gh2  joints at GH2's own rest pose (the mesh conforms to RB3's proportions in game).
       Face bones (every RB3 descendant of bone_head) are placed at RB3's head-relative
       offset carried along with GH2's head, so the face moves rigidly with the head at
       rest instead of being pulled toward RB3's smaller face rig.
  rb3  joints at RB3's rest pose (the mesh keeps GH2's shape, bends at RB3's pivots).
  retarget  the mesh deformed into RB3's rest pose (linear blend skinning from the gh2 bind's
       joints to RB3's rest), the clavicle, upper arm, forearm, thigh and shin scaled along
       their bones to RB3's lengths, then bound at RB3's rest: as gh3gltf.py's.

--reweight PRESET|RULES.json moves weights before the bind (reweight.py: sleeves onto the
arms, hair onto the head, wings onto the upper back).

GH2-only bones: lips/lids map to RB3's face bones, hair/bangs fold into bone_head, guitar
and prop bones are dropped (their weight goes to the nearest kept ancestor, reported).
"""
import argparse
import json
import os
import re
import struct
import sys
from collections import Counter, defaultdict

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import matlight  # noqa: E402
import milo  # noqa: E402
import xtex  # noqa: E402

DEFAULT_EXTRACT = r"C:\Users\Virtual\Desktop\rb-imports\extract\x_gh2"
DEFAULT_SKELETON = r"C:\Users\Virtual\Desktop\rb-imports\extract\x_rb3\char\main\gen\skeleton.milo_xbox"

FACE_MAP = {
    "bone_upperlip-center.mesh": "bone_liptop_mid.mesh",
    "bone_upperlip-L1.mesh": "bone_liptop_left.mesh",
    "bone_upperlip-R1.mesh": "bone_liptop_right.mesh",
    "bone_lowerlip-center.mesh": "bone_lowlip_mid.mesh",
    "bone_lowerlip-L1.mesh": "bone_lowlip_left.mesh",
    "bone_lowerlip-R1.mesh": "bone_lowlip_right.mesh",
    "bone_lip-L-corner.mesh": "bone_L-lipcorner.mesh",
    "bone_lip-R-corner.mesh": "bone_R-lipcorner.mesh",
    # RB3's lid has a -blink child at the lid surface (where GH2's upperlid sits); the
    # child gets both the eye-follow (bone_X-lid) and the blink motion.
    "bone_L-upperlid.mesh": "bone_L-lid-blink.mesh",
    "bone_R-upperlid.mesh": "bone_R-lid-blink.mesh",
    # Extra face bones some outfits have (goth2, alterna1, deathmetal1, classic).
    "bone_L-lowerlid.mesh": "bone_L-eyelid-low-blink.mesh",
    "bone_R-lowerlid.mesh": "bone_R-eyelid-low-blink.mesh",
    "bone_upperlip-L2.mesh": "bone_liptop_left.mesh",
    "bone_upperlip-R2.mesh": "bone_liptop_right.mesh",
    "bone_upperlip-L3.mesh": "bone_L-lipcorner.mesh",
    "bone_upperlip-R3.mesh": "bone_R-lipcorner.mesh",
    "bone_lowerlip-L2.mesh": "bone_lowlip_left.mesh",
    "bone_lowerlip-R2.mesh": "bone_lowlip_right.mesh",
    "bone_lowerlip-L3.mesh": "bone_L-lipcorner.mesh",
    "bone_lowerlip-R3.mesh": "bone_R-lipcorner.mesh",
    "bone_tongue01.mesh": "bone_tongue1.mesh",
    "bone_tongue02.mesh": "bone_tongue2.mesh",
    "bone_tongue03.mesh": "bone_tongue3.mesh",
}
HAIR_BONES = {"bone_hair01.mesh", "bone_hair02.mesh", "bone_hair03.mesh",
              "bone_bangL.mesh", "bone_bangR.mesh"}
PROP_BONES = {"bone_fret.mesh", "bone_strum.mesh", "bone_fret_hand.mesh",
              "bone_strum_hand.mesh", "bone_pos_guitar.mesh", "bone_door.mesh"}
BLEND_SRC_ALPHA = 3


def find_milo(arg, extract):
    if os.path.isfile(arg):
        return arg
    return os.path.join(extract, "char", arg, "ng", "gen", f"{arg}.milo_xbox")


class Skeleton:
    """RB3's skeleton rest pose (world matrices) and parent links.

    With a gender, the rest is the one the game gives a character of that gender, not
    skeleton.milo's: BandCharacter::SetDeformation poses the gender's deform clip (bone
    lengths: a female's thighs 5.3 in longer, upper arms set 2.8 in nearer the neck, other
    finger and hand offsets) and the face servo puts the face joints at the gender's viseme
    Base (a female's 1-1.8 in off skeleton.milo's), and the head shape sets the eyes' and
    lids' pivots (bone_X-eye-base, -lid-blink, -eyelid-low-blink: the male's 0.49 in forward
    of skeleton.milo's, the female's 0.9 in lower), the gender's neutral shape, as band3 gives
    a headless character. Computed by tools/ghcheck/rig.py (which reads deform.milo,
    viseme_<gender>.milo and head_<gender>_clips.milo beside the skeleton's char/main)."""

    def __init__(self, path, gender=None):
        d = milo.MiloDir(path)
        self.world, self.parent = {}, {}
        self.gender = gender
        for n in d.names("Trans"):
            o = d.get(n)
            self.world[n] = o["world"]
            self.parent[n] = o["parent"]
        if gender:
            sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ghcheck"))
            import rig as ghcheck_rig
            gw = ghcheck_rig.Rig(path).game_rest_worlds(gender)
            for n in self.world:
                if n in gw:
                    self.world[n] = gw[n]

    def ancestors(self, n):
        out = []
        p = self.parent.get(n)
        while p in self.world:
            out.append(p)
            p = self.parent.get(p)
        return out

    def under_head(self, n):
        return "bone_head.mesh" in self.ancestors(n)


def character_objects(d, log=None):
    """Trans and Mesh objects of a character milo, with world matrices made relative to
    the character root. Some outfits were saved with the root dir moved/turned (punk1 turned
    ~66 deg, goth2 shifted ~10 units, classic turned 90 deg and shifted ~100 units); its
    transform is baked into every stored world matrix. The root's world is recovered from
    the pelvis (world = local @ root world) and divided out.

    Stored Mesh world matrices are stale in some of those files (punk1, goth2, classic,
    slightly rock2), so a skinned mesh's world is rebuilt from its own bone offsets
    (offset = mesh world @ inverse(bone world) at bind, which agree to 1e-5 in every
    outfit), and a rigid mesh's from its local matrix and its parent's world."""
    objs = {}
    for cls in ("Trans", "Mesh"):
        for n in d.names(cls):
            objs[n] = dict(d.get(n))
    pelvis = objs.get("bone_pelvis.mesh")
    root = np.eye(4)
    if pelvis and pelvis["parent"] not in objs:
        root = np.linalg.inv(pelvis["local"]) @ pelvis["world"]
    fixed = {}

    def mesh_world(n, depth=0):
        if n not in objs or depth > 64:
            return root
        o = objs[n]
        if o["class"] == "Trans":
            return o["world"]
        if n not in fixed:
            bones = [(b, off) for b, off in o["bones"] if b in objs]
            if bones:
                b, off = bones[0]
                fixed[n] = off @ objs[b]["world"]
            else:
                fixed[n] = o["local"] @ mesh_world(o["parent"], depth + 1)
        return fixed[n]

    for n, o in objs.items():
        if o["class"] == "Mesh":
            mesh_world(n)
    for n, w in fixed.items():
        objs[n]["world"] = w
    if pelvis and pelvis["parent"] not in objs:
        if not np.allclose(root, np.eye(4), atol=1e-3):
            inv = np.linalg.inv(root)
            for o in objs.values():
                o["world"] = o["world"] @ inv
            if log is not None:
                ang = np.degrees(np.arctan2(root[0, 1], root[0, 0]))
                log.append(f"root dir transform removed: turn {ang:.1f} deg about Z, "
                           f"offset {np.round(root[3, :3], 2).tolist()}")
    return objs


def orthonormal(m):
    """Remove any scale/shear from a row-vector world matrix's 3x3 (polar decomposition)."""
    u, _, vt = np.linalg.svd(m[:3, :3])
    r = u @ vt
    if np.linalg.det(r) < 0:
        u[:, -1] *= -1
        r = u @ vt
    out = m.copy()
    out[:3, :3] = r
    return out


class Exporter:
    def __init__(self, milo_path, skel, bind="gh2", alpha="mask", lod=0, log=None, face="rb3",
                 lip_damp=0.5, hand_fit=True, reweight=None):
        self.path = milo_path
        self.reweight = reweight
        self.light_spec = None      # matlight's sidecar written beside the glb
        self.d = milo.MiloDir(milo_path)
        self.skel = skel
        self.bind = bind
        self.alpha = alpha
        self.lod = lod
        self.face = face
        self.lip_damp = lip_damp
        self.hand_fit = hand_fit
        self.head_shift = np.zeros(3)
        self.face_twins = {}
        self.log = log if log is not None else []
        self.dirname = self.d.dir_name or os.path.basename(milo_path).split(".")[0]
        # The outfit's folder name (metal1, punk1): material names use it, as the milo's own
        # dir name can be shared (punk1 and punk2 are both "punk").
        self.outfit = os.path.basename(milo_path).split(".")[0]
        self.objs = character_objects(self.d, self.log)

    def note(self, s):
        self.log.append(s)

    # ------------------------------------------------------------ mesh selection
    def select_meshes(self):
        groups = self.d.names("Group")
        want = [g for g in groups if re.search(rf"lod{self.lod}\b", g)]
        meshes = self.d.names("Mesh")
        if want:
            members = []
            for g in want:
                members += [m for m in self.d.group_members(g) if m in meshes]
            self.note(f"LOD group(s) {want}: {len(members)} meshes")
        else:
            members = [m for m in meshes if "shadow" not in m and "_LOD" not in m]
            self.note(f"no lod{self.lod} group; using {len(members)} non-shadow, non-_LOD meshes")
        out = []
        for m in dict.fromkeys(members):
            o = self.objs[m]
            if not o["showing"]:
                self.note(f"skip hidden mesh {m}")
                continue
            if not len(o["faces"]):
                self.note(f"skip empty mesh {m}")
                continue
            mat = self.d.types.get(o["mat"]) and self.d.get(o["mat"])
            if not o["mat"] or (mat and "shadow" in o["mat"]):
                self.note(f"skip mesh {m} (material {o['mat']!r})")
                continue
            out.append(m)
        skipped = sorted(set(meshes) - set(out))
        self.note(f"meshes exported {len(out)}, not exported {len(skipped)}: " + " ".join(skipped))
        return out

    # ------------------------------------------------------------ bones
    def bone_target(self, gh2_bone):
        """Map a GH2 bone to an exported RB3 joint name, or None when it must fold upward."""
        if gh2_bone in FACE_MAP:
            return FACE_MAP[gh2_bone]
        if gh2_bone in HAIR_BONES:
            return "bone_head.mesh"
        if gh2_bone in PROP_BONES:
            return None
        if gh2_bone in self.skel.world and gh2_bone.startswith("bone_"):
            return gh2_bone
        return None

    def resolve(self, gh2_bone, stats):
        """Follow GH2's parent chain until a bone maps to an RB3 joint."""
        n, first = gh2_bone, True
        while n:
            t = self.bone_target(n)
            if t:
                if not first:
                    stats[f"{gh2_bone} -> {t} (folded to ancestor)"] += 1
                elif t != n:
                    stats[f"{gh2_bone} -> {t}"] += 1
                return t
            first = False
            o = self.objs.get(n)
            n = o["parent"] if o else None
        stats[f"{gh2_bone} -> bone_pelvis.mesh (no mapped ancestor)"] += 1
        return "bone_pelvis.mesh"

    def rigid_bone(self, mesh):
        n = self.objs[mesh]["parent"]
        while n and n in self.objs and not n.startswith("bone_"):
            n = self.objs[n]["parent"]
        return n if n in self.objs else None

    def prepare_face(self):
        """face_twins: RB3 face joint -> mean position of the GH2 bones mapped onto it. With
        face "fit", head_shift moves the head joint (and with it every face joint at RB3's
        offsets) so RB3's face joints land on GH2's on average (least squares)."""
        twins = defaultdict(list)
        for n, o in self.objs.items():
            if not n.startswith("bone_") or o["class"] != "Trans":
                continue
            t = self.bone_target(n)
            if t and self.skel.under_head(t):
                twins[t].append(o["world"][3, :3])
        self.face_twins = {}
        self.head_shift = np.zeros(3)
        twins = {t: np.mean(ps, axis=0) for t, ps in twins.items()}
        diffs = {t: p - self.joint_world(t)[3, :3] for t, p in twins.items()}
        self.face_twins = twins
        if self.face == "fit" and diffs and "bone_head.mesh" in self.objs:
            self.head_shift = np.mean(list(diffs.values()), axis=0)
            res = {t: np.linalg.norm(d - self.head_shift) for t, d in diffs.items()}
            self.note(f"face fit: head joint bound {np.round(self.head_shift, 2).tolist()} in off GH2's; "
                      f"face joints then {min(res.values()):.2f}-{max(res.values()):.2f} in from their GH2 twins "
                      f"(before: {min(np.linalg.norm(d) for d in diffs.values()):.2f}-"
                      f"{max(np.linalg.norm(d) for d in diffs.values()):.2f})")
        elif self.face == "gh2":
            self.note("face: RB3 face joints bound at their GH2 twins' positions: " +
                      ", ".join(f"{t[5:-5]} {np.linalg.norm(d):.2f} in from RB3's offset"
                                for t, d in sorted(diffs.items())))

    LIP_PARENT = {"bone_liptop_left.mesh": "bone_head.mesh", "bone_liptop_mid.mesh": "bone_head.mesh",
                  "bone_liptop_right.mesh": "bone_head.mesh", "bone_L-lipcorner.mesh": "bone_head.mesh",
                  "bone_R-lipcorner.mesh": "bone_head.mesh", "bone_lowlip_left.mesh": "bone_jaw.mesh",
                  "bone_lowlip_mid.mesh": "bone_jaw.mesh", "bone_lowlip_right.mesh": "bone_jaw.mesh"}

    def damp_lips(self, acc, stats):
        """Move lip_damp of each lip joint's weight to its RB3 parent (head or jaw)."""
        for j, p in self.LIP_PARENT.items():
            if j in acc and acc[j] > 0:
                moved = acc[j] * self.lip_damp
                acc[j] -= moved
                acc[p] = acc.get(p, 0.0) + moved
                stats[f"lip damp: {self.lip_damp:.2f} of {j} moved to {p}"] += 1
        return acc

    def joint_world(self, joint):
        """Bind world matrix for an exported joint (row-vector convention)."""
        rb3 = self.skel.world[joint]
        if self.bind == "rb3":
            return orthonormal(rb3)
        gh2_name = joint if joint in self.objs else None
        if joint == "bone_head.mesh" and gh2_name:
            out = orthonormal(self.objs[joint]["world"])
            out[3, :3] += self.head_shift
            return out
        if self.skel.under_head(joint) and "bone_head.mesh" in self.objs:
            rel = rb3 @ np.linalg.inv(self.skel.world["bone_head.mesh"])
            out = orthonormal(rel @ self.joint_world("bone_head.mesh"))
            if self.face == "gh2" and joint in self.face_twins:
                out[3, :3] = self.face_twins[joint]
            return out
        if gh2_name:
            return orthonormal(self.objs[gh2_name]["world"])
        # RB3 joint GH2 lacks (only reachable via FACE_MAP, handled above); carry along
        # the nearest exported ancestor that GH2 has.
        for a in self.skel.ancestors(joint):
            if a in self.objs:
                rel = rb3 @ np.linalg.inv(self.skel.world[a])
                return orthonormal(rel @ self.objs[a]["world"])
        return orthonormal(rb3)

    # ------------------------------------------------------------ textures
    def texture(self, tex_name, cache):
        if not tex_name:
            return None
        if tex_name in cache:
            return cache[tex_name]
        img = None
        if self.d.types.get(tex_name) == "Tex":
            t = self.d.get(tex_name)
            if t.get("bitmap"):
                img = xtex.decode_tex(t)
            elif t.get("external"):
                img = self._external_texture(t["external"])
        if img is None:
            self.note(f"texture {tex_name!r} not found in the milo")
        cache[tex_name] = img
        return img

    def _external_texture(self, ext):
        base = os.path.splitext(os.path.basename(ext))[0]
        p = os.path.join(os.path.dirname(self.path), "..", "textures", "gen", base + ".bmp_xbox")
        if not os.path.isfile(p):
            return None
        with open(p, "rb") as f:
            r = milo.Reader(f.read(), self.d.e)
        b = milo.read_bitmap(r)
        return xtex.decode(b["levels"][0], b["width"], b["height"], b["encoding"])

    # ------------------------------------------------------------ build
    def build(self):
        meshes = self.select_meshes()
        stats = Counter()
        prims = defaultdict(lambda: {"pos": [], "nrm": [], "uv": [], "inf": [], "idx": [], "n": 0})
        weighted_props = Counter()
        for m in meshes:
            o = self.objs[m]
            fam = re.sub(r"(\.\d+)?\.mesh$", "", m)
            W = o["world"]
            pos = np.c_[o["pos"], np.ones(len(o["pos"]))] @ W
            nrm = o["normal"] @ W[:3, :3]
            ln = np.linalg.norm(nrm, axis=1)
            if (ln < 1e-6).any():  # a few GH2 vertices (classic) have zero normals
                f = o["faces"]
                fn = np.cross(pos[f[:, 1], :3] - pos[f[:, 0], :3], pos[f[:, 2], :3] - pos[f[:, 0], :3])
                acc = np.zeros((len(pos), 3))
                for k in range(3):
                    np.add.at(acc, f[:, k], fn)
                acc[np.linalg.norm(acc, axis=1) < 1e-12] = (0.0, 0.0, 1.0)
                nrm[ln < 1e-6] = acc[ln < 1e-6]
                self.note(f"{m}: {int((ln < 1e-6).sum())} zero normals replaced by face normals")
            nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
            infl = []
            if o["bones"]:
                names = [b for b, _ in o["bones"]]
                for w in o["weights"]:
                    acc = defaultdict(float)
                    for k in range(4):
                        if w[k] <= 0:
                            continue
                        if not names[k]:
                            stats["weight on empty bone slot (ignored)"] += 1
                            continue
                        if names[k] in PROP_BONES:
                            weighted_props[names[k]] += 1
                        acc[self.resolve(names[k], stats)] += float(w[k])
                    infl.append(acc)
            else:
                rb = self.rigid_bone(m)
                tgt = self.resolve(rb, stats) if rb else "bone_pelvis.mesh"
                stats[f"rigid mesh {m} -> {tgt}"] += 1
                infl = [{tgt: 1.0} for _ in range(len(pos))]
            p = prims[(fam, o["mat"])]
            p["idx"].append(o["faces"] + p["n"])
            p["pos"].append(pos[:, :3])
            p["nrm"].append(nrm)
            p["uv"].append(o["uv"])
            if self.lip_damp > 0:
                infl = [self.damp_lips(acc, stats) for acc in infl]
            p["inf"] += infl
            p["n"] += len(pos)
        for k, v in weighted_props.items():
            self.note(f"WARNING: {v} vertex influences on prop bone {k} (folded to parent)")
        self.stats = stats
        return prims

    def export(self, out_glb):
        prims = self.build()
        out_dir = os.path.dirname(os.path.abspath(out_glb))
        os.makedirs(out_dir, exist_ok=True)
        stem = self.dirname  # PNGs are shared by the gh2 and rb3 bind glbs

        # joints: every RB3-named GH2 bone, plus targets actually used
        used = set()
        for p in prims.values():
            for acc in p["inf"]:
                used.update(acc)
        joints = set(used)
        for n in self.objs:
            if n.startswith("bone_") and self.bone_target(n) == n:
                joints.add(n)
        # order parents before children along RB3's hierarchy
        depth = {j: len(self.skel.ancestors(j)) for j in joints}
        joints = sorted(joints, key=lambda j: (depth[j], j))
        jindex = {j: i for i, j in enumerate(joints)}
        jparent = {}
        for j in joints:
            jparent[j] = next((a for a in self.skel.ancestors(j) if a in jindex), None)
        self.prepare_face()
        jworld = {j: self.joint_world(j) for j in joints}
        if self.hand_fit and self.bind in ("gh2", "retarget"):
            hxf, htarget = hand_fit_transforms(self.skel, joints, jworld, self.note)
            if hxf:
                deform_prims(prims, hxf)
                jworld.update(htarget)
        if self.reweight:
            import reweight
            reweight.apply(prims, jworld, reweight.load(self.reweight),
                           {k: k[0] for k in prims}, self.note)
        if self.bind == "retarget":
            deform_prims(prims, retarget_transforms(self.skel, joints, jworld, self.note))
            jworld = {j: orthonormal(self.skel.world[j]) for j in joints}

        g = GlbWriter()
        nodes = []
        for j in joints:
            pw = jworld[jparent[j]] if jparent[j] else np.eye(4)
            local = jworld[j] @ np.linalg.inv(pw)
            nodes.append({"name": j, "matrix": mat_list(local)})
        for j in joints:
            if jparent[j]:
                nodes[jindex[jparent[j]]].setdefault("children", []).append(jindex[j])
        ibm = np.stack([clean_affine(np.linalg.inv(jworld[j])) for j in joints]).astype(np.float32)
        ibm_acc = g.accessor(ibm.reshape(len(joints), 16), "MAT4", 5126)
        roots = [jindex[j] for j in joints if not jparent[j]]
        skin = {"name": f"{self.dirname}_skin", "joints": list(range(len(joints))),
                "inverseBindMatrices": ibm_acc, "skeleton": roots[0]}

        # materials / textures
        tex_cache, img_index, materials, mat_index = {}, {}, [], {}
        textures, images = [], []
        light = {}      # Mat name -> matlight's entry: <stem>.light.json beside the glb

        def add_image(key, arr):
            if key in img_index:
                return img_index[key]
            from PIL import Image
            png_path = os.path.join(out_dir, f"{stem}_{key}.png")
            mode = "RGBA" if arr.shape[2] == 4 else "RGB"
            Image.fromarray(arr, mode).save(png_path)
            with open(png_path, "rb") as f:
                bv = g.view(f.read())
            images.append({"name": key, "bufferView": bv, "mimeType": "image/png"})
            textures.append({"source": len(images) - 1, "sampler": 0})
            img_index[key] = len(textures) - 1
            return img_index[key]

        def tex_key(name):
            return re.sub(r"[^A-Za-z0-9_\-]+", "", name.replace(".tex", "")) or "tex"

        def material(mat_name):
            if mat_name in mat_index:
                return mat_index[mat_name]
            m = self.d.get(mat_name) if self.d.types.get(mat_name) == "Mat" else None
            base = re.sub(r"[^A-Za-z0-9_\-]+", "_", mat_name.replace(".mat", "")).lower()
            name = material_name(self.outfit, base)
            gm = {"name": name, "pbrMetallicRoughness": {"metallicFactor": 0.0, "roughnessFactor": 1.0}}
            if m is None:
                self.note(f"material {mat_name!r} missing; grey")
                m = {"color": (0.5, 0.5, 0.5, 1.0), "diffuse": "", "normal_map": "", "blend": 1,
                     "alpha_cut": False, "cull": True, "specular_map": ""}
            color = np.array(m["color"][:3])
            diff = self.texture(m["diffuse"], tex_cache)
            transparent = m["blend"] == BLEND_SRC_ALPHA or m["alpha_cut"]
            if diff is None:
                c = np.clip(np.round(color * 255), 0, 255).astype(np.uint8)
                arr = np.tile(c, (4, 4, 1))
                key = f"{base}_color"
                self.note(f"material {mat_name}: no diffuse map, solid colour {c.tolist()} texture")
            else:
                arr = diff
                key = tex_key(m["diffuse"])
                if not np.allclose(color, 1.0):
                    arr = arr.copy()
                    arr[..., :3] = np.clip(arr[..., :3] * color, 0, 255).astype(np.uint8)
                    key += f"_{base}"
                has_alpha = arr[..., 3].min() < 255
                if transparent and has_alpha:
                    gm["alphaMode"] = "MASK" if self.alpha == "mask" else "BLEND"
                    if self.alpha == "mask":
                        gm["alphaCutoff"] = 0.5
                else:
                    arr = np.ascontiguousarray(arr[..., :3])
                    if has_alpha:
                        key += "_rgb"
            gm["pbrMetallicRoughness"]["baseColorTexture"] = {"index": add_image(key, arr)}
            nm = self.texture(m["normal_map"], tex_cache)
            if nm is not None:
                gm["normalTexture"] = {"index": add_image(tex_key(m["normal_map"]), np.ascontiguousarray(nm[..., :3]))}
            spec = self.texture(m.get("specular_map", ""), tex_cache)
            gloss = 1.0
            if spec is not None:
                # GH2's specular map (alpha: the gloss, as RB3's) for glTFMilo; GH2's specular
                # colour is 0 in every Mat (rev 28), its maps carry the colour
                spec = matlight.spec_map_image(spec)
                gm["extensions"] = matlight.specular_extension(add_image(tex_key(m["specular_map"]), spec))
                gloss = matlight.gloss_of(spec)
            # GH2's metal (chrome, studs, spikes, buckles) is the Mats with an environment cube
            light[name + ".mat"] = matlight.entry(
                name, spec is not None, specular=[1.0, 1.0, 1.0, m.get("specular_power", 10.0)], gloss=gloss,
                environ=bool(m.get("environ_map")))
            gm["doubleSided"] = not m["cull"]
            materials.append(gm)
            mat_index[mat_name] = len(materials) - 1
            return mat_index[mat_name]

        # meshes
        mesh_nodes = []
        meshes_json = []
        inf_hist = Counter()
        fam_mats = Counter(fam for (fam, _) in prims)
        for (fam, mat), p in sorted(prims.items()):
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
            mi = material(mat)
            mname = self.d.get(mat)["name"] if self.d.types.get(mat) == "Mat" else mat
            short = materials[mi]["name"]
            prefix = f"gh2_{self.outfit.lower()}_"
            if short.startswith(prefix):
                short = short[len(prefix):]
            node_name = fam if fam_mats[fam] == 1 else f"{fam}_{short}"
            node_name = mesh_node_name(node_name)
            itype = 5123 if len(pos) < 65536 else 5125
            attrs = {
                "POSITION": g.accessor(pos, "VEC3", 5126, minmax=True),
                "NORMAL": g.accessor(nrm, "VEC3", 5126),
                "TANGENT": g.accessor(tangents(pos.astype(np.float64), nrm.astype(np.float64),
                                               uv.astype(np.float64), idx).astype(np.float32), "VEC4", 5126),
                "TEXCOORD_0": g.accessor(uv, "VEC2", 5126),
                "JOINTS_0": g.accessor(J, "VEC4", 5123),
                "WEIGHTS_0": g.accessor(Wt, "VEC4", 5126),
            }
            ind = g.accessor(idx.reshape(-1).astype(np.uint16 if itype == 5123 else np.uint32),
                             "SCALAR", itype, target=34963)
            meshes_json.append({"name": node_name, "primitives": [
                {"attributes": attrs, "indices": ind, "material": mi, "mode": 4}]})
            nodes.append({"name": node_name, "mesh": len(meshes_json) - 1, "skin": 0})
            mesh_nodes.append(len(nodes) - 1)
            self.note(f"node {node_name}: {len(pos)} verts, {len(idx)} tris, material "
                      f"{materials[mi]['name']} (GH2 {mname})")
        self.note("influences per vertex before trimming: " +
                  ", ".join(f"{k}: {v}" for k, v in sorted(inf_hist.items())))
        for s, c in sorted(self.stats.items()):
            self.note(f"remap {s}: {c}")
        gltf = {
            "asset": {"version": "2.0", "generator": "band3 tools/gh2/gh2gltf.py"},
            "scene": 0,
            "scenes": [{"name": self.dirname, "nodes": roots + mesh_nodes}],
            "nodes": nodes,
            "meshes": meshes_json,
            "skins": [skin],
            "materials": materials,
            "textures": textures,
            "images": images,
            "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}],
            "extras": {"gh2_source": os.path.basename(self.path), "bind": self.bind},
        }
        if any("extensions" in gm for gm in materials):
            gltf["extensionsUsed"] = ["KHR_materials_specular"]
        g.write(out_glb, gltf)
        self.note(f"joints {len(joints)}; wrote {out_glb}")
        self.light_spec = matlight.write(os.path.splitext(out_glb)[0] + matlight.EXT, light)
        return out_glb


def material_name(dirname, base):
    """glTFMilo names each Mat and its Texs after the glTF material, so names must be unique per
    character: `gh2_<dir>_<GH2 material without a leading <dir>_>`. A name containing `_skin` or
    `_hair` picks glTFMilo's skin or hair shader variation; GH2's own names decide that."""
    d = dirname.lower()
    if base == d:
        base = ""
    elif base.startswith(d + "_"):
        base = base[len(d) + 1:]
    return f"gh2_{d}_{base}" if base else f"gh2_{d}"


def mesh_node_name(name):
    """glTFMilo names a Mesh `<node name>.mesh` and adds nothing; RB3E's char_hook.dta (and any
    check like it) tells a custom model's meshes from the stock ones by `gltf_` in the name."""
    name = re.sub(r"[^A-Za-z0-9_\-]+", "_", name)
    return name if name.startswith("gltf_") else "gltf_" + name


def tangents(pos, nrm, uv, tris):
    """Per-vertex tangents from UV derivatives (T = dP/du), Gram-Schmidt against the
    normal; w = +1 when dP/dv agrees with cross(N, T). GH2 rev-28 vertices carry none and
    glTFMilo leaves RB3's tangent fields at zero without them."""
    p0, p1, p2 = pos[tris[:, 0]], pos[tris[:, 1]], pos[tris[:, 2]]
    t0, t1, t2 = uv[tris[:, 0]], uv[tris[:, 1]], uv[tris[:, 2]]
    e1, e2 = p1 - p0, p2 - p0
    d1, d2 = t1 - t0, t2 - t0
    det = d1[:, 0] * d2[:, 1] - d2[:, 0] * d1[:, 1]
    r = np.where(np.abs(det) > 1e-12, 1.0 / np.where(det == 0, 1, det), 0.0)[:, None]
    sdir = (e1 * d2[:, 1:2] - e2 * d1[:, 1:2]) * r
    tdir = (e2 * d1[:, 0:1] - e1 * d2[:, 0:1]) * r
    T = np.zeros_like(pos)
    B = np.zeros_like(pos)
    for k in range(3):
        np.add.at(T, tris[:, k], sdir)
        np.add.at(B, tris[:, k], tdir)
    T = T - nrm * np.sum(nrm * T, axis=1, keepdims=True)
    ln = np.linalg.norm(T, axis=1, keepdims=True)
    bad = ln[:, 0] < 1e-9
    if bad.any():  # degenerate UVs: any vector perpendicular to the normal
        alt = np.cross(nrm[bad], np.where(np.abs(nrm[bad, 2:3]) < 0.9, [[0, 0, 1.0]], [[1.0, 0, 0]]))
        T[bad] = alt
        ln = np.linalg.norm(T, axis=1, keepdims=True)
    T /= np.maximum(ln, 1e-12)
    w = np.where(np.sum(np.cross(nrm, T) * B, axis=1) < 0, -1.0, 1.0)
    return np.c_[T, w]


def swing(a, b):
    """Row-vector 3x3 rotation taking direction a onto direction b (shortest arc)."""
    a = a / np.linalg.norm(a)
    b = b / np.linalg.norm(b)
    v = np.cross(a, b)
    c = float(np.dot(a, b))
    if np.linalg.norm(v) < 1e-9:
        if c > 0:
            return np.eye(3)
        axis = np.cross(a, [1.0, 0, 0] if abs(a[0]) < 0.9 else [0, 1.0, 0])
        axis /= np.linalg.norm(axis)
        r = 2 * np.outer(axis, axis) - np.eye(3)
        return r.T
    k = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    r = np.eye(3) + k + k @ k * (1.0 / (1.0 + c))   # column-vector form
    return r.T


# retarget: segments scaled along their bone to RB3's length (joint -> the child that ends it);
# twist joints take their limb's
RETARGET_SCALE = {"L-clavicle": "L-upperArm", "R-clavicle": "R-upperArm", "L-upperArm": "L-foreArm",
                  "R-upperArm": "R-foreArm", "L-foreArm": "L-hand", "R-foreArm": "R-hand",
                  "L-thigh": "L-knee", "R-thigh": "R-knee", "L-knee": "L-ankle", "R-knee": "R-ankle"}
RETARGET_LIKE = {"L-upperTwist1": "L-upperArm", "L-upperTwist2": "L-upperArm",
                 "R-upperTwist1": "R-upperArm", "R-upperTwist2": "R-upperArm",
                 "L-foreTwist1": "L-foreArm", "L-foreTwist2": "L-foreArm",
                 "R-foreTwist1": "R-foreArm", "R-foreTwist2": "R-foreArm"}


def retarget_transforms(skel, joints, worlds, note=print):
    """Per joint: bind world -> RB3's rest; limb segments also scaled along the bone to RB3's
    length (about the joint), so they meet RB3's next joint. For deform_prims."""
    jset = set(joints)
    ratio = {}
    for short, child in RETARGET_SCALE.items():
        j, c = f"bone_{short}.mesh", f"bone_{child}.mesh"
        if j in jset and c in jset:
            lg = np.linalg.norm(worlds[c][3, :3] - worlds[j][3, :3])
            axis = skel.world[c][3, :3] - skel.world[j][3, :3]
            lr = np.linalg.norm(axis)
            ratio[short] = (lr / lg, axis / lr)
            note(f"retarget {j}: length {lg:.2f} -> {lr:.2f} in (x{lr / lg:.2f})")
    out = {}
    for j in joints:
        rb = orthonormal(skel.world[j])
        m = np.linalg.inv(worlds[j]) @ rb
        short = j[len("bone_"):-len(".mesh")]
        key = RETARGET_LIKE.get(short, short)
        if key in ratio:
            r, axis = ratio[key]
            sc = np.eye(4)
            sc[:3, :3] = np.eye(3) + (r - 1.0) * np.outer(axis, axis)
            t1, t2 = np.eye(4), np.eye(4)
            t1[3, :3] = -rb[3, :3]
            t2[3, :3] = rb[3, :3]
            m = m @ t1 @ sc @ t2
        out[j] = m
    return out


def deform_prims(prims, xf):
    """Linear blend skinning of every primitive's vertices by per-joint transforms (joints
    missing from xf stay put), normals by the blended inverse transpose."""
    for p in prims.values():
        newpos, newnrm = [], []
        k = 0
        for pos, nrm in zip(p["pos"], p["nrm"]):
            n = len(pos)
            infl = p["inf"][k:k + n]
            k += n
            M = np.zeros((n, 4, 4))
            for v, acc in enumerate(infl):
                s = sum(acc.values()) or 1.0
                for j, w in acc.items():
                    M[v] += (w / s) * xf.get(j, np.eye(4))
            p4 = np.c_[pos, np.ones(n)]
            newpos.append(np.einsum("vi,vij->vj", p4, M)[:, :3])
            nn = np.einsum("vi,vij->vj", nrm, np.linalg.inv(M[:, :3, :3]).transpose(0, 2, 1))
            newnrm.append(nn / np.maximum(np.linalg.norm(nn, axis=1, keepdims=True), 1e-9))
        p["pos"], p["nrm"] = newpos, newnrm


def hand_fit_transforms(skel, joints, worlds, note=print):
    """Fit each hand to RB3's hand layout. In game the finger joints sit at RB3's offsets from
    the hand joint. GH2's and GH3's finger roots sit 1.5-2.5 in farther from the hand joint
    than RB3's (bigger hands, or the hand joint farther up the wrist), so with the fingers
    bound at their own knuckles each finger segment lands inside the palm in game and the
    blended vertices at the knuckles fold (the jagged, creased hands). Here the hand's vertices
    are scaled about the hand joint so the knuckle line reaches RB3's, and each finger segment
    is moved onto RB3's joint (hand-relative, carried by the character's hand) and scaled along
    its bone to RB3's length, its thickness with the palm.
    worlds: {joint: bind world} (row-vector). Returns ({joint: vertex transform},
    {joint: new bind world}) for the hand and finger joints."""
    jset = set(joints)
    xf, target = {}, {}
    for side in ("L", "R"):
        hand = f"bone_{side}-hand.mesh"
        if hand not in jset:
            continue
        G = worlds
        fingers = [j for j in joints if hand in skel.ancestors(j)]
        if not fingers:
            continue
        rbh = orthonormal(skel.world[hand])
        rbw = {j: orthonormal(skel.world[j]) for j in fingers}
        ratios = []
        for f in ("index01", "middlefinger01", "ringfinger01", "pinky01"):   # thumb excluded
            j = f"bone_{side}-{f}.mesh"
            if j in jset:
                lg = np.linalg.norm(G[j][3, :3] - G[hand][3, :3])
                lr = np.linalg.norm(rbw[j][3, :3] - rbh[3, :3])
                if lg > 1e-3:
                    ratios.append(lr / lg)
        if not ratios:
            continue
        s = float(np.mean(ratios))
        # width: the knuckle spread (index to pinky) against RB3's; the palm is scaled by s
        # along its length and by this across, the fingers' thickness by it too
        wide = s
        i1, p1 = f"bone_{side}-index01.mesh", f"bone_{side}-pinky01.mesh"
        if i1 in jset and p1 in jset:
            sg = np.linalg.norm(G[i1][3, :3] - G[p1][3, :3])
            if sg > 1e-3:
                wide = float(np.linalg.norm(rbw[i1][3, :3] - rbw[p1][3, :3]) / sg)
        h = G[hand][3, :3]
        mid = f"bone_{side}-middlefinger01.mesh"
        axis = (G[mid][3, :3] - h) if mid in jset else np.array([1.0, 0, 0])
        axis /= np.linalg.norm(axis)
        m = np.eye(4)
        m[:3, :3] = s * np.outer(axis, axis) + wide * (np.eye(3) - np.outer(axis, axis))
        m[3, :3] = h - h @ m[:3, :3]
        xf[hand] = m
        for j in fingers:
            target[j] = orthonormal((rbw[j] @ np.linalg.inv(rbh)) @ G[hand])

        def parent_of(j):
            return next((a for a in skel.ancestors(j) if a in jset), None)

        def child_of(j):
            kids = [k for k in fingers if parent_of(k) == j]
            return kids[0] if len(kids) == 1 else None

        seg = []
        for j in fingers:
            c = child_of(j)
            a, b = (j, c) if c else (parent_of(j), j)
            dg = G[b][3, :3] - G[a][3, :3]
            dr = target[b][3, :3] - target[a][3, :3]
            lg, lr = np.linalg.norm(dg), np.linalg.norm(dr)
            r = lr / lg if lg > 1e-3 else s
            ag = dg @ np.linalg.inv(G[j][:3, :3])          # own bone direction, joint-local
            ar = dr @ np.linalg.inv(target[j][:3, :3])     # RB3's, in the new joint's frame
            ag /= np.linalg.norm(ag)
            S = r * np.outer(ag, ag) + wide * (np.eye(3) - np.outer(ag, ag))
            M = np.eye(4)
            M[:3, :3] = S @ swing(ag, ar)
            xf[j] = np.linalg.inv(G[j]) @ M @ target[j]
            seg.append(f"{j[5:-5]} x{r:.2f}")
        note(f"hand fit {side}: palm length x{s:.2f}, width x{wide:.2f}; fingers " + ", ".join(seg))
    return xf, target


def clean_affine(m):
    m = m.copy()
    m[:3, 3] = 0.0
    m[3, 3] = 1.0
    return m


def mat_list(m):
    # Milo row-vector matrix flattened row-major == glTF column-major array.
    return [float(x) for x in clean_affine(m).reshape(-1)]


class GlbWriter:
    def __init__(self):
        self.bin = bytearray()
        self.views, self.accessors = [], []

    def view(self, data, target=None):
        while len(self.bin) % 4:
            self.bin += b"\0"
        v = {"buffer": 0, "byteOffset": len(self.bin), "byteLength": len(data)}
        if target:
            v["target"] = target
        self.bin += data
        self.views.append(v)
        return len(self.views) - 1

    def accessor(self, arr, typ, ctype, minmax=False, target=None):
        arr = np.ascontiguousarray(arr)
        tgt = target or (34962 if typ != "MAT4" else None)
        a = {"bufferView": self.view(arr.tobytes(), tgt), "componentType": ctype,
             "count": int(arr.shape[0]), "type": typ}
        if minmax:
            a["min"] = [float(x) for x in arr.min(0)]
            a["max"] = [float(x) for x in arr.max(0)]
        self.accessors.append(a)
        return len(self.accessors) - 1

    def write(self, path, gltf):
        while len(self.bin) % 4:
            self.bin += b"\0"
        gltf["buffers"] = [{"byteLength": len(self.bin)}]
        gltf["bufferViews"] = self.views
        gltf["accessors"] = self.accessors
        js = json.dumps(gltf, separators=(",", ":")).encode()
        js += b" " * (-len(js) % 4)
        total = 12 + 8 + len(js) + 8 + len(self.bin)
        with open(path, "wb") as f:
            f.write(struct.pack("<III", 0x46546C67, 2, total))
            f.write(struct.pack("<II", len(js), 0x4E4F534A) + js)
            f.write(struct.pack("<II", len(self.bin), 0x004E4942) + bytes(self.bin))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("source")
    ap.add_argument("out")
    ap.add_argument("--bind", choices=("gh2", "rb3", "retarget"), default="gh2")
    ap.add_argument("--reweight", help="reweight.py preset or rules file, applied before the bind")
    ap.add_argument("--alpha", choices=("mask", "blend"), default="mask")
    ap.add_argument("--lod", type=int, default=0)
    ap.add_argument("--extract", default=DEFAULT_EXTRACT)
    ap.add_argument("--skeleton", default=DEFAULT_SKELETON)
    ap.add_argument("--face", choices=("rb3", "gh2", "fit"), default="rb3",
                    help="gh2 bind's face joints: rb3 = RB3's offsets from GH2's head (default); "
                         "gh2 = at the GH2 bones they replace; fit = RB3's offsets from a head "
                         "joint moved so they best match GH2's face bones")
    ap.add_argument("--lip-damp", type=float, default=0.5,
                    help="share of each lip joint's weight moved to the head (upper lip, corners) "
                         "or the jaw (lower lip); default 0.5, 0 = before 2026-11-19")
    ap.add_argument("--no-hand-fit", action="store_true",
                    help="keep GH2's hands and finger joints as they are (before 2026-11-19)")
    ap.add_argument("--gender", choices=("male", "female", "skeleton"),
                    help="bind against the game's rest for this gender (Skeleton); default: "
                         "gh2_meta.FEMALE of the source's name; 'skeleton' = skeleton.milo's rest "
                         "as before 2026-11-20")
    a = ap.parse_args()
    if a.gender is None:
        import re
        import gh2_meta
        stem = os.path.basename(a.source).split(".")[0]
        a.gender = "female" if re.sub(r"\d+$", "", stem) in gh2_meta.FEMALE else "male"
    skel = Skeleton(a.skeleton, None if a.gender == "skeleton" else a.gender)
    ex = Exporter(find_milo(a.source, a.extract), skel, a.bind, a.alpha, a.lod, face=a.face,
                  lip_damp=a.lip_damp, hand_fit=not a.no_hand_fit, reweight=a.reweight)
    ex.export(a.out)
    rep = os.path.splitext(a.out)[0] + ".report.txt"
    with open(rep, "w", encoding="utf-8") as f:
        f.write("\n".join(ex.log) + "\n")
    print("\n".join(ex.log))


if __name__ == "__main__":
    main()

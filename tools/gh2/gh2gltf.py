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

--hair physics (gh2 bind; tools/gh2/dropin.py's default): GH2's own CharHair objects (hair,
bangs, ponytails, chains, coat tails, skirts, collars, sleeves...) keep their bones as
bone_hair_* strands for glTFMilo's CharHair, and <out>.hair.json tells tools/gh2/hairphys.py's
patch how to make one RB3 CharHair per GH2 object (GH2's physics, hookups, RB3's collides
fitted to the body). Hair on the head is re-rooted below the eyes as the GH3 converter does;
cloth keeps GH2's own joints and weights. What would swing across the face, stands up or out,
hangs too long or hardly leads the mesh stays rigid (folded as in the rigid build); an outfit
where nothing is left to simulate is the rigid build byte for byte. Exporter.strand_lines
says per strand what happened and why.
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

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_EXTRACT = rb_imports.path(r"extract\x_gh2")
DEFAULT_SKELETON = rb_imports.path(r"extract\x_rb3\char\main\gen\skeleton.milo_xbox")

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
HEAD = "bone_head.mesh"
HAIR_ROOT = "bone_hair.mesh"     # RB3's hair strands hang off it (on the head joint, unturned)
HAIR_BONE = re.compile(r"hair|bang", re.I)     # a GH2 strand of these bones on the head is hair
LIDS = ("bone_L-upperlid.mesh", "bone_R-upperlid.mesh")     # GH2 has no eye bones; the lids stand in
# Where the game turns the upper lids (bone_X-eye-base, which carries bone_X-lid): "rb3" = RB3's
# offset from the head joint, like every face joint (before 2026-11-23); "lid" = GH2's own lid
# pivot (its upperlid bone, which sits at the eyeball's centre); "eyeball" = the centre of a
# sphere fitted to the eyeball mesh. Anything but "rb3" needs the <prefab>.lengths sidecar to
# carry bone_X-eye-base's offset (Exporter.own_lengths): band3 sets it after the head shape.
EYE_PIVOTS = ("rb3", "lid", "eyeball")
# The game's blink turns the upper lid a fixed angle (male 27 deg, female 16: the Blink viseme),
# too little to shut GH2's wide-open lids about their own pivot (goth2 22% of the eyeball hidden,
# rock1 52%, deathmetal1 56%, metal1 80%). A pivot further back along the head's forward axis
# turns the lid on a longer lever: it travels further down while still sliding close over the
# eyeball (its distance from the eyeball's centre changes by < 0.15 in). The lever turns CharEyes'
# lid tracking up as much: looking down at the look-at's limit the open lids hid up to 59% of
# the eyeball at 2 radii back (sleepy eyes in game; GH2's eyeballs don't look down with them).
# Per outfit, in eyeball radii: the least that hides >= 95% of the eyeball's front, else the
# most hidden, with the eyeball poking through the skin no more than 0.1 in and the tracking
# hiding (or baring, looking up) no more than 30% (tools/ghcheck/blink.py --sweep
# 0,0.25,...,2.25 on the --eye-pivot lid build, 2026-11-23; past the pick the lid also
# overshoots and shows the eyeball again). Unlisted: 0.
EYE_BACK = {"alterna1": 0.75, "alterna2": 0.5, "deathmetal1": 1.0, "deathmetal2": 1.0, "glam1": 0.25,
            "glam2": 0.25, "metal1": 0.5, "metal2": 0.25, "punk1": 0.25}
# The women still only half-closed (50-64%: the female blink is 16 deg), so band3 scales their
# blink (the sidecar's blink_scale: the Blink viseme added at that many times the blink weight,
# the lids turning about that many times as far; src/Hooks/custom_characters.cpp). A long turn
# needs the lid's arc on the eyeball: about a pivot behind or above the eyeball's centre the
# closing lid sinks into it and the iris shows through (goth2 at 1.5 radii back, scale 2: 33%
# hidden). So the goths' pivots are GH2's own lid bone (no EYE_BACK) moved EYE_DOWN eyeball
# radii down the head's up axis, to about the eyeball's centre, which also halves their lid
# tracking (0.27-0.30 -> 0.13). And CharEyes stops a closing upper lid where its -blink joint
# passes the lower lid's (both go to their midpoint), which sits at RB3's offset, high on the
# alternas' big eyeballs (alterna2 stalled at 72% hidden): LID_STOP puts bone_X-eyelid-low-blink
# (no vertices on it) at the eyeball's centre + r * (-a up + b forward), via the sidecar.
# Picked with tools/ghcheck/blink.py --sweep --scales/--down/--stop (2026-11-23): the scale in
# the middle of the range that hides >= 95%, within the poke and tracking limits. Men: none.
EYE_DOWN = {"goth1": 0.6, "goth2": 0.65}
LID_STOP = {"alterna1": (1.0, 0.3), "alterna2": (1.0, 0.3)}
BLINK_SCALE = {"alterna1": 2.0, "alterna2": 3.0, "goth1": 3.5, "goth2": 3.5, "rock1": 2.5, "rock2": 2.5}
EYE_BASE = "bone_{}-eye-base.mesh"
EYE_MESH = re.compile(r"^(?:eye-?([LR])|([LR])-?eye)\.mesh$", re.I)
CLOTH_PREFIX = "bone_hair_cloth_"   # cloth strands: still bone_hair_* for glTFMilo, told apart by tools
# cloth points: radius, outer radius (RB3's skirts, coat tails and chains: 0.25-2)
# (tried in game, 2026-11-21: skirts and coats at 1.5 / 2.5 and chains at 0.75 / 1 with the neck
# hooked: fit_to_rest shrank the thigh and chest collides to let them rest, and Judy 2's skirt
# and chain sank into her thighs and chest in every capture, 1043 vertices against 166)
CLOTH_RADIUS = {"low": (1.0, 0.0), "chest": (0.5, 0.0), "head": (0.5, 0.0), "limb": (0.75, 0.0)}
CLOTH_MIN_DROP = 0.2    # cloth falling less than this share of its length points up or out (collars,
                        # wings, lapels): gravity would fold it; a flared skirt or coat falls 0.44-0.56
CLOTH_MAX_LEN = 18.0    # RB3's capes hang 3 x 11-13 in; GH2's longest coat tail is 15.6 in
NAPE_ABOVE = 0.5        # a hair root at most this far above the root level, behind the ears: kept as GH2 has it
HAIR_MAX_BODY = 0.25    # hair whose weight sits this much on vertices the body also holds stays rigid
SHARED_VERTICES = 10    # GH2 objects whose strands share this many vertices become one CharHair
HAIR_MAX_FORE = 0.35    # hair with this share of its weight in front of the ears stays rigid
# objects that went into the body more than the rigid build in game (venue_cloth.py's `inside`,
# 2026-11-21): worse than rigid stays rigid
RIGID_IN_GAME = {
    "alterna2": {"chain.hair": "in game it sank into her neck and chest in big kicks (213 vertices inside "
                               "against the rigid build's 126; 142 in one capture)"},
    "grim": {"lantern.hair": "in game the hourglass hung into his lap on drums (399 vertices inside against "
                             "the rigid build's 197)"},
}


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


def _cum_len(poly):
    return np.sum(np.linalg.norm(np.diff(np.asarray(poly, float), axis=0), axis=1))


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
                 lip_damp=0.5, hand_fit=True, reweight=None, hair="rigid", eye_pivot="rb3"):
        self.path = milo_path
        if eye_pivot not in EYE_PIVOTS:
            raise ValueError(f"eye pivot {eye_pivot!r}: one of {EYE_PIVOTS}")
        self.eye_pivot = eye_pivot
        self.eye_back = None        # the lid pivot this many eyeball radii back; None: EYE_BACK's
        self.blink_scale = None     # the sidecar's blink_scale; None: BLINK_SCALE's
        self.sidecar_blink_scale = None   # what the sidecar gets (prepare_eye_pivots; None: no line)
        self.eye_shift = {}        # side -> how far the eye-base (lid pivot) is bound off RB3's offset
        self.own_lengths = {}       # joint -> local translation the sidecar must give it (eye pivots)
        self.reweight = reweight
        if hair not in ("rigid", "physics"):
            raise ValueError(f"hair {hair!r}: rigid or physics")
        if hair == "physics" and bind != "gh2":
            raise ValueError("--hair physics needs the gh2 bind")
        self.hair = hair
        self.hair_spec = None       # the hairphys spec written beside the glb (--hair physics)
        self.strand_objects = []    # GH2's CharHair objects and their strands (--hair physics)
        self.strand_joint = {}      # GH2 strand bone -> its gh2hair_* name while reading the skin
        self.strand_lines = []      # per strand: simulated or rigid, and why
        self.strand_vertices = set()    # id() of the influence dicts a GH2 strand led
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
        if hair == "physics":
            self.find_strands()

    def note(self, s):
        self.log.append(s)

    # ------------------------------------------------------------ GH2's CharHairs (--hair physics)
    def rigid_target(self, gh2_bone):
        """Where the rigid build puts a GH2 bone's weight: its own RB3 twin, the head for the
        hair and bangs bones, else the nearest mapped ancestor."""
        saved, self.strand_joint = self.strand_joint, {}
        try:
            return self.resolve(gh2_bone, Counter())
        finally:
            self.strand_joint = saved

    def find_strands(self):
        """Every GH2 CharHair object and its strands (GH2's points: the root bone first, each
        point's bone the next in its chain). A strand's bones are named gh2hair_<tag>-<n> while
        the skin is read (so their weight stays theirs); resample_strands then decides what
        simulates. Hair: a strand of hair/bang bones hanging off the head; anything else is
        cloth (chains, coat tails, skirts, collars, earrings, sleeves, the lantern)."""
        import hairphys
        for name in self.d.names("CharHair"):
            h = hairphys.read_gh2_hair(self.d.data[name], self.d.e)
            base = re.sub(r"[^A-Za-z0-9]+", "_", name.rsplit(".", 1)[0]).strip("_") or "hair"
            obj = {"name": name, "base": base, "physics": hairphys.physics_from_gh2(h), "gh2": h, "strands": []}
            for k, s in enumerate(h["strands"]):
                bones = [p["bone"] for p in s["points"]]
                why = None
                if not bones or any(b not in self.objs for b in bones):
                    why = "a bone not in the milo"
                elif bones[0] != s["root"] or any(self.objs[bones[i + 1]]["parent"] != bones[i]
                                                  for i in range(len(bones) - 1)):
                    why = "its points aren't a chain of bones from the root"
                elif any(b in self.strand_joint for b in bones):
                    why = "a bone already on another strand"
                elif any(b in self.skel.world and b != HAIR_ROOT for b in bones):
                    # (GH2's own bone_hair, the punks' and the rockabillies' quiffs, Judy's
                    # ponytail, is a strand bone; RB3's stays the hair's root on the head)
                    why = "a bone of RB3's skeleton"
                gh2_parent = self.objs[bones[0]]["parent"] if bones and bones[0] in self.objs else None
                parent = self.rigid_target(gh2_parent) if gh2_parent else None
                on_head = parent == HEAD or (parent is not None and self.skel.under_head(parent))
                hair = on_head and all(HAIR_BONE.search(b) for b in bones)
                tag = base if len(h["strands"]) == 1 else f"{base}{k + 1}"
                st = {"tag": tag, "bones": bones, "gh2_parent": gh2_parent, "parent": parent, "hair": hair,
                      "gh2_points": s["points"], "why": why}
                obj["strands"].append(st)
                if why:
                    self.note(f"strand {name} {k + 1} ({' > '.join(bones)}): left to the rigid build: {why}")
                    continue
                for i, b in enumerate(bones):
                    self.strand_joint[b] = f"gh2hair_{tag}-{i + 1:02d}"
            self.strand_objects.append(obj)
            self.note(f"GH2 CharHair {name}: " + ", ".join(f"{k} {v:.3g}" for k, v in
                                                          zip(("stiffness", "torsion", "inertia", "gravity", "weight",
                                                               "friction"),
                                                              [h[x] for x in ("stiffness", "torsion", "inertia",
                                                                              "gravity", "weight", "friction")]))
                      + "; strands: " + "; ".join(f"{' > '.join(st['bones'])} on {st['gh2_parent']}"
                                                  for st in obj["strands"]))
        if not self.strand_joint:
            self.note("strands (--hair physics): no CharHair strand to keep; rigid")
            self.hair = "rigid"

    def resample_strands(self, prims):
        """Decide per GH2 strand what simulates, and move the mesh's weight onto the joints that
        will. Hair (on the head) is re-rooted as tools/gh3/gh3gltf.py's resample_hair does (the
        simulation starts where the strand comes down past the lids; SEG-long points; the part
        above rigid on the head) with the same rules for what stays rigid (_hair_plan). Cloth
        keeps GH2's own joints, skin weights and lengths (its root on the RB3 bone GH2 hangs it
        from; the last point past the last joint from the vertices it leads) and stays rigid
        when it barely leads the mesh, points up or out more than it hangs (collars, wings,
        lapels) or hangs longer than CLOTH_MAX_LEN; a cloth object simulates whole or not at all
        (a jacket's two lapels alike), and a strand whose mirror twin stays rigid stays rigid
        (metal1's bangs). A rigid strand's weight goes where the rigid build puts
        it. Sets each kept strand's names/plan; returns whether anything simulates."""
        import hairphys
        allpos = np.concatenate([np.concatenate(p["pos"]) for p in prims.values()])
        allinf = [acc for p in prims.values() for acc in p["inf"]]
        in_hair_mesh = np.concatenate([np.full(len(p["inf"]), "hair" in f"{k[0]} {k[1]}".lower())
                                       for k, p in prims.items()])
        # reweight's rigid rule (the drop-ins' "hair") moves the spine and neck's weight in the
        # hair meshes onto the head after this: that weight isn't the body's
        to_head = [set() for _ in allinf]
        if self.reweight:
            import reweight
            i = 0
            for k, p in prims.items():
                for rule in reweight.load(self.reweight):
                    if rule["rule"] == "rigid" and rule.get("to", HEAD) == HEAD and \
                            rule.get("match", "hair") in str(k[0]).lower():
                        src = set(rule.get("from", ["bone_spine3.mesh", "bone_spine2.mesh", "bone_neck.mesh"]))
                        for v in range(i, i + len(p["inf"])):
                            to_head[v] |= src
                i += len(p["inf"])
        temp = set(self.strand_joint.values())
        # the vertices any CharHair strand leads (hair, cloth; kept or not): not the body the
        # collides are fitted to (write_hair_spec)
        self.strand_vertices = {id(acc) for acc in allinf if any(j in temp for j in acc)}
        lids = [self.objs[n]["world"][3, :3] for n in LIDS if n in self.objs]
        level = float(np.mean([e[2] for e in lids])) - hairphys.ROOT_BELOW_EYES if len(lids) == 2 else None

        # 1. decide
        for obj in self.strand_objects:
            for st in obj["strands"]:
                st["plan"], st["line"] = None, None
                if st["why"]:
                    self.strand_lines.append({"object": obj["name"], "tag": st["tag"], "kind": "-", "why": st["why"]})
                    continue
                old = [self.strand_joint[b] for b in st["bones"]]
                pos = [self.objs[b]["world"][3, :3] for b in st["bones"]]
                share = np.array([sum(acc.get(o, 0.0) for o in old) for acc in allinf])
                sel = np.nonzero(share > 0)[0]
                w_tip = np.array([acc.get(old[-1], 0.0) for acc in allinf])
                # past the last joint: GH2's bones point their Y down the strand (as RB3's
                # CharHair sets them); the vertices the last bone leads say how far
                ydir = self.objs[st["bones"][-1]]["world"][1, :3]
                d, ln = hairphys.tip_extent(pos[-1], ydir, allpos, w_tip)
                poly = np.array(pos + [pos[-1] + d * ln])
                length = float(_cum_len(poly))
                drop = float(poly[0, 2] - poly[-1, 2])
                tot = float(share.sum())
                hshare = float((share * in_hair_mesh).sum() / tot) if tot else 0.0
                # of the strand's weight, the part on vertices the body also holds (>= 10% on a
                # body joint: not a strand's, not the head or the face, not what reweight moves
                # to the head): those tear where the strand and the body part (GH3 Izzy 1's hair)
                held = np.array([sum(w for j, w in allinf[v].items() if j not in temp and j != HEAD
                                     and not self.skel.under_head(j) and j != st["parent"] and j not in to_head[v])
                                 / max(sum(allinf[v].values()), 1e-9) for v in sel])
                body = float(share[sel][held >= 0.1].sum() / max(share[sel].sum(), 1e-9)) if len(sel) else 0.0
                plan, why = None, None
                # of the strand's weight, the part on vertices in front of the ears (the hair
                # it leads wrapping round to the sides and front of the head)
                fore = 0.0
                if len(lids) == 2 and len(sel):
                    ear_y = float(np.mean([e[1] for e in lids])) - hairphys.EAR_BEHIND_EYES
                    fore = float(share[sel][allpos[sel, 1] > ear_y].sum() / max(share[sel].sum(), 1e-9))
                if obj["name"] in RIGID_IN_GAME.get(self.outfit, {}):
                    why = RIGID_IN_GAME[self.outfit][obj["name"]]
                elif st["hair"]:
                    plan, why = self._hair_plan(st, poly, level, lids, share, body, fore, hshare)
                elif tot < hairphys.MIN_STRAND_WEIGHT:
                    why = f"leads only {tot:.1f} of skin weight (the mesh hardly follows it)"
                elif drop < CLOTH_MIN_DROP * length:
                    why = (f"points up or out more than it hangs ({drop:+.1f} in drop over {length:.1f} in: a "
                           f"collar, a wing, a lapel)")
                elif length > CLOTH_MAX_LEN:
                    why = f"{length:.1f} in long, longer than RB3's longest cloth strands"
                elif len(lids) == 2 and hairphys.over_face(poly, 0.0, lids):
                    why = "hangs in front of the face"
                else:
                    plan = {"own": True, "joints": pos, "tip_dir": d, "tip": ln, "free": length, "drop": drop}
                st.update(old=old, share=share, sel=sel, poly=poly, length=length, tot=tot, body=body)
                st["plan"], st["why_rigid"] = plan, why
                st["line"] = {"object": obj["name"], "tag": st["tag"], "kind": "hair" if st["hair"] else "cloth",
                              "bones": st["bones"], "parent": st["parent"], "poly": poly.tolist(),
                              "length": round(length, 2), "drop": round(drop, 2), "weight": round(tot, 1),
                              "hair_share": round(hshare, 2), "body_held": round(body, 2),
                              "ahead_of_ears": round(fore, 2),
                              "wide": round(float(share[sel][np.abs(allpos[sel, 0] - poly[:, 0].mean()) > 3.5].sum()
                                                  / max(share[sel].sum(), 1e-9)) if len(sel) else 0.0, 2),
                              "why": why}
                self.strand_lines.append(st["line"])
            # a cloth object (one garment) simulates whole or not at all, and a strand's mirror
            # twin (bangs L and R, a pair of side locks) does what it does
            def demote(st, other):
                st["plan"] = None
                st["why_rigid"] = f"as its {other['tag']} (rigid: {other['why_rigid']})"
                st["line"]["why"] = st["why_rigid"]
            cloth = [st for st in obj["strands"] if not st["hair"] and st.get("line")]
            bad = [st for st in cloth if st["plan"] is None]
            if bad:
                for st in cloth:
                    if st["plan"] is not None:
                        demote(st, bad[0])
            live = [st for st in obj["strands"] if st.get("line")]
            for a_ in live:
                for b_ in live:
                    pa, pb = self.objs[a_["bones"][0]]["world"][3, :3], self.objs[b_["bones"][0]]["world"][3, :3]
                    if a_ is not b_ and abs(pa[0]) > 0.5 and abs(pa[0] + pb[0]) < 1.0 and \
                            np.all(np.abs(pa[1:] - pb[1:]) < 1.0) and a_["plan"] is None and b_["plan"] is not None:
                        demote(b_, a_)

        # 2. move the weights
        any_kept = False
        for obj in self.strand_objects:
            for st in obj["strands"]:
                if not st.get("line"):
                    continue
                old, share, sel, plan = st["old"], st["share"], st["sel"], st["plan"]
                kind, length, tot, body = st["line"]["kind"], st["length"], st["tot"], st["body"]
                if plan is None:
                    for v in sel:
                        acc = allinf[v]
                        for o, b in zip(old, st["bones"]):
                            w = acc.pop(o, 0.0)
                            if w:
                                t = self.rigid_target(b)
                                acc[t] = acc.get(t, 0.0) + w
                    self.note(f"strand {obj['name']} {st['tag']} ({kind}, {len(st['bones'])} GH2 bones, {length:.1f} in, "
                              f"{tot:.1f} weight): rigid: {st['why_rigid']}")
                    continue
                any_kept = True
                if plan.get("own"):
                    prefix = "bone_hair_" if st["hair"] else CLOTH_PREFIX
                    names = [f"{prefix}{st['tag']}-{k + 1:02d}" for k in range(len(old))]
                    for v in sel:
                        acc = allinf[v]
                        for o, n in zip(old, names):
                            w = acc.pop(o, 0.0)
                            if w:
                                acc[n] = acc.get(n, 0.0) + w
                    where = (f"hair rooted at the nape, {plan['ahead']:+.1f} in from the lids" if st["hair"]
                             else f"cloth on {st['parent']}")
                    self.note(f"strand {obj['name']} {st['tag']} ({where}): GH2's {len(old)} joints and weights, "
                              f"{length:.1f} in ({plan['drop']:.1f} in drop), tip {plan['tip']:.2f} in; {tot:.1f} weight, "
                              f"{body:.0%} body-held")
                else:
                    names = [f"bone_hair_{st['tag']}-{k + 1:02d}" for k in range(len(plan["joints"]))]
                    s, _ = hairphys.project(st["poly"], allpos[sel])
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
                    self.note(f"strand {obj['name']} {st['tag']} (hair): {len(st['bones'])} GH2 bones, {length:.1f} in; "
                              f"simulated from {plan['s_root']:.1f} in down ({plan['free']:.1f} in hanging, "
                              f"{plan['drop']:.1f} in drop, {plan['ahead']:+.1f} in from the lids) in {len(names)} "
                              f"points of {plan['step']:.2f} in; {moved:.1f} of {tot:.1f} weight on the strand, "
                              f"{body:.0%} body-held")
                    st["rerooted"] = True
                st["names"] = names
                st["line"]["names"] = names
        for obj in self.strand_objects:
            for st in obj["strands"]:
                for k in ("old", "share", "sel", "poly"):
                    st.pop(k, None)
        if not any_kept:
            return False
        # rerooted hair: cards bridging two strands (or a strand and the scalp) tear where they
        # part; blend the strands' and the head's weights over each mesh's neighbours, then keep
        # at most 4 influences without moving the body's share (as gh3gltf's resample_hair)
        hset = {HEAD} | {n for o in self.strand_objects for st in o["strands"] if st.get("rerooted")
                         for n in st["names"]}
        if len(hset) > 1:
            for p in prims.values():
                if not any(j in hset and j != HEAD for acc in p["inf"] for j in acc):
                    continue
                hairphys.smooth_weights(np.concatenate(p["idx"]), p["inf"], hset, iters=hairphys.SMOOTH_ITERS,
                                        keep=hairphys.SMOOTH_KEEP, pos=np.concatenate(p["pos"]))
                for acc in p["inf"]:
                    if all(j in hset for j in acc):
                        continue
                    while True:
                        mine = sorted((w, j) for j, w in acc.items() if j in hset)
                        if len(mine) < 2 or (len(acc) <= 4 and mine[0][0] >= 0.02):
                            break
                        w, j = mine[0]
                        del acc[j]
                        acc[mine[-1][1]] += w
            self.note(f"hair strands: weights over the strands and the head smoothed across mesh neighbours "
                      f"({hairphys.SMOOTH_ITERS} passes, {hairphys.SMOOTH_KEEP:.0%} own)")
        return True

    def _hair_plan(self, st, poly, level, lids, share, body, fore=0.0, hshare=1.0):
        """gh3gltf's resample_hair rules for one GH2 hair strand: (plan, None) or (None, why).
        A strand that starts above the root level (GH2 roots most at the crown, with 4-5 in
        bones) is re-rooted there; one whose root already sits at or below it behind the ears
        (a nape or a tie: Lars's and Johnny's back hair) keeps GH2's own joints and weights.
        Then the GH3 rules; GH2 has no hair
        template (its hair shares the head's and body's Mats), so a strand the body also holds
        (body >= HAIR_MAX_BODY of its weight) stands for GH3's skin-shaded hair rule."""
        import hairphys
        if level is None:
            return None, "no lids to set the root level by"
        ear_y = float(np.mean([e[1] for e in lids])) - hairphys.EAR_BEHIND_EYES
        if poly[0, 2] <= level + NAPE_ABOVE and poly[0, 1] < ear_y:
            free = float(_cum_len(poly))
            drop = float(poly[0, 2] - poly[-1, 2])
            if drop < hairphys.MIN_DROP * free:
                return None, (f"sticks out more than it hangs ({drop:.1f} in drop over {free:.1f} in from its "
                              f"root at the nape)")
            plan = {"own": True, "s_root": 0.0, "free": free, "drop": drop, "step": free / max(len(poly) - 1, 1),
                    "joints": [p for p in poly[:-1]], "tip_dir": (poly[-1] - poly[-2]) / np.linalg.norm(poly[-1] - poly[-2]),
                    "tip": float(np.linalg.norm(poly[-1] - poly[-2]))}
        else:
            plan, why = hairphys.reroot(poly, level)
            if plan is None:
                return None, why
            # (re-rooting a longer strand lower so only its last 13.4 in swing was tried in game,
            # 2026-11-21: Pandora 2's ponytail still swung 22 in, over her shoulder and in front
            # of her chest, torn at the neck where the rigid part met it: the MAX_FREE rule holds)
        free = np.array(list(plan["joints"]) + [poly[-1]])
        plan["ahead"] = float(np.mean(free[:, 1]) - np.mean([e[1] for e in lids]))
        plan["body"] = body
        if hairphys.over_face(poly, plan["s_root"], lids):
            return None, "hangs in front of the face"
        if plan["ahead"] > -hairphys.EAR_BEHIND_EYES:
            return None, (f"hangs beside the face, {plan['ahead']:+.1f} in from the lids, ahead of the ears "
                          f"(a face-framing lock swings across the face)")
        if fore >= HAIR_MAX_FORE:
            return None, (f"{fore:.0%} of its weight is on hair in front of the ears (it frames the face; "
                          f"Axel 2's side hair tore against the back's strand behind his ear in game)")
        if hshare < hairphys.MIN_HAIR_SHARE:
            return None, (f"leads {hshare:.0%} of its weight in hair meshes: hair in the head's or body's own "
                          f"mesh (Clive's swung in chunks over his shoulders in game; GH3 Izzy 1's tore)")
        if body >= HAIR_MAX_BODY:
            return None, (f"{body:.0%} of its weight is on vertices the body also holds (they tear between the "
                          f"strand and the body, as GH3 Izzy 1's skin-shaded hair did)")
        if plan["s_root"] > hairphys.MAX_RIGID_RATIO * plan["free"]:
            return None, (f"{plan['s_root']:.1f} in of it stays rigid above only {plan['free']:.1f} in that would "
                          f"swing (a tied pigtail: its end hinges sideways at the root)")
        if plan["free"] > hairphys.MAX_FREE:
            return None, f"{plan['free']:.1f} in hang below the root level, longer than RB3's longest strands"
        if share.sum() < hairphys.MIN_STRAND_WEIGHT:
            return None, f"leads only {share.sum():.1f} of skin weight (the mesh hardly follows it)"
        return plan, None

    def strand_worlds(self):
        """Bind worlds of the kept strands' joints (Y along the strand as CharHair simulates
        it: hairphys.chain_frames), each strand's length past its last joint, and each joint's
        parent (bone_hair for hair roots, the RB3 bone a cloth strand hangs from)."""
        import hairphys
        worlds, tips, parent = {}, {}, {}
        for o in self.strand_objects:
            for st in o["strands"]:
                if not st.get("plan"):
                    continue
                names, plan = st["names"], st["plan"]
                for n, m in zip(names, hairphys.chain_frames(plan["joints"], plan["tip_dir"])):
                    worlds[n] = m
                tips[names[-1]] = plan["tip"]
                for k, n in enumerate(names):
                    parent[n] = names[k - 1] if k else (HAIR_ROOT if st["hair"] else st["parent"])
        return worlds, tips, parent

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
        if self.strand_joint and gh2_bone in self.strand_joint:
            return self.strand_joint[gh2_bone]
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
        self.prepare_eye_pivots()

    def eyeball_centres(self):
        """{side: (centre, radius)} of a sphere fitted to each GH2 eyeball mesh (eye-L/eye-R or
        L-eye/R-eye: rigid on the head)."""
        out = {}
        for n, o in self.objs.items():
            m = EYE_MESH.match(n)
            if not m or o["class"] != "Mesh" or not len(o.get("pos", ())):
                continue
            p = (np.c_[o["pos"], np.ones(len(o["pos"]))] @ o["world"])[:, :3]
            A = np.c_[2 * p, np.ones(len(p))]
            x, *_ = np.linalg.lstsq(A, (p ** 2).sum(1), rcond=None)
            out[(m.group(1) or m.group(2)).upper()] = (x[:3], float(np.sqrt(max(x[3] + x[:3] @ x[:3], 0.0))))
        return out

    def prepare_eye_pivots(self):
        """eye_shift and own_lengths for --eye-pivot lid|eyeball: GH2's lids turn about the
        eyeball's centre (the upperlid bone sits there), but the game turns bone_X-lid (blinks,
        CharEyes' lid tracking) about bone_X-eye-base, at RB3's offset from the head joint: 0.4
        to 3.5 in off GH2's eyeballs, so the lids swung off or into them and barely closed. The
        eye-base and everything under it (the eye, lid and lid-blink joints) is bound that much
        moved, and the sidecar gives the game the eye-base's offset from the head, so the lids
        turn about GH2's own pivot, moved EYE_BACK eyeball radii back (self.eye_back for all)."""
        self.eye_shift, self.own_lengths, self.sidecar_blink_scale = {}, {}, None
        if self.eye_pivot == "rb3" or self.bind != "gh2" or HEAD not in self.objs:
            return
        balls = self.eyeball_centres()
        head = self.joint_world(HEAD)
        for s in "LR":
            eb = EYE_BASE.format(s)
            if eb not in self.skel.world:
                continue
            lid = f"bone_{s}-upperlid.mesh"
            if s not in balls:
                # Grim (a skull) has lid bones but no eyeballs, and nothing weighted to the lids
                self.note(f"eye pivot {s}: no GH2 eyeball; RB3's offset kept")
                continue
            if self.eye_pivot == "lid" and lid in self.objs:
                target, what = self.objs[lid]["world"][3, :3].copy(), "GH2's upperlid bone"
            else:
                target, what = balls[s][0], f"the eyeball's centre (r {balls[s][1]:.2f})"
            back = EYE_BACK.get(self.outfit, 0.0) if self.eye_back is None else self.eye_back
            fwd = head[1, :3] / np.linalg.norm(head[1, :3])
            up = head[0, :3] / np.linalg.norm(head[0, :3])
            if back:
                # behind it along the head's forward axis (its local Y), in eyeball radii
                target = target - fwd * back * balls[s][1]
                what += f", {back:g} eyeball radii back"
            down = EYE_DOWN.get(self.outfit, 0.0) if self.eye_back is None else 0.0
            if down:
                # below it along the head's up axis (its local X)
                target = target - up * down * balls[s][1]
                what += f", {down:g} down"
            # the lid turns about bone_X-lid, which the viseme Base puts at an offset from the
            # eye-base (0 for males, 0.42 in for females): that joint goes onto the target
            pivot = f"bone_{s}-lid.mesh" if f"bone_{s}-lid.mesh" in self.skel.world else eb
            shift = target - self.joint_world(pivot)[3, :3]
            self.own_lengths[eb] = (self.joint_world(eb)[3, :3] + shift - head[3, :3]) @ np.linalg.inv(head[:3, :3])
            self.eye_shift[s] = shift
            extra = (f", {np.linalg.norm(target - balls[s][0]):.2f} in from the eyeball's centre"
                     if self.eye_pivot == "lid" else "")
            self.note(f"eye pivot {s}: {pivot[5:-5]} (with {eb[5:-5]}) bound at {what}, "
                      f"{np.linalg.norm(self.eye_shift[s]):.2f} in "
                      f"({np.round(self.eye_shift[s], 2).tolist()}) off RB3's offset{extra}; sidecar offset "
                      f"{np.round(self.own_lengths[eb], 4).tolist()}")
            stop = LID_STOP.get(self.outfit) if self.eye_pivot == "lid" and self.eye_back is None else None
            low = f"bone_{s}-eyelid-low-blink.mesh"
            if stop and low in self.skel.world:
                # where CharEyes stops the closing upper lid: the sidecar's offset of the lower
                # lid's -blink joint (no vertices on it) from bone_X-eyelid-low, which the viseme
                # Base keeps at RB3's offset from the head
                P = self.joint_world(f"bone_{s}-eyelid-low.mesh")
                T = balls[s][0] + balls[s][1] * (-stop[0] * up + stop[1] * fwd)
                self.own_lengths[low] = (T - P[3, :3]) @ np.linalg.inv(P[:3, :3])
                self.note(f"lid stop {s}: {low[5:-5]} at the eyeball's centre + r * ({-stop[0]:g} up, "
                          f"{stop[1]:g} forward); sidecar offset {np.round(self.own_lengths[low], 4).tolist()}")
        if self.eye_pivot == "lid" and self.own_lengths:
            # BLINK_SCALE's values were picked on the lid pivot with EYE_BACK's offsets
            s = BLINK_SCALE.get(self.outfit) if self.blink_scale is None else self.blink_scale
            if s and s != 1.0:
                self.sidecar_blink_scale = float(s)
                self.note(f"blink scale {s:g}: band3 adds the Blink viseme at {s:g} times the blink weight")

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
            for s, d in self.eye_shift.items():
                eb = EYE_BASE.format(s)
                if joint == eb or eb in self.skel.ancestors(joint):
                    out[3, :3] += d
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
        n_log = len(self.log)
        prims = self.build()
        if self.hair == "physics" and not self.resample_strands(prims):
            # nothing left to simulate: the rigid build, byte for byte (its notes, then the
            # strands' verdicts)
            verdicts = self.log[n_log:]
            verdicts = [s for s in verdicts if s.startswith("strand")]
            del self.log[n_log:]
            self.hair, self.strand_joint = "rigid", {}
            prims = self.build()
            self.log += verdicts
            self.note("strands (--hair physics): none simulates; the rigid build")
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
        strand_parent, strand_w, strand_tips = {}, {}, {}
        if self.hair == "physics":
            strand_w, strand_tips, strand_parent = self.strand_worlds()
            joints.update(strand_parent)
            if any(p == HAIR_ROOT for p in strand_parent.values()):
                joints.add(HAIR_ROOT)
            missing = {p for p in strand_parent.values() if p not in joints and p not in strand_parent}
            joints.update(missing)

        def depth(j):
            return depth(strand_parent[j]) + 1 if j in strand_parent else len(self.skel.ancestors(j))
        # order parents before children along RB3's hierarchy
        joints = sorted(joints, key=lambda j: (depth(j), j))
        jindex = {j: i for i, j in enumerate(joints)}
        jparent = {}
        for j in joints:
            jparent[j] = strand_parent.get(j) or next((a for a in self.skel.ancestors(j) if a in jindex), None)
        self.prepare_face()
        jworld = {j: self.joint_world(j) for j in joints if j not in strand_parent}
        jworld.update(strand_w)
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
        if strand_parent:
            import hairphys
            # glTFMilo reads the CharHair's physics from the first hair joint's extras;
            # hairphys.patch sets each object's again with the rest
            first = min((j for j in strand_parent if strand_parent[j] not in strand_parent), key=jindex.get)
            nodes[jindex[first]]["extras"] = {f"milo_hair_{k}": v for k, v in hairphys.PHYSICS.items()
                                              if k in ("stiffness", "torsion", "inertia", "gravity",
                                                       "friction", "weight")}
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
        if strand_parent:
            self.write_hair_spec(out_glb, prims, jworld, strand_tips)
        return out_glb

    def write_hair_spec(self, out_glb, prims, jworld, tips):
        """<stem>.hair.json for hairphys.patch: one object per GH2 CharHair with a kept strand
        (GH2's physics: hairphys.physics_from_gh2), each strand's hookups, and RB3's collides
        fitted to this body (head, torso; the hips and thighs when a strand hangs that low):
        the bind's vertices, hair meshes and every vertex a GH2 strand led left out (GH2 keeps
        hair and coats in the body's own meshes: Clive's hair is in his body mesh, and leaving
        that mesh out lost his arms and shoulders), each led by its heaviest joint."""
        import hairphys
        pts, dom = [], []
        for (fam, mat), p in prims.items():
            if "hair" in f"{fam} {mat}".lower():
                continue
            keep = np.array([id(acc) not in self.strand_vertices for acc in p["inf"]], bool)
            if not keep.any():
                continue
            pts.append(np.concatenate(p["pos"])[keep])
            dom += [max(acc.items(), key=lambda kv: kv[1])[0] if acc else "" for acc, k in zip(p["inf"], keep) if k]
        pts = np.concatenate(pts)
        gender = self.skel.gender or "male"
        pelvis_z = jworld["bone_pelvis.mesh"][3, 2]
        objects, need_legs = [], False
        for o in self.strand_objects:
            kept = []
            for st in o["strands"]:
                if not st.get("plan"):
                    continue
                names = st["names"]
                if st["hair"]:
                    kind = hairphys.strand_kind([jworld[n][3, :3] for n in names], jworld[HEAD])
                    hook = hairphys.HOOKUP[kind]
                    r, out = hairphys.POINT_RADIUS[kind.split("_")[0]]
                else:
                    kind, hook, (r, out) = self.cloth_hookup(st, jworld, pelvis_z)
                    need_legs |= bool(hook & hairphys.F_LEGS)
                kept.append({"joints": names, "parent": HAIR_ROOT if st["hair"] else st["parent"], "kind": kind,
                             "hookup": hook, "radius": r, "outer": out})
            if kept:
                objects.append({"name": o["name"], "physics": o["physics"], "strands": kept})
        objects = self.merge_shared(objects, prims)
        # the object that goes in glTFMilo's hair.hair first: GH2's own hair.hair if it is one
        objects.sort(key=lambda o: o["name"] != "hair.hair")
        templates = hairphys.rb3_templates(gender)
        if need_legs:
            templates += hairphys.rb3_leg_templates(gender)
        collides = hairphys.fit_collides(templates, self.skel.world, self.skel.ancestors, jworld, pts, dom,
                                         self.skel.ancestors, self.note)
        spec = hairphys.build_spec_objects(objects, jworld, tips, jworld[HEAD], collides, note=self.note)
        spec["prefab"] = os.path.splitext(os.path.basename(out_glb))[0]
        spec["gender"] = gender
        spec["strand_lines"] = self.strand_lines
        path = os.path.splitext(out_glb)[0] + ".hair.json"
        with open(path, "w", encoding="utf-8") as f:
            json.dump(spec, f, indent=1)
        self.hair_spec = path
        self.note(f"wrote {path}")

    def merge_shared(self, objects, prims, least=SHARED_VERTICES):
        """GH2 objects whose strands lead the same vertices (>= 10% on each, at least `least`
        of them: Xavier's coat is one mesh hung on coat_LR and coat_C) become one CharHair
        with the physics of the one leading the most weight: with their own (coat_C 0.04
        stiffness, coat_LR 0.12 and 0.4 torsion) the pieces swung apart in game and the
        coat's inside showed through its back."""
        if len(objects) < 2:
            return objects
        owner = {j: k for k, o in enumerate(objects) for st in o["strands"] for j in st["joints"]}
        weight = [0.0] * len(objects)
        shared = Counter()
        for p in prims.values():
            for acc in p["inf"]:
                on = {}
                for j, w in acc.items():
                    if j in owner:
                        on[owner[j]] = on.get(owner[j], 0.0) + w
                for k, w in on.items():
                    weight[k] += w
                big = sorted(k for k, w in on.items() if w >= 0.1)
                for a in range(len(big)):
                    for b in range(a + 1, len(big)):
                        shared[big[a], big[b]] += 1
        group = list(range(len(objects)))

        def find(k):
            while group[k] != k:
                k = group[k]
            return k
        for (a, b), n in sorted(shared.items()):
            if n >= least:
                group[find(a)] = find(b)
        out = []
        for g in sorted({find(k) for k in range(len(objects))}):
            members = [k for k in range(len(objects)) if find(k) == g]
            if len(members) == 1:
                out.append(objects[members[0]])
                continue
            lead = max(members, key=lambda k: weight[k])
            merged = {"name": objects[lead]["name"], "physics": objects[lead]["physics"],
                      "strands": [st for k in members for st in objects[k]["strands"]]}
            self.note(f"objects {', '.join(objects[k]['name'] for k in members)} lead the same vertices "
                      f"({', '.join(str(n) for (a, b), n in sorted(shared.items()) if a in members and b in members)}"
                      f"): one CharHair {merged['name']} with its physics")
            self.strand_lines.append({"object": merged["name"], "tag": "+".join(objects[k]["name"] for k in members),
                                      "kind": "merged", "why": None, "names": []})
            out.append(merged)
        return out

    def cloth_hookup(self, st, jworld, pelvis_z):
        """A cloth strand's kind, hookup flags and point radii (RB3's own: skirts and coat
        tails hook the hips and thighs 0xF00, chest chains and ties the chest and arms 0x32
        (the neck's cigar too pushed Judy 2's chain into her chest in game), a back piece the
        back and arms, earrings neck + face + head + their shoulder, sleeves and
        trouser bells nothing (RB3 has no forearm or shin collides))."""
        import hairphys as hp
        par = st["parent"]
        pts = np.array([jworld[n][3, :3] for n in st["names"]] + [st["plan"]["joints"][-1] + st["plan"]["tip_dir"]
                                                                 * st["plan"]["tip"]])
        if par == HEAD or self.skel.under_head(par):
            side = hp.F_LEFT if pts[:, 0].mean() < jworld[HEAD][3, 0] else hp.F_RIGHT
            return "cloth_head", hp.F_NECK | hp.F_FACE | hp.F_HEAD | side, CLOTH_RADIUS["head"]
        if any(k in par for k in ("Arm", "foreArm", "Twist", "hand", "knee", "ankle")):
            return "cloth_limb", 0, CLOTH_RADIUS["limb"]
        if "spine2" in par or "spine3" in par or "clavicle" in par or "neck" in par:
            front = pts[:, 1].mean() > jworld[par][3, 1]
            hook = (hp.F_CHEST if front else hp.F_BACK) | hp.F_LEFT | hp.F_RIGHT
            # what hangs within a foot of the pelvis hooks the hips and thighs too (Grim's
            # hourglass sank into his lap on the drums)
            if float(pts[:, 2].min()) < pelvis_z + 12.0:
                hook |= hp.F_LEGS
            return ("cloth_chest" if front else "cloth_back"), hook, CLOTH_RADIUS["chest"]
        # pelvis, spine1, thighs: skirts, coat tails, a chain on the hip
        return "cloth_low", hp.F_LEGS, CLOTH_RADIUS["low"]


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
    ap.add_argument("--hair", choices=("rigid", "physics"), default="rigid",
                    help="rigid (default here; tools/gh2/dropin.py defaults to physics): every CharHair bone "
                         "folded; physics: GH2's CharHair strands kept as bone_hair_* joints for glTFMilo's "
                         "CharHair, with <out>.hair.json for tools/gh2/hairphys.py patch")
    ap.add_argument("--eye-pivot", choices=EYE_PIVOTS, default="rb3",
                    help="where the game turns the upper lids: rb3 = RB3's offset from the head (default "
                         "here); lid = GH2's upperlid bone (tools/gh2/dropin.py's default), eyeball = the "
                         "eyeball's centre: these need the eye-base offsets (Exporter.own_lengths, printed) "
                         "in the <prefab>.lengths sidecar")
    a = ap.parse_args()
    if a.gender is None:
        import re
        import gh2_meta
        stem = os.path.basename(a.source).split(".")[0]
        a.gender = "female" if re.sub(r"\d+$", "", stem) in gh2_meta.FEMALE else "male"
    skel = Skeleton(a.skeleton, None if a.gender == "skeleton" else a.gender)
    ex = Exporter(find_milo(a.source, a.extract), skel, a.bind, a.alpha, a.lod, face=a.face,
                  lip_damp=a.lip_damp, hand_fit=not a.no_hand_fit, reweight=a.reweight, hair=a.hair,
                  eye_pivot=a.eye_pivot)
    ex.export(a.out)
    rep = os.path.splitext(a.out)[0] + ".report.txt"
    with open(rep, "w", encoding="utf-8") as f:
        f.write("\n".join(ex.log) + "\n")
    print("\n".join(ex.log))


if __name__ == "__main__":
    main()

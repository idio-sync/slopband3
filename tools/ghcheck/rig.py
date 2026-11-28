"""RB3's character skeleton as the game poses it: rest locals from skeleton.milo, the gender's
deform clip, the face servo's viseme Base, an animation clip's channels, then the procedural
twist servos. Everything in Milo space (inches, Z up, facing +Y, row vectors:
p_world = [p, 1] @ M).

What the game does to a BandCharacter's bones (RB3 decomp, system/bandobj/BandCharacter.cpp
SetDeformation, system/char/CharFaceServo, CharUpperTwist, CharForeTwist), in order:
 1. skeleton.milo's Trans locals (= the male deform's frame 0).
 2. BandCharacter::SetDeformation: the deform clip of the character's gender
    (char/main/shared/gen/deform.milo_xbox, "female" / "male", 18 frames = 6 builds x 3
    heights; bone lengths vary only with height) posed over the skeleton. Default here:
    frame 0 (mid height, the base build), what a BandCharDesc with height/weight/muscle 0.5
    gets (ComputeDeformWeights isn't decompiled; bone lengths agree for all 6 builds).
 2b. BandCharacter::DeformHead -> BandHeadShaper (once, at load): the head shape. The
    gender's head clips (char/main/shared/gen/head_<gender>_clips.milo_xbox: "base" plus
    relative eye/brow/mouth frames weighted by the BandCharDesc's sliders, 0.5 = none) set
    the eye-base (eye and upper lid pivot), lid-blink, eyelid-low-blink, brow eyeshape,
    jaw_base and teeth bones. The game runs it only for a character whose outfit has a
    head.mesh: a headless prefab (ours, Deluxe's GH3 pair) keeps whatever shape the pooled
    BandCharacter last had (the skeleton's when fresh, else the last stock head's, either
    gender: venue captures show male GH characters with the female shape, eye-base 0.9 in
    low). band3 shapes headless characters with a .lengths sidecar (the converted ones) with
    their gender's neutral shape ("base" alone), and other headless prefabs with the shape
    their meshes were bound at (src/Hooks/custom_characters.cpp, src/Game/head_shape_model.h);
    the neutral shape is the default here (`shape`).
 3. Body clips set their channels each frame (mostly rotations, the pelvis position).
 4. CharFaceServo: identity + sum of weighted relative viseme channels, rotated by the
    viseme set's "Base" clip (char/main/shared/gen/viseme_<gender>.milo_xbox), every frame.
    So the face joints' local positions are Base's, not the skeleton's.
 4b. CharEyes (main.milo's CharEyes.eyes, `eyes` below): each eye's CharLookAt turns
    bone_X-eye toward the target within the eye shape's yaw/pitch limits, then
    LidTrackAndClampingUpdate (read from the game's code; the decomp lacks it) rotates the
    upper lid (bone_X-lid) about its Z by -track * (1 - blink) * the eye's pitch component,
    moves the lower lid (bone_X-eyelid-low) along its X by track * (1 - blink) * that
    component, closes the lids to their midpoint where the -blink children cross, and keeps
    the lower lid at its distance from the eye. Track values and limits are per eye shape
    (main.milo's eyesdeform_<gender>.anim, frame = the description's eye shape, 0 here).
 5. CharUpperTwist (upperArm -> upperTwist1 1/3, upperTwist2 2/3 of the arm's twist about
    its own axis) and CharForeTwist (hand's twist about the forearm -> foreTwist1 1/3,
    foreTwist2 2/3, foreTwist1 put on the forearm's frame), main.milo's settings.
Not simulated: IK (BandIKEffector: hands onto the mic/instrument, feet), CharLookAt on the
collars/deltoids and CharBlendBone on shoulderTwist1-5 (no converted character weights those
bones), CharNeckTwist (bone_neckTwist; unused by the converted characters), eye darts,
jitter and the look target's motion (`eyes` takes a direction), hair physics, clip
blending/transitions.
"""
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import rb3clip  # noqa: E402
from rb3clip import milo  # noqa: E402

X_RB3 = rb3clip.X_RB3
CHAR = os.path.join(X_RB3, "char", "main")
DEFORM = os.path.join(CHAR, "shared", "gen", "deform.milo_xbox")
VISEMES = os.path.join(CHAR, "shared", "gen", "viseme_{g}.milo_xbox")
MAIN = os.path.join(CHAR, "gen", "main.milo_xbox")
SHAPES = ("male", "female", "skeleton")   # head shapes rig.pose takes besides "own"


def char_paths(skeleton):
    """deform, viseme pattern and main.milo beside a char/main/gen/skeleton.milo_xbox."""
    cm = os.path.dirname(os.path.dirname(os.path.abspath(skeleton)))
    sh = os.path.join(cm, "shared", "gen")
    return (os.path.join(sh, "deform.milo_xbox"), os.path.join(sh, "viseme_{g}.milo_xbox"),
            os.path.join(cm, "gen", "main.milo_xbox"))


def head_clips_path(skeleton):
    cm = os.path.dirname(os.path.dirname(os.path.abspath(skeleton)))
    return os.path.join(cm, "shared", "gen", "head_{g}_clips.milo_xbox")


def prop_keys(chunk, target, prop):
    """A RndPropAnim's float keys for `target`'s property `prop` ([value per frame]): after
    the property's name, 13 bytes (interpolation and key type), u32 n, n x (f32 value, f32
    frame). Checked: the frames read back 0..n-1."""
    i = chunk.find(struct.pack(">I", len(target)) + target.encode())
    while i >= 0:
        j = chunk.find(prop.encode(), i)
        if j < 0:
            return None
        k = j + len(prop) + 13
        n = struct.unpack(">I", chunk[k:k + 4])[0]
        if 0 < n < 256:
            vals = struct.unpack(f">{2 * n}f", chunk[k + 4:k + 4 + 8 * n])
            if all(abs(vals[2 * f + 1] - f) < 1e-3 for f in range(n)):
                return list(vals[0::2])
        i = chunk.find(struct.pack(">I", len(target)) + target.encode(), i + 1)
    return None


def main_objects(path=MAIN):
    """main.milo's own objects (the BandCharacter's servos). Its directory data holds inlined
    subdirectories whose objects also end with the marker, so the dir's N objects are the
    last N marker chunks."""
    d = milo.MiloDir(path)
    chunks = d.b.split(milo.MARKER)
    if chunks[-1] == b"":
        chunks = chunks[:-1]
    tail = chunks[-len(d.entries):]
    return d, {nm: (t, c) for (t, nm), c in zip(d.entries, tail)}


def read_foretwist(d, chunk):
    r = milo.Reader(chunk, d.e)
    rev, _ = milo.revision(r)
    milo.object_fields(r, d.version)
    o = {"offset": r.f32(), "hand": r.sym(), "twist2": r.sym(), "bias": 0.0}
    if rev == 2:
        r.i32()
    if rev > 3:
        o["bias"] = r.f32()
    return o


def read_uppertwist(d, chunk):
    r = milo.Reader(chunk, d.e)
    milo.revision(r)
    milo.object_fields(r, d.version)
    return {"upper_arm": r.sym(), "twist1": r.sym(), "twist2": r.sym()}


def unit(v):
    return v / max(np.linalg.norm(v), 1e-12)


def rot_between(a, b):
    """Row-form 3x3 rotating unit a onto unit b (shortest arc), v @ R."""
    a, b = unit(a), unit(b)
    v = np.cross(a, b)
    c = float(np.dot(a, b))
    if c < -0.999999:
        axis = unit(np.cross(a, [1, 0, 0] if abs(a[0]) < 0.9 else [0, 1, 0]))
        R = 2 * np.outer(axis, axis) - np.eye(3)
        return R.T
    k = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    R = np.eye(3) + k + k @ k / (1 + c)        # column form
    return R.T


def lookat_rows(x, y):
    """Milo's LookAt(Matrix3&): z = normalise(x cross y), y = z cross x."""
    z = unit(np.cross(x, y))
    return np.array([x, np.cross(z, x), z])


class Rig:
    def __init__(self, skeleton=rb3clip.SKELETON):
        d = milo.MiloDir(skeleton)
        self.rest = {}
        self.parent = {}
        for n in d.names("Trans"):
            t = d.get(n)
            self.rest[n] = t["local"].copy()
            self.parent[n] = t["parent"] if t["parent"] in d.types else None
        depth = {}

        def dep(n):
            if n not in depth:
                p = self.parent[n]
                depth[n] = 0 if p is None else dep(p) + 1
            return depth[n]

        self.order = sorted(self.rest, key=lambda n: (dep(n), n))
        self.rest_world = self.worlds(self.rest)
        deform, self._viseme_path, main_path = char_paths(skeleton)
        self._deform = rb3clip.load_clipset(deform)
        self._visemes = {}
        md, objs = main_objects(main_path)
        self.foretwists = [read_foretwist(md, c) for t, c in objs.values() if t == "CharForeTwist"]
        self.uppertwists = [read_uppertwist(md, c) for t, c in objs.values() if t == "CharUpperTwist"]
        self._head_path = head_clips_path(skeleton)
        self._heads = {}
        self._eye_anims = {g: objs.get(f"eyesdeform_{g}.anim", (None, b""))[1] for g in ("male", "female")}
        self._eye_cfg = {}
        # the character being checked's own lengths (check.py --lengths), used by pose and
        # game_rest when they aren't given any
        self.lengths = None

    # ------------------------------------------------------------ basics
    def worlds(self, locals_):
        w = {}
        for n in self.order:
            p = self.parent[n]
            w[n] = locals_[n] @ w[p] if p is not None else locals_[n].copy()
        return w

    def visemes(self, gender):
        if gender not in self._visemes:
            self._visemes[gender] = rb3clip.load_clipset(self._viseme_path.format(g=gender))
        return self._visemes[gender]

    def game_rest(self, gender, deform_frame=0, shape="own", lengths=None):
        """Locals as a BandCharacter of this gender stands before any animation: the
        skeleton, the deform clip's frame, the head shape, (band3's own lengths,) the face
        servo's Base."""
        loc = rb3clip.apply_channels(self.rest, self._deform[gender].channel_values(deform_frame))
        loc = self.head_shape(loc, gender, shape)
        loc = self.with_lengths(loc, self.lengths if lengths is None else lengths)
        return self.face(loc, gender, [])

    def game_rest_worlds(self, gender, deform_frame=0, shape="own", lengths=None):
        return self.worlds(self.game_rest(gender, deform_frame, shape, lengths))

    def head_shape(self, locals_, gender, shape="own"):
        """BandHeadShaper's bones: "own" (the gender's neutral head shape, what band3 gives a
        headless character), "male"/"female" (that gender's, as a pooled BandCharacter can
        keep from a stock head), "skeleton" (none: skeleton.milo's, a fresh BandCharacter)."""
        g = gender if shape == "own" else shape
        if g in (None, "skeleton"):
            return locals_
        if g not in self._heads:
            self._heads[g] = rb3clip.load_clipset(self._head_path.format(g=g))["base"].channel_values(0)
        return rb3clip.apply_channels(locals_, self._heads[g])

    def eye_settings(self, gender, eye_shape=0):
        """CharEyes' lid tracking and the eye look-ats' limits for an eye shape: main.milo's
        eyesdeform_<gender>.anim at that frame (BandCharacter sets it to the description's
        eye shape), else CharEyes.eyes's own values."""
        key = (gender, eye_shape)
        if key not in self._eye_cfg:
            c = self._eye_anims.get(gender, b"")
            cfg = {}
            for name, target, prop, default in (
                    ("ulid_up", "CharEyes.eyes", "ulid_track_up", 0.6),
                    ("ulid_down", "CharEyes.eyes", "ulid_track_down", 0.4),
                    ("llid_up", "CharEyes.eyes", "llid_track_up", 0.1),
                    ("llid_down", "CharEyes.eyes", "llid_track_down", 0.3),
                    ("min_yaw", "left_eye.lookat", "min_yaw", -20.0),
                    ("max_yaw", "left_eye.lookat", "max_yaw", 20.0),
                    ("min_pitch", "left_eye.lookat", "min_pitch", -20.0),
                    ("max_pitch", "left_eye.lookat", "max_pitch", 8.0)):
                keys = prop_keys(c, target, prop) if c else None
                cfg[name] = float(keys[min(eye_shape, len(keys) - 1)]) if keys else default
            cfg["llid_rotate"] = False   # CharEyes.eyes: lower lids translate
            self._eye_cfg[key] = cfg
        return self._eye_cfg[key]

    def face(self, locals_, gender, visemes, extrapolate=False):
        """visemes: [(clip name, frame, weight)] relative clips, composed as the face servo
        (extrapolate: the identity's weight 1 - sum may go negative, as the game's is)."""
        vs = self.visemes(gender)
        base = vs["Base"].channel_values(0)
        rel = [(vs[nm].channel_values(fr), w) for nm, fr, w in visemes if w > 0]
        vals = rb3clip.blend_relative(base, rel, extrapolate=extrapolate) if rel else base
        return rb3clip.apply_channels(locals_, vals)

    # ------------------------------------------------------------ servos
    def servos(self, locals_):
        """World matrices after the twist servos (on the clip-posed locals)."""
        w = self.worlds(locals_)
        for u in self.uppertwists:
            ua, t1, t2 = u["upper_arm"], u["twist1"], u["twist2"]
            if ua not in w or t1 not in w or t2 not in w:
                continue
            pw, uw = w[self.parent[ua]], w[ua]
            ux = unit(uw[0, :3])
            v68 = pw[1, :3] @ rot_between(pw[0, :3], ux)
            for name, k in ((t1, 0.333), (t2, 0.666)):
                if name == t2:   # twist2 hangs off twist1: carry its local by twist1's new world
                    pos = (locals_[t2] @ w[self.parent[t2]])[3, :3]
                else:
                    pos = w[name][3, :3]
                y = v68 + (uw[1, :3] - v68) * k
                m = np.eye(4)
                m[:3, :3] = lookat_rows(ux, y)
                m[3, :3] = pos
                w[name] = m
        for f in self.foretwists:
            hand, t2 = f["hand"], f["twist2"]
            if hand not in w or t2 not in w:
                continue
            t1 = self.parent[t2]
            P, H = w[self.parent[hand]], w[hand]
            a = np.arctan2(np.clip(np.dot(P[0, :3], np.cross(P[1, :3], H[2, :3])), -1, 1),
                           np.clip(np.dot(H[2, :3], P[1, :3]), -1, 1))
            bias = np.radians(f["bias"])
            ang = (np.radians(f["offset"]) + a + bias + np.pi) % (2 * np.pi) - np.pi - bias
            m58 = rb3clip.rot_axis(0, ang * 0.33333)
            m1 = np.eye(4)
            m1[:3, :3] = m58 @ P[:3, :3]
            m1[3, :3] = P[3, :3]
            w[t1] = m1
            frac = locals_[t2][3, 0] / locals_[hand][3, 0] if abs(locals_[hand][3, 0]) > 1e-6 else 0.5
            m2 = np.eye(4)
            m2[:3, :3] = m58 @ m1[:3, :3]
            m2[3, :3] = P[3, :3] + (H[3, :3] - P[3, :3]) * frac
            w[t2] = m2
            # children of the twists (none in RB3's skeleton) would need recomputing here
        return w


    @staticmethod
    def with_lengths(locals_, lengths):
        """The character's own joint offsets (tools/gh2/lengths.py's sidecar, {joint: xyz})
        as the local translations, as band3 sets them after the deform."""
        if not lengths:
            return locals_
        loc = dict(locals_)
        for j, t in lengths.items():
            if j in loc:
                m = loc[j].copy()
                m[3, :3] = t
                loc[j] = m
        return loc

    def ikscale(self, gender, rest_locals, deform_frame=0):
        """CharIKScale pelvis_height.ikscale (main.milo; on in the venue): the clips' pelvis
        height times (bone_pelvis's local z after the deform and band3's lengths) / (its z at
        the deform clip's frame 0), captured in BandCharacter::SetDeformation."""
        p = "bone_pelvis.mesh"
        before = rb3clip.apply_channels(self.rest, self._deform[gender].channel_values(0))[p][3, 2]
        return float(rest_locals[p][3, 2] / before) if abs(before) > 1e-6 else 1.0

    def pose(self, gender, body=None, face=(), eye=None, deform_frame=0, lengths=None, ikscale=False):
        """World matrices: game rest (deform, head shape, the character's own lengths if
        given), then body channel values (dict), face visemes [(name, frame, weight)],
        CharEyes, the servos.
        eye: None (looking straight ahead) or {"look": [pitch, yaw] degrees wanted (the
        look-at clamps them; pitch up +), "shape": a head shape for `head_shape`}. The blink
        weight CharEyes gets is the Blink viseme's.
        lengths: {joint: local translation} (tools/gh2/lengths.py); ikscale: scale a body
        clip's pelvis height as CharIKScale does in the venue."""
        eye = eye or {}
        loc = rb3clip.apply_channels(self.rest, self._deform[gender].channel_values(deform_frame))
        loc = self.head_shape(loc, gender, eye.get("shape", "own"))
        loc = self.with_lengths(loc, self.lengths if lengths is None else lengths)
        if body:
            s = self.ikscale(gender, loc, deform_frame) if ikscale else 1.0
            loc = rb3clip.apply_channels(loc, body)
            p = "bone_pelvis.mesh"
            if s != 1.0 and "bone_pelvis.pos" in body:
                m = loc[p].copy()
                m[3, 2] *= s
                loc[p] = m
        bs = float(getattr(self, "blink_scale", 1.0) or 1.0)
        if bs != 1.0:
            # band3's per-character blink scale (the sidecar's blink_scale line;
            # src/Hooks/custom_characters.cpp): CharFaceServo::ApplyProceduralWeights adds the
            # Blink clip at bs times the blink weight, and ScaleAddIdentity's 1 - weight goes
            # negative past 1 (unclamped in the game), so the lid turns about bs times as far;
            # CharEyes keeps the unscaled weight
            loc = self.face(loc, gender, [(nm, fr, w * bs if nm == "Blink" else w) for nm, fr, w in face],
                            extrapolate=True)
        else:
            loc = self.face(loc, gender, list(face))
        blink = sum(w for nm, _, w in face if nm == "Blink")
        loc = self.eyes(loc, gender, eye.get("look") or (0.0, 0.0), min(blink, 1.0))
        return self.servos(loc)

    def eyes(self, locals_, gender, look=(0.0, 0.0), blink=0.0, eye_shape=0):
        """CharEyes on the locals: each eye's look-at, then the game's
        LidTrackAndClampingUpdate (see the module's docstring, 4b). look: (pitch, yaw)
        degrees in the eye-base's frame (its X is the head's up, Y forward, Z to the side)."""
        cfg = self.eye_settings(gender, eye_shape)
        loc = dict(locals_)
        rad = np.radians
        # CharLookAt::SyncLimits' box on the look direction (x pitch, y forward, z yaw)
        lim = max(abs(cfg["min_yaw"]), abs(cfg["max_yaw"]), abs(cfg["min_pitch"]), abs(cfg["max_pitch"]))
        ymin = np.cos(rad(lim))
        lo = np.array([ymin * np.tan(rad(cfg["min_pitch"])), ymin, ymin * np.tan(rad(cfg["min_yaw"]))])
        hi = np.array([ymin * np.tan(rad(cfg["max_pitch"])), 1e29, ymin * np.tan(rad(cfg["max_yaw"]))])
        d = unit(np.array([np.tan(rad(look[0])), 1.0, np.tan(rad(look[1]))]))
        d = unit(np.clip(d, lo, hi))
        for s in "LR":
            eye, lid, low = f"bone_{s}-eye.mesh", f"bone_{s}-lid.mesh", f"bone_{s}-eyelid-low.mesh"
            ub, lb = f"bone_{s}-lid-blink.mesh", f"bone_{s}-eyelid-low-blink.mesh"
            if not all(b in loc for b in (eye, lid, low, ub, lb)):
                continue
            # the look-at (main.milo's eye look-ats don't allow roll): local Y = d, Z from
            # (-1, 0, 0), X = Y x Z
            x = unit(np.cross(d, [-1.0, 0.0, 0.0]))
            m = loc[eye].copy()
            m[:3, :3] = np.array([x, d, np.cross(x, d)])
            loc[eye] = m
            w = self.worlds(loc)
            E = w[eye][3, :3]
            far = float(np.linalg.norm(w[low][3, :3] - E))   # the lower lid's distance, kept
            f = (1.0 - blink) * float(loc[eye][1, 0])          # the eye's local y.x
            m = loc[lid].copy()
            m[:3, :3] = m[:3, :3] @ rb3clip.rot_axis(2, -(cfg["ulid_up"] if f >= 0 else cfg["ulid_down"]) * f)
            loc[lid] = m
            m = loc[low].copy()
            if cfg["llid_rotate"]:
                m[:3, :3] = m[:3, :3] @ rb3clip.rot_axis(2, -(cfg["llid_up"] if f >= 0 else cfg["llid_down"]) * f)
            else:
                m[3, 0] += (cfg["llid_up"] if f >= 0 else cfg["llid_down"]) * f
            loc[low] = m
            # clamping: lids crossed (the lower -blink above the upper about the eye's X)
            w = self.worlds(loc)
            U, Lb = w[ub][3, :3], w[lb][3, :3]
            if np.dot(np.cross(unit(Lb - E), unit(U - E)), w[eye][0, :3]) > 0:
                M = Lb + (U - Lb) * 0.5
                P = w[self.parent[low]]
                m = loc[low].copy()
                m[3, :3] += (M - Lb) @ np.linalg.inv(P[:3, :3])
                loc[low] = m
                UL = w[lid][3, :3]
                ang = np.arccos(np.clip(np.dot(unit(U - UL), unit(M - UL)), -1, 1))
                m = loc[lid].copy()
                m[:3, :3] = m[:3, :3] @ rb3clip.rot_axis(2, -ang)
                loc[lid] = m
            if not cfg["llid_rotate"] and far > 0:
                w = self.worlds(loc)
                L = E + unit(w[low][3, :3] - E) * far
                P = w[self.parent[low]]
                m = loc[low].copy()
                m[3, :3] = (L - P[3, :3]) @ np.linalg.inv(P[:3, :3])
                loc[low] = m
        return loc

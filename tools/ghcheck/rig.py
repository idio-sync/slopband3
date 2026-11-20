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
 3. Body clips set their channels each frame (mostly rotations, the pelvis position).
 4. CharFaceServo: identity + sum of weighted relative viseme channels, rotated by the
    viseme set's "Base" clip (char/main/shared/gen/viseme_<gender>.milo_xbox), every frame.
    So the face joints' local positions are Base's, not the skeleton's.
 5. CharUpperTwist (upperArm -> upperTwist1 1/3, upperTwist2 2/3 of the arm's twist about
    its own axis) and CharForeTwist (hand's twist about the forearm -> foreTwist1 1/3,
    foreTwist2 2/3, foreTwist1 put on the forearm's frame), main.milo's settings.
Not simulated: IK (BandIKEffector: hands onto the mic/instrument, feet), CharLookAt on the
collars/deltoids and CharBlendBone on shoulderTwist1-5 (no converted character weights those
bones), CharNeckTwist (bone_neckTwist; unused by the converted characters), eye look-at and
CharEyes' lid tracking (eyes.py-style sweeps instead: see `eye_sweep`), hair physics,
clip blending/transitions.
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


def char_paths(skeleton):
    """deform, viseme pattern and main.milo beside a char/main/gen/skeleton.milo_xbox."""
    cm = os.path.dirname(os.path.dirname(os.path.abspath(skeleton)))
    sh = os.path.join(cm, "shared", "gen")
    return (os.path.join(sh, "deform.milo_xbox"), os.path.join(sh, "viseme_{g}.milo_xbox"),
            os.path.join(cm, "gen", "main.milo_xbox"))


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

    def game_rest(self, gender, deform_frame=0):
        """Locals as a BandCharacter of this gender stands before any animation: the
        skeleton, the deform clip's frame, the face servo's Base."""
        loc = rb3clip.apply_channels(self.rest, self._deform[gender].channel_values(deform_frame))
        return self.face(loc, gender, [])

    def game_rest_worlds(self, gender, deform_frame=0):
        return self.worlds(self.game_rest(gender, deform_frame))

    def face(self, locals_, gender, visemes):
        """visemes: [(clip name, frame, weight)] relative clips, composed as the face servo."""
        vs = self.visemes(gender)
        base = vs["Base"].channel_values(0)
        rel = [(vs[nm].channel_values(fr), w) for nm, fr, w in visemes if w > 0]
        vals = rb3clip.blend_relative(base, rel) if rel else base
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

    def pose(self, gender, body=None, face=(), eye=None, deform_frame=0):
        """World matrices: game rest, then body channel values (dict), face visemes
        [(name, frame, weight)], the servos, then an optional eye turn (yaw, pitch degrees)."""
        loc = rb3clip.apply_channels(self.rest, self._deform[gender].channel_values(deform_frame))
        if body:
            loc = rb3clip.apply_channels(loc, body)
        loc = self.face(loc, gender, list(face))
        if eye is not None:
            loc = eye_turn(loc, *eye)
        return self.servos(loc)


def eye_turn(locals_, yaw, pitch):
    """Stand-in for the eye look-at (CharLookAt on bone_X-eye, its local Y aimed at the
    target): turn each eye's local rotation by yaw about its parent's Z and pitch about X."""
    out = dict(locals_)
    for e in ("bone_L-eye.mesh", "bone_R-eye.mesh"):
        if e not in out:
            continue
        m = out[e].copy()
        R = rb3clip.rot_axis(2, np.radians(yaw)) @ rb3clip.rot_axis(0, np.radians(pitch))
        m[:3, :3] = m[:3, :3] @ R
        out[e] = m
    return out

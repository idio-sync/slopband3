"""Read Rock Band 3's character animation clips (CharClip with CharBonesSamples keyframes)
from a CharClipSet milo and sample them into bone poses.

Format worked out with the RB3 decompilation (github.com/DarkRTA/rb3, system/char/CharClip,
CharBones, CharBonesSamples, CharBonesMeshes, math/Mtx) as a reference; no code copied.

CharClip (rev 0x13 in RB3; big-endian like the rest of RB3's Xbox milos):
    Hmx::Object fields, f32 frames_per_sec, i32 flags, i32 play_flags, f32 range,
    sym relative (the clip this one is relative to, or ""), i32 old_ver, bool do_not_compress,
    transitions (i32 bytes, i32 n, n x (sym clip, i32 k, k x (f32 cur, f32 next))),
    beat events (i32 n, n x (sym event, f32 beat)),
    CharBonesSamples full, CharBonesSamples one, zeros (i32 n, n x (sym, f32 weight)),
    beat track (i32 n, n x (f32 value, f32 frame)), sym sync_anim.
CharBonesSamples (ver 13..16):
    i32 ver, i32 nbones, nbones x (sym channel, f32 weight), counts (7 i32; 10 for ver < 16,
    the last three repeat the end count), i32 compression, i32 nsamples, frames (i32 n, n x f32),
    a bool for ver 14, then nsamples x the sample: every pos/scale channel as 3 values, every
    quat channel as 4, every rotx/roty/rotz channel as 1. Channels are sorted by type: pos,
    scale, quat, rotx, roty, rotz; counts[i] is where type i starts.
    Each sample is padded to a multiple of 16 bytes (RB3 reads the in-memory block as is;
    the decomp's per-value LoadData doesn't show that).
    compression 0: all f32 (a vector as 4 f32, the 360's 16-byte Vector3). 1 (rots): quats as 4 s16 / 32767, angles as s16 / 1638.4 rad.
    2 (vects): also vectors as 3 s16 * 1300 / 32767. 3, 4 (quats, all): quats as 4 s8 / 127.
Channel names are "<bone>.<pos|scale|quat|rotx|roty|rotz>"; the bone is the Trans
"<bone>.mesh" in RB3's skeleton.

How the game poses a bone from a sample (CharBonesMeshes::PoseMeshes): pos sets the local
translation; quat (normalised) replaces the local rotation; rotx/roty/rotz replace the local
rotation by a rotation about that one axis; scale rescales the local axes. Bones the clip
doesn't name keep their local transform (the skeleton's rest unless something else posed
them). Frame -> sample: with `frames` empty, sample = frame; else frames[frame] is the
(fractional) sample. Linear blend between samples (quats nlerp'd, sign-aligned).

Relative clips (the face's visemes, relative to "Base"): the face servo sums the weighted
relative channels onto identity and then rotates them by Base (CharFaceServo::Poll:
ScaleAddIdentity, ScaleAdd per viseme, Base->RotateBy). `blend_relative` composes that way
(relative quats applied in the bone's local frame before Base's; positions add).

usage: rb3clip.py <clipset.milo_xbox> [--clip NAME] [--dump]
"""
import argparse
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "gh2"))
import milo  # noqa: E402

TYPES = ("pos", "scale", "quat", "rotx", "roty", "rotz")

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

X_RB3 = rb_imports.path(r"extract\x_rb3")
SKELETON = os.path.join(X_RB3, "char", "main", "gen", "skeleton.milo_xbox")


def channel_type(name):
    suf = name.rsplit(".", 1)[-1]
    return TYPES.index(suf)


def bone_of(name):
    return name.rsplit(".", 1)[0] + ".mesh"


class Samples:
    """One CharBonesSamples: channels and their decoded values per sample."""

    def __init__(self):
        self.channels, self.weights = [], []
        self.counts = [0] * 7
        self.compression = 0
        self.nsamples = 0
        self.frames = []
        self.pos = self.scale = self.quat = self.rot = None  # filled by read

    def by_type(self, t):
        return self.channels[self.counts[t]:self.counts[t + 1]]

    def describe(self):
        n = [self.counts[i + 1] - self.counts[i] for i in range(6)]
        return (f"{self.nsamples} samples, comp {self.compression}, frames {len(self.frames)}, "
                + ", ".join(f"{TYPES[i]} {n[i]}" for i in range(6) if n[i]))


def read_samples(r):
    s = Samples()
    ver = r.i32()
    if not 12 < ver <= 16:
        raise ValueError(f"CharBonesSamples ver {ver} not supported")
    s.ver = ver
    nb = r.i32()
    for _ in range(nb):
        s.channels.append(r.sym())
        s.weights.append(r.f32())
    n = 7 if ver > 15 else 10
    vals = [r.i32() for _ in range(n)]
    s.counts = vals[:7]
    if any(v != s.counts[6] for v in vals[7:]):
        raise ValueError("count tail mismatch")
    if s.counts[6] != nb or s.counts[0] != 0:
        raise ValueError(f"counts {s.counts} vs {nb} channels")
    s.compression = r.i32()
    s.nsamples = r.i32()
    s.frames = [r.f32() for _ in range(r.i32())]
    if ver == 14:
        r.u8()
    c = s.counts
    nvec = c[2]                  # pos + scale channels, 3 values each
    nq = c[3] - c[2]
    nrot = c[6] - c[3]
    comp = s.compression
    # vectors: 3 x s16 when compressed, else 4 x f32 (the 360's Vector3 is 16 bytes, w unused)
    vec_dt, vec_k, vec_n = (">i2", 1300.0 / 32767.0, 3) if comp >= 2 else (">f4", 1.0, 4)
    if comp >= 3:
        q_dt, q_k = "i1", 1.0 / 127.0
    elif comp != 0:
        q_dt, q_k = ">i2", 1.0 / 32767.0
    else:
        q_dt, q_k = ">f4", 1.0
    rot_dt, rot_k = (">i2", 1.0 / 1638.4) if comp != 0 else (">f4", 1.0)
    vs, qs, rs = np.dtype(vec_dt).itemsize, np.dtype(q_dt).itemsize, np.dtype(rot_dt).itemsize
    # each sample is stored padded to 16 bytes (the in-memory stride, mTotalSize)
    per = (nvec * vec_n * vs + nq * 4 * qs + nrot * rs + 15) & ~15
    raw = r.raw(per * s.nsamples)
    V = np.zeros((s.nsamples, nvec, 3))
    Q = np.zeros((s.nsamples, nq, 4))
    R = np.zeros((s.nsamples, nrot))
    for i in range(s.nsamples):
        o = i * per
        V[i] = (np.frombuffer(raw, vec_dt, nvec * vec_n, o).reshape(nvec, vec_n) * vec_k)[:, :3]
        o += nvec * vec_n * vs
        Q[i] = np.frombuffer(raw, q_dt, nq * 4, o).reshape(nq, 4) * q_k
        o += nq * 4 * qs
        R[i] = np.frombuffer(raw, rot_dt, nrot, o) * rot_k
    s.pos, s.scale = V[:, :c[1]], V[:, c[1]:c[2]]
    s.quat, s.rot = Q, R
    return s


def read_clip(r, dir_ver):
    rev, _ = milo.revision(r)
    if rev < 0x10:
        raise ValueError(f"CharClip rev {rev} not supported")
    c = {"clip_rev": rev}
    c.update(milo.object_fields(r, dir_ver))
    if rev < 0x12:
        r.i32(), r.i32()
    c["fps"] = r.f32()
    c["flags"] = r.i32()
    c["play_flags"] = r.i32()
    c["range"] = r.f32()
    c["relative"] = r.sym()
    c["old_ver"] = r.i32()
    c["do_not_compress"] = r.u8()
    r.i32()  # transitions' byte size
    trans = []
    for _ in range(r.i32()):
        nm = r.sym()
        k = r.i32()
        trans.append((nm, [r.floats(2) for _ in range(k)]))
    c["transitions"] = trans
    c["events"] = [(r.sym(), r.f32()) for _ in range(r.i32())]
    c["full"] = read_samples(r)
    c["one"] = read_samples(r)
    if rev > 0xE:
        c["zeros"] = [(r.sym(), r.f32()) for _ in range(r.i32())]
    if rev > 0x11:
        c["beat_track"] = [r.floats(2) for _ in range(r.i32())]
    if rev > 0x12:
        c["sync_anim"] = r.sym()
    return c


milo.PARSERS["CharClip"] = read_clip


# ---------------------------------------------------------------- math (row-vector Milo form)

def quat_to_mat(q):
    """Hmx quat (x, y, z, w) -> 3x3 Milo rotation (rows are the rotated axes)."""
    x, y, z, w = q / max(np.linalg.norm(q), 1e-12)
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)],
                     [2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)],
                     [2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)]])


def mat_to_quat(m):
    """Inverse of quat_to_mat (m orthonormal)."""
    t = m.T  # column-vector form
    tr = np.trace(t)
    if tr > 0:
        s = np.sqrt(tr + 1.0) * 2
        q = [(t[2, 1] - t[1, 2]) / s, (t[0, 2] - t[2, 0]) / s, (t[1, 0] - t[0, 1]) / s, 0.25 * s]
    else:
        i = int(np.argmax(np.diag(t)))
        j, k = (i + 1) % 3, (i + 2) % 3
        s = np.sqrt(1.0 + t[i, i] - t[j, j] - t[k, k]) * 2
        q = [0.0] * 4
        q[i] = 0.25 * s
        q[j] = (t[j, i] + t[i, j]) / s
        q[k] = (t[k, i] + t[i, k]) / s
        q[3] = (t[k, j] - t[j, k]) / s
    return np.array(q)


def rot_axis(axis, a):
    """The game's Matrix3::RotateAboutX/Y/Z(a), row form. RotateAboutZ is written so that
    GetZAngle (-atan2(m.y.x, m.y.y)) reads the angle back, as GetXAngle/GetYAngle do for X/Y
    (the decomp's RotateAboutZ has the sign of s flipped against GetZAngle; checked against
    RB3's rest skeleton, see verify.py)."""
    c, s = np.cos(a), np.sin(a)
    if axis == 0:
        return np.array([[1, 0, 0], [0, c, s], [0, -s, c]])
    if axis == 1:
        return np.array([[c, 0, -s], [0, 1, 0], [s, 0, c]])
    return np.array([[c, s, 0], [-s, c, 0], [0, 0, 1]])


def get_angle(axis, m):
    if axis == 0:
        return np.arctan2(m[1, 2], m[1, 1])
    if axis == 1:
        return np.arctan2(-m[0, 2], m[2, 2])
    return -np.arctan2(m[1, 0], m[1, 1])


# ---------------------------------------------------------------- sampling

class Clip:
    def __init__(self, name, data):
        self.name = name
        self.d = data
        self.full, self.one = data["full"], data["one"]
        self.relative = data.get("relative") or ""

    @property
    def nframes(self):
        return max(1, self.full.nsamples, len(self.full.frames))

    def channels(self):
        return self.full.channels + self.one.channels

    def bones(self):
        return sorted({bone_of(c) for c in self.channels()})

    def sample_pos(self, frame):
        f = self.full
        if f.nsamples <= 1:
            return 0, 0.0
        if f.frames:
            fi = int(np.clip(frame, 0, len(f.frames) - 1))
            s = f.frames[fi]
        else:
            s = float(frame)
        s = float(np.clip(s, 0, f.nsamples - 1))
        i = min(int(np.floor(s)), f.nsamples - 2)
        return i, s - i

    def channel_values(self, frame):
        """{channel: value} at a frame (vec3 for pos/scale, quat for quat, float for rot*)."""
        out = {}
        i, t = self.sample_pos(frame)
        for smp, ii, tt in ((self.full, i, t), (self.one, 0, 0.0)):
            if smp.nsamples == 0:
                continue
            c = smp.counts

            def lerp(arr, k):
                a = arr[ii][k]
                if tt > 0 and ii + 1 < smp.nsamples:
                    b = arr[ii + 1][k]
                    if arr is smp.quat and np.dot(a, b) < 0:
                        b = -b
                    return (1 - tt) * a + tt * b
                return a

            for k, ch in enumerate(smp.channels[c[0]:c[1]]):
                out[ch] = lerp(smp.pos, k)
            for k, ch in enumerate(smp.channels[c[1]:c[2]]):
                out[ch] = lerp(smp.scale, k)
            for k, ch in enumerate(smp.channels[c[2]:c[3]]):
                out[ch] = lerp(smp.quat, k)
            for k, ch in enumerate(smp.channels[c[3]:c[6]]):
                out[ch] = float(lerp(smp.rot, k))
        return out


def load_clipset(path):
    d = milo.MiloDir(path)
    return {nm: Clip(nm, d.get(nm)) for nm in d.names("CharClip")}


def apply_channels(locals_, values, weight=1.0):
    """Pose bones' local 4x4 matrices from channel values, as PoseMeshes does (weight 1)."""
    out = dict(locals_)
    # order as the game: positions, quats, rotx/y/z, then scales
    for ch, v in values.items():
        b = bone_of(ch)
        if b not in out:
            continue
        t = channel_type(ch)
        m = out[b].copy()
        if t == 0:
            m[3, :3] = v
        elif t == 2:
            m[:3, :3] = quat_to_mat(np.asarray(v))
        elif t >= 3:
            m[:3, :3] = rot_axis(t - 3, v)
        out[b] = m
    for ch, v in values.items():
        b = bone_of(ch)
        if b in out and channel_type(ch) == 1:
            m = out[b].copy()
            sc = np.linalg.norm(m[:3, :3], axis=1)
            m[:3, :3] *= (np.asarray(v) / np.maximum(sc, 1e-9))[:, None]
            out[b] = m
    return out


def quat_mul(a, b):
    """Hamilton product a*b, (x, y, z, w)."""
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return np.array([aw * bx + ax * bw + ay * bz - az * by,
                     aw * by - ax * bz + ay * bw + az * bx,
                     aw * bz + ax * by - ay * bx + az * bw,
                     aw * bw - ax * bx - ay * by - az * bz])


def blend_relative(base_values, rel_list, order="base_first", extrapolate=False):
    """Face servo: identity + sum(w * relative) then rotated by Base. rel_list: [(values, w)].
    Positions and angles add; quats: sum of w * q over identity (0,0,0,1) * (1 - sum w),
    normalised, then composed with Base's quat. The game's CharBones::ScaleAddIdentity
    doesn't clamp 1 - sum w at 0; here it's clamped unless extrapolate (a sum past 1 then
    turns the channel further than its clips, about sum w times as far)."""
    acc = {}
    wsum = {}
    for vals, w in rel_list:
        for ch, v in vals.items():
            acc[ch] = acc.get(ch, 0) + w * np.asarray(v, dtype=np.float64)
            wsum[ch] = wsum.get(ch, 0) + w
    out = dict(base_values)
    for ch, v in acc.items():
        t = channel_type(ch)
        base = base_values.get(ch)
        if t == 2:
            q = v + np.array([0, 0, 0, 1.0]) * (1.0 - wsum[ch] if extrapolate else max(0.0, 1.0 - wsum[ch]))
            q = q / max(np.linalg.norm(q), 1e-9)
            if base is None:
                out[ch] = q
            else:
                out[ch] = quat_mul(base, q) if order == "base_first" else quat_mul(q, base)
        else:   # positions, scales, angles: additive deltas
            out[ch] = v + (base if base is not None else 0)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("milo")
    ap.add_argument("--clip")
    ap.add_argument("--dump", action="store_true")
    a = ap.parse_args()
    clips = load_clipset(a.milo)
    for nm, c in clips.items():
        if a.clip and nm != a.clip:
            continue
        qn = [np.linalg.norm(c.full.quat, axis=-1)] if c.full.quat.size else []
        qs = f" |q| {qn[0].min():.3f}..{qn[0].max():.3f}" if qn else ""
        print(f"{nm}: fps {c.d['fps']:.1f} frames {c.nframes} rel '{c.relative}' "
              f"full: {c.full.describe()}; one: {c.one.describe()}{qs}")
        if a.dump:
            for ch, v in c.channel_values(0).items():
                print(f"   {ch:36s} {np.round(v, 4)}")


if __name__ == "__main__":
    main()

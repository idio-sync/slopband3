"""The poses the check plays: RB3's own clips, sampled.

Each pose is (kind, clip id, frame, body channel values or None, face visemes, eye turn).
 - rest: the game's rest (deform + viseme Base, no clip): where the converted character
   already tears before anything animates.
 - body: char/main/anim/<instrument>/body/<gender>/gen/*.milo_xbox (16 clip sets per
   instrument: guitar (also bass), drum, keyboard, mic), a few clips per set, a few frames
   per clip; the dircut sets (camera-directed shots: kneels, jumps, duos) sampled too.
 - hand: char/main/anim/rigging/<instrument>/gen/*.milo_xbox (fret/strum/drum hand shapes)
   over a guitar/drum/keyboard body frame.
 - face: the gender's viseme set (visemes, expressions, Blink, Squint, Wide_eyed) at full
   weight over the face servo's Base, on a neutral mic pose.
 - eye: the eyes turned +-25 deg yaw, +-15 deg pitch (stand-in for the look-at).
"""
import glob
import os

import numpy as np

import rb3clip

ANIM = os.path.join(rb3clip.X_RB3, "char", "main", "anim")
INSTRUMENTS = ("guitar", "drum", "keyboard", "mic")


def spread(seq, n):
    seq = list(seq)
    if n <= 0 or len(seq) <= n:
        return seq
    idx = np.unique(np.round(np.linspace(0, len(seq) - 1, n)).astype(int))
    return [seq[i] for i in idx]


def frames_of(clip, n):
    return spread(range(clip.nframes), n)


class ClipCache:
    def __init__(self):
        self.sets = {}

    def get(self, path):
        if path not in self.sets:
            self.sets[path] = rb3clip.load_clipset(path)
        return self.sets[path]


def body_poses(gender, cache, sets_per_inst=16, clips_per_set=3, frames_per_clip=4,
               dircut_files=12, instruments=INSTRUMENTS):
    out = []
    for inst in instruments:
        files = sorted(glob.glob(os.path.join(ANIM, inst, "body", gender, "gen", "*.milo_xbox")))
        for f in spread(files, sets_per_inst):
            cs = cache.get(f)
            for nm in spread(sorted(cs), clips_per_set):
                c = cs[nm]
                for fr in frames_of(c, frames_per_clip):
                    cid = f"{inst}/{os.path.basename(f)[:-10]}/{nm}"
                    out.append(("body", cid, fr, c.channel_values(fr), (), None))
        dfiles = sorted(glob.glob(os.path.join(ANIM, inst, "dircut", gender, "gen", "*.milo_xbox")))
        for f in spread(dfiles, dircut_files):
            cs = cache.get(f)
            for nm in spread(sorted(cs), 1):
                c = cs[nm]
                for fr in frames_of(c, frames_per_clip):
                    cid = f"{inst}-dircut/{os.path.basename(f)[:-10]}/{nm}"
                    out.append(("body", cid, fr, c.channel_values(fr), (), None))
    return out


def base_body(gender, cache, inst):
    f = sorted(glob.glob(os.path.join(ANIM, inst, "body", gender, "gen", "*.milo_xbox")))[0]
    cs = cache.get(f)
    c = cs[sorted(cs)[0]]
    return c.channel_values(0)


def hand_poses(gender, cache, frames_per_clip=2):
    out = []
    for inst, body_inst in (("guitar", "guitar"), ("drum", "drum"), ("keyboard", "keyboard")):
        base = base_body(gender, cache, body_inst)
        for f in sorted(glob.glob(os.path.join(ANIM, "rigging", inst, "gen", "*.milo_xbox"))):
            stem = os.path.basename(f)[:-10]
            if stem.endswith("_female") and gender != "female":
                continue
            if inst == "guitar" and stem == "fret_left" and gender == "female" and \
                    os.path.exists(f.replace("fret_left", "fret_left_female")):
                continue
            cs = cache.get(f)
            for nm in sorted(cs):
                c = cs[nm]
                for fr in frames_of(c, frames_per_clip):
                    vals = dict(base)
                    vals.update(c.channel_values(fr))
                    out.append(("hand", f"rigging-{inst}/{stem}/{nm}", fr, vals, (), None))
    return out


def face_poses(gender, cache, rig, frames_per_clip=2):
    vs = rig.visemes(gender)
    base = base_body(gender, cache, "mic")
    out = []
    for nm in sorted(vs):
        if nm == "Base" or nm.startswith("test_"):
            continue
        c = vs[nm]
        for fr in spread(range(c.nframes), frames_per_clip) if c.nframes > 1 else [0]:
            out.append(("face", f"viseme/{nm}", fr, base, ((nm, fr, 1.0),), None))
    return out


def eye_poses(gender, cache):
    base = base_body(gender, cache, "mic")
    out = []
    for yaw, pitch in ((25, 0), (-25, 0), (0, 15), (0, -15)):
        out.append(("eye", f"eyes/yaw{yaw:+d}_pitch{pitch:+d}", 0, base, (), (yaw, pitch)))
    return out


def all_poses(gender, rig, cache=None, quick=False):
    cache = cache or ClipCache()
    poses = [("rest", "rest/game_rest", 0, None, (), None)]
    if quick:
        poses += body_poses(gender, cache, sets_per_inst=4, clips_per_set=2, frames_per_clip=3, dircut_files=3)
        poses += hand_poses(gender, cache, frames_per_clip=1)[::3]
        poses += face_poses(gender, cache, rig, frames_per_clip=1)[::2]
    else:
        poses += body_poses(gender, cache)
        poses += hand_poses(gender, cache)
        poses += face_poses(gender, cache, rig)
    poses += eye_poses(gender, cache)
    return poses

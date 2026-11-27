"""A converted character's own bone lengths, for band3 to pose it with (the ".lengths" sidecar).

The game poses every character on RB3's bone lengths (the gender's deform clip), while the GH
converters' bind keeps the GH body's: the mesh is pulled between the two (tears at shoulders,
collars, knees). RB3's body clips only turn the limb joints (their channels are rotations; the
pelvis alone gets a position), so giving the skeleton the character's own joint offsets keeps
the clips working while the joints stay where the mesh was bound.

Each joint's own offset is its bind position relative to its RB3 parent, in the parent's bind
frame: t = (p_joint - p_parent) @ inverse(R_parent). With those as the local translations,
a clip's rotations carry each joint exactly as the bind's parent frame would, so the bind is
reproduced up to the clip's rotation at every joint. bone_pelvis's is its bind position (the
character's root frame), whose height the game's pelvis_height.ikscale (CharIKScale) uses to
scale the clips' pelvis heights.

Sidecar: char/main/custom/characters/gen/<prefab>.lengths beside the milo, plain text:

    # comment lines
    band3-lengths 1
    bone_pelvis.mesh 0.0123 1.6200 38.4000
    bone_spine1.mesh 3.1000 0.0000 0.0100
    ...

one joint per line, its local translation x y z (inches, Milo axes), and optionally a
"blink_scale <s>" line (BLINK_SCALE below). band3
(src/Hooks/custom_characters.cpp) sets them after the game's deform and before
CharIKScale::CaptureAfter / CharIKHand::MeasureLengths, so the pelvis height scale and the
hand IK use the character's own lengths.

usage: python -I lengths.py <prefab.glb> <out.lengths> [--set full|partial]
"""
import argparse
import os
import sys

import numpy as np

SIDES = ("L", "R")


def b(short):
    return f"bone_{short}.mesh"


# Joints that get their own offset: the body (no face, no fingers: the hand fit already binds
# the fingers at RB3's offsets from the hand, and the face joints sit at RB3's offsets from the
# head joint by design).
FULL = ([b(s) for s in ("pelvis", "spine1", "spine2", "spine3", "neck", "head")]
        + [b(f"{s}-{j}") for s in SIDES for j in (
            "clavicle", "upperArm", "upperTwist1", "upperTwist2", "foreArm", "foreTwist1",
            "foreTwist2", "hand", "thigh", "knee", "ankle", "toe")])
# GH lengths only across the shoulders and upper arms: the clavicles' place on the chest, the
# clavicle and the upper arm (the forearm joint's offset), and the upper-arm twists
PARTIAL = [b(f"{s}-{j}") for s in SIDES for j in ("clavicle", "upperArm", "upperTwist1", "upperTwist2",
                                                   "foreArm")]
SETS = {"full": FULL, "partial": PARTIAL}
MAGIC = "band3-lengths 1"
EXT = ".lengths"
# "blink_scale <s>": band3 adds the Blink viseme at s times the blink weight for this character
# (the lids turn about s times as far: RB3's female blink is too short for GH2's women's lids);
# written only when s != 1, so other sidecars stay as they were
BLINK_SCALE = "blink_scale"


def orthonormal_rot(m):
    r = np.asarray(m, float)[:3, :3]
    u, _, vt = np.linalg.svd(r)
    return u @ vt


def parent_fn(skel):
    """joint -> its RB3 parent joint (None for the root) from a gh2gltf.Skeleton or a
    ghcheck rig.Rig (both have .parent; the Skeleton's names the scene for the root)."""
    have = getattr(skel, "world", None) or getattr(skel, "rest")
    return lambda j: skel.parent.get(j) if skel.parent.get(j) in have else None


def virtual_bind(j, worlds, parent_of, rest_worlds):
    """A joint the bind doesn't have (bone_head_nod, head's RB3 parent): carried rigidly by
    its nearest bound ancestor at its RB3 rest offset, as the game keeps it (its own local
    isn't changed)."""
    a = parent_of(j)
    while a is not None and a not in worlds:
        a = parent_of(a)
    if a is None or j not in rest_worlds or a not in rest_worlds:
        return None
    rel = np.asarray(rest_worlds[j], float) @ np.linalg.inv(np.asarray(rest_worlds[a], float))
    return rel @ np.asarray(worlds[a], float)


def local_translations(worlds, parent_of, joints=FULL, rest_worlds=None):
    """{joint: (x, y, z)} for the joints in `joints` that have a bind world (bone_pelvis: its
    bind position). worlds: {joint: 4x4 row-vector bind world}; parent_of: joint -> RB3
    parent or None; rest_worlds: the game's rest worlds, for a parent the bind lacks."""
    out = {}
    for j in joints:
        if j not in worlds:
            continue
        p = parent_of(j)
        pos = np.asarray(worlds[j], float)[3, :3]
        if p is None:
            out[j] = pos.copy()
            continue
        pw = worlds.get(p)
        if pw is None and rest_worlds is not None:
            pw = virtual_bind(p, worlds, parent_of, rest_worlds)
        if pw is None:
            continue
        pw = np.asarray(pw, float)
        out[j] = (pos - pw[3, :3]) @ np.linalg.inv(orthonormal_rot(pw))
    return out


def text(locals_, note="", blink_scale=None):
    lines = [f"# {note}"] if note else []
    lines.append("# joint local translation (x y z, inches) in its RB3 parent's frame: tools/gh2/lengths.py")
    lines.append(MAGIC)
    if blink_scale is not None and blink_scale != 1.0:
        lines.append(f"{BLINK_SCALE} {blink_scale:.4f}")
    for j, t in locals_.items():
        lines.append(f"{j} {t[0]:.4f} {t[1]:.4f} {t[2]:.4f}")
    return "\n".join(lines) + "\n"


def write(path, locals_, note="", blink_scale=None):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text(locals_, note, blink_scale))
    return path


def read_blink_scale(path):
    """The sidecar's blink_scale (1.0 without one; band3 takes the first such line)."""
    seen_magic = False
    with open(path, encoding="utf-8") as f:
        for line in f:
            s = line.strip()
            if not s or s.startswith("#"):
                continue
            if not seen_magic:
                if s != MAGIC:
                    raise ValueError(f"{path}: not a {MAGIC!r} file")
                seen_magic = True
                continue
            parts = s.split()
            if len(parts) == 2 and parts[0] == BLINK_SCALE:
                return float(parts[1])
    return 1.0


def read(path):
    """{joint: np.array(3)} from a sidecar (the same rules band3 applies: the magic line first,
    then `name x y z` lines; anything else is skipped)."""
    out = {}
    seen_magic = False
    with open(path, encoding="utf-8") as f:
        for line in f:
            s = line.strip()
            if not s or s.startswith("#"):
                continue
            if not seen_magic:
                if s != MAGIC:
                    raise ValueError(f"{path}: not a {MAGIC!r} file")
                seen_magic = True
                continue
            parts = s.split()
            if len(parts) != 4:
                continue
            try:
                v = np.array([float(x) for x in parts[1:]])
            except ValueError:
                continue
            if np.all(np.isfinite(v)):
                out[parts[0]] = v
    return out


def glb_worlds(glb):
    """The bind's joint worlds from a converter's glb (its skin's joint nodes, composed)."""
    import importlib.util
    # by path: tools/ghcheck has a render.py of its own
    spec = importlib.util.spec_from_file_location(
        "gh2_render", os.path.join(os.path.dirname(os.path.abspath(__file__)), "render.py"))
    render = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(render)
    js, _ = render.load_glb(glb)
    worlds, _ = render.world_matrices(js)
    names = {}
    for skin in js.get("skins", []):
        for i in skin["joints"]:
            names[js["nodes"][i]["name"]] = worlds[i]
    return names


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("glb")
    ap.add_argument("out")
    ap.add_argument("--set", choices=sorted(SETS), default="full")
    ap.add_argument("--skeleton", help="RB3's skeleton.milo_xbox (parents)")
    ap.add_argument("--gender", choices=("male", "female"), default="male", help="the game rest's")
    a = ap.parse_args()
    here = os.path.dirname(os.path.abspath(__file__))
    sys.path.insert(0, here)
    import gh2gltf
    skel = gh2gltf.Skeleton(a.skeleton or gh2gltf.DEFAULT_SKELETON, a.gender)
    loc = local_translations(glb_worlds(a.glb), parent_fn(skel), SETS[a.set], skel.world)
    write(a.out, loc, f"{os.path.basename(a.glb)}, {a.set} set")
    print(f"{len(loc)} joints -> {a.out}")


if __name__ == "__main__":
    main()

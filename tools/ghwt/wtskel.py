"""Guitar Hero World Tour (Xbox 360) skeletons: GH3's .ske format, in ZONES/global.pak.

usage: wtskel.py [<skeleton, e.g. gh_rocker_male_ozzy | talent name>] [--global <global.pak.xen>]
       (no name: lists the skeletons)

GHWT keeps every character skeleton in DATA/COMPRESSED/ZONES/global.pak.xen + global.pab.xen
(54 .ske there; the rest are props and venue rigs). The .ske layout is GH3's (tools/gh3/skeleton.py
reads it unchanged): u16 1, u16 0x30, u16 file size, u16 bone count, then the same eight tables.

Characters: GH_Rocker_Male / GH_Rocker_Female (the Create-A-Rocker bodies), one per talent
(GH_Rocker_Male_Ozzy, _Billy, _Jimi, _Ted, _Travis, _Zakk, _Sting, _Rockbot,
GH_Rocker_Female_Hayley) and drummer variants (GH_Rocker_Male/Female_Drummer, _Travis_Drummer,
_Billy_Drummer, _Rockbot_Drummer): all 128 bones, same keys and order. The body joints (0-62)
are identical in every rocker skeleton; the 30 face bones, the accessory bones (ACC_Head_01..09,
ACC_Torso_01..04, ACC_Legs_01..04) and their parents differ per talent; drummers move the
instrument bones. pak entries name these by their short name key (`GH_Rocker_Male_Ozzy`); the
dbg pak lists the full keys as `..._original`. Also there: Face_deform and GH_Male_Deform (78
bones: the Create-A-Rocker face and body sliders' Trans/Scale/Rot bones), gh3_ped(_skinny),
gh4_camera, gh_buffalo and the encore props.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "gh3"))
import skeleton as gh3skel  # noqa: E402
import wtpak  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_GLOBAL = rb_imports.path(r"extract\x_ghwt\DATA\COMPRESSED\ZONES\global.pak.xen")

# talent model (MODELS/TALENT/<name>.skin.xen) -> its skeleton's short name
TALENT_SKELETON = {
    "billy": "GH_Rocker_Male_Billy",
    "hayleywilliams": "GH_Rocker_Female_Hayley",
    "jimi": "GH_Rocker_Male_Jimi",
    "ozzy": "GH_Rocker_Male_Ozzy",
    "rockbot": "GH_Rocker_Male_Rockbot",
    "skeleton": "GH_Rocker_Male",       # no skeleton of its own (GHWT_FORMAT_NOTES.md, "Talent")
    "sting": "GH_Rocker_Male_Sting",
    "tednugent": "GH_Rocker_Male_Ted",
    "travisbarker": "GH_Rocker_Male_Travis",
    "zakkwylde": "GH_Rocker_Male_Zakk",
}

Skeleton = gh3skel.Skeleton
points_to_milo = gh3skel.points_to_milo
dirs_to_milo = gh3skel.dirs_to_milo

_paks = {}


def _pak(path):
    if path not in _paks:
        _paks[path] = wtpak.Pak(path)
    return _paks[path]


def skeletons(global_pak=DEFAULT_GLOBAL):
    """[(entry, short-name key)] of every .ske in the pak."""
    return [(e, e.name) for e in _pak(global_pak).entries if e.ext() == ".ske"]


def load(global_pak=DEFAULT_GLOBAL, name="GH_Rocker_Male"):
    """A skeleton by its short name (case-insensitive) or a talent's name."""
    name = TALENT_SKELETON.get(name.lower(), name)
    k = wtpak.qbkey(name)
    if os.path.isfile(global_pak):
        for e in _pak(global_pak).entries:
            if e.ext() == ".ske" and k in (e.name, e.full):
                return Skeleton(e.data, name)
    # Guitar Hero 5 / Warriors of Rock / Band Hero keep the rocker skeletons elsewhere
    # (games.unpack_g5 writes them inflated to DATA/COMPRESSED/SKELETONS beside ZONES)
    loose = os.path.join(os.path.dirname(os.path.dirname(global_pak)), "SKELETONS", name.lower() + ".ske.xen")
    if os.path.isfile(loose):
        with open(loose, "rb") as f:
            return Skeleton(f.read(), name)
    raise KeyError(f"skeleton {name} not in {global_pak}")


def main():
    import names as nm
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    gp = sys.argv[sys.argv.index("--global") + 1] if "--global" in sys.argv else DEFAULT_GLOBAL
    if "--global" in sys.argv:
        args = [a for a in args if a != gp]
    n = nm.load()
    if not args:
        for e, k in skeletons(gp):
            s = Skeleton(e.data)
            print(f"{k:08x} {n.get(k, ''):34s} {s.n:4d} bones  ({n.get(e.full, '')})")
        return
    sk = load(gp, args[0])
    for i in range(sk.n):
        p = sk.milo_pos(i)
        par = sk.parent[i]
        print(f"{i:3d} {sk.keys[i]:08x} {n.get(sk.keys[i], ''):28s} parent {par:3d} "
              f"milo ({p[0]:7.2f} {p[1]:7.2f} {p[2]:7.2f}) mirror {sk.mirror[i]} flag {sk.flags[i]}")


if __name__ == "__main__":
    main()

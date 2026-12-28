"""Extract the Guitar Hero World Tour files the character pipeline needs from a GoD copy.

usage: extract.py [--god <GoD .data>] [--out <dir>] [--car] [extra glob ...]

Pulls the ten talent models (MODELS/TALENT/*.skin.xen + .tex.xen), the skeletons
(ZONES/global.pak + .pab), the shared character textures (PAK/global_model_tex.pak), the QB
scripts (PAK/qb.pak + .pab: the talents' skeleton assignments), the debug names (PAK/dbg.pak)
and the shader library. --car adds the Create-A-Rocker bodies and part paks (MODELS/CAR/*,
DATA/PAK/CAS/*, PAK/cas_*; ~600 MB). Paths are matched case-insensitively (tools/gh3/extract.py).
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "gh3"))
import extract as gh3extract  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_GOD = rb_imports.path(r"Guitar Hero World Tour\4156081A\00007000"
                               r"\C6748DA8162BF8D77AE7.data")
DEFAULT_OUT = rb_imports.path(r"extract\x_ghwt")

PATTERNS = [
    "data/compressed/models/talent/*",
    "data/compressed/zones/global.pa?.xen",
    "data/compressed/pak/global_model_tex.pak.xen",
    "data/compressed/pak/qb.pa?.xen",
    "data/compressed/pak/dbg.pak.xen",
    "data/fxfiles/materiallibrary.bin.xen",
]
CAR = [
    "data/compressed/models/car/*",
    "data/pak/cas/*",
    "data/compressed/pak/cas_*",
]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--god", default=DEFAULT_GOD)
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--car", action="store_true")
    ap.add_argument("extra", nargs="*", help="more globs (lower case, full disc path)")
    a = ap.parse_args()
    gh3extract.extract(a.god, a.out, PATTERNS + (CAR if a.car else []) + [e.lower() for e in a.extra])


if __name__ == "__main__":
    main()

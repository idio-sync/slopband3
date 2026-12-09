"""Extract the Guitar Hero III files the character pipeline needs from a GoD copy.

usage: extract.py [--god <GoD .data dir>] [--out <dir>] [--all-paks] [extra glob ...]

GH3's 360 disc keeps loose files (no ARK): the character paks are
DATA/COMPRESSED/PAK/<Name>[_<outfit>][_color<n>][_anims].pak.xen. By default this pulls every
pak of the playable roster and the extra character paks (see GH3_FORMAT_NOTES.md), plus the
QB script paks (qb*.pak.xen / .pab.xen, which hold the character and colour definitions).
Paths are matched case-insensitively, as the disc mixes "Axel_1_color2" and "axel_1".
"""
import argparse
import fnmatch
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "gh2"))
import godfs  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_GOD = rb_imports.path(r"Guitar Hero III (GOD)\Guitar Hero III"
                               r"\415607F7\00007000\F49343C0BB4A0BB57CA9.data")
DEFAULT_OUT = rb_imports.path(r"extract\x_gh3")

CHARACTERS = ["axel", "casey", "izzy", "johnny", "judy", "lars", "midori", "xavier",
              "slash", "morello", "ripper", "rockgod", "satan", "boneman", "skeleton",
              "bassist", "drummer", "singer"]


def patterns(all_paks=False):
    if all_paks:
        return ["data/compressed/pak/*"]
    pats = [f"data/compressed/pak/{c}_*.pak.xen" for c in CHARACTERS]
    pats += [f"data/compressed/pak/{c}.pak.xen" for c in CHARACTERS]
    pats += ["data/compressed/pak/qb*.pa?.xen", "data/compressed/pak/dbg*.pa?.xen",
             "data/compressed/pak/perm_anims.pak.xen", "data/compressed/zones/global.pa?.xen"]
    return pats


def extract(god, out, pats):
    s = godfs.GodStream(god)
    root, rsize = godfs.find_volume(s)
    out_abs = os.path.abspath(out)
    count = total = 0
    for path, start, n in sorted(godfs.walk(s, root, rsize)):
        low = path.lower()
        if not any(fnmatch.fnmatchcase(low, p) for p in pats):
            continue
        parts = path.split("/")
        if any(p in ("", ".", "..") or ":" in p for p in parts):
            print("skipping odd path", repr(path))
            continue
        dst = os.path.join(out_abs, *parts)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "wb") as f:
            off, left = start * godfs.SECTOR, n
            while left:
                k = min(left, 1 << 22)
                f.write(s.read(off, k))
                off += k
                left -= k
        count += 1
        total += n
    print(f"extracted {count} files ({total / 1e6:.0f} MB) to {out_abs}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--god", default=DEFAULT_GOD)
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--all-paks", action="store_true")
    ap.add_argument("extra", nargs="*", help="more globs (lower case, full disc path)")
    a = ap.parse_args()
    extract(a.god, a.out, patterns(a.all_paks) + [e.lower() for e in a.extra])


if __name__ == "__main__":
    main()

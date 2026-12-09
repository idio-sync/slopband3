"""Extract the Guitar Hero II files the character pipeline needs from a GoD copy.

usage: extract.py [--god <GoD .data dir>] [--out <dir>] [extra glob ...]

Pulls char/<outfit dirs>/**, char/shared/**, ui/image/ng/gen/photo_* and ui/eng/**
straight out of the ARK inside the GoD (no intermediate ark files).
"""
import argparse
import fnmatch
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import arkhdr  # noqa: E402
import arklist  # noqa: E402
import godfs  # noqa: E402

OUTFITS = ["metal1", "metal2", "punk1", "punk2", "glam1", "glam2", "goth1", "goth2",
           "rock1", "rock2", "alterna1", "alterna2", "deathmetal1", "deathmetal2",
           "funk1", "rockabill1", "rockabill2", "classic", "grim"]

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_GOD = rb_imports.path(r"Guitar Hero II (GOD)\Guitar Hero II"
                               r"\415607E7\00007000\D9AFCCCEC6CB9CE6B84C.data")
DEFAULT_OUT = rb_imports.path(r"extract\x_gh2")


def patterns():
    pats = [f"char/{d}/*" for d in OUTFITS]
    pats += ["char/shared/*", "ui/image/ng/gen/photo_*", "ui/eng/*"]
    return pats


def extract(god, out, pats):
    s = godfs.GodStream(god)
    root, rsize = godfs.find_volume(s)
    files = {p: (start, n) for p, start, n in godfs.walk(s, root, rsize)}
    hdr = next(p for p in files if p.startswith("gen/") and p.endswith(".hdr"))
    start, n = files[hdr]
    ver, sizes, _, entries, _ = arklist.parse(arkhdr.decrypt(s.read(start * godfs.SECTOR, n)))
    arks = sorted(p for p in files if p.startswith("gen/") and p.endswith(".ark"))
    bases, acc = [], 0
    for sz in sizes or [files[a][1] for a in arks]:
        bases.append(acc)
        acc += sz
    count = 0
    out_abs = os.path.abspath(out)
    for off, size, _, path in entries:
        if not any(fnmatch.fnmatch(path, pat) for pat in pats):
            continue
        parts = path.split("/")
        if any(p in ("", ".", "..") or ":" in p for p in parts):
            print("skipping odd path", repr(path))
            continue
        i = max(k for k, b in enumerate(bases) if b <= off)
        data = s.read(files[arks[i]][0] * godfs.SECTOR + off - bases[i], size)
        dst = os.path.join(out_abs, *parts)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "wb") as f:
            f.write(data)
        count += 1
    print(f"ARK v{ver}: extracted {count} files to {out_abs}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--god", default=DEFAULT_GOD)
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("extra", nargs="*")
    a = ap.parse_args()
    extract(a.god, a.out, patterns() + a.extra)


if __name__ == "__main__":
    main()

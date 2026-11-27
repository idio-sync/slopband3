"""Characters, outfits and instruments in each game's ARK listing (and Deluxe's patch).

usage: charsurvey.py <dir with rb1_ark.txt, rb2_ark.txt, rb3_ark.txt, dx_ark.txt> [--depth N]
Counts char/ files (and .milo scenes) per folder, to depth N (default 3).
"""
import collections
import os
import sys


def paths(f):
    out = []
    for line in open(f, encoding="utf-8", errors="replace"):
        if line.startswith("#") or not line.strip():
            continue
        parts = line.split(None, 3)
        out.append(parts[3].strip() if len(parts) == 4 else parts[-1])
    return out


def main():
    root = sys.argv[1]
    depth = int(sys.argv[sys.argv.index("--depth") + 1]) if "--depth" in sys.argv else 3
    for g in ("rb1", "rb2", "rb3", "dx"):
        ps = [p for p in paths(os.path.join(root, f"{g}_ark.txt")) if p.startswith("char/")]
        c = collections.Counter("/".join(p.split("/")[:depth]) for p in ps if p.endswith(".milo_xbox"))
        print(f"\n## {g}: {len(ps)} char files, {sum(c.values())} scenes")
        for k, n in sorted(c.items()):
            print(f"   {n:5d}  {k}")


if __name__ == "__main__":
    main()

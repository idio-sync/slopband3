"""Extract ARK entries straight out of a GoD copy, no intermediate ark files.

usage: godark.py <god .data dir> <out dir> <glob...>
"""
import fnmatch
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import arkhdr  # noqa: E402
import arklist  # noqa: E402
import godfs  # noqa: E402

SECTOR = godfs.SECTOR


def main():
    god, out, pats = sys.argv[1], sys.argv[2], sys.argv[3:]
    s = godfs.GodStream(god)
    root, rsize = godfs.find_volume(s)
    files = {p: (start, n) for p, start, n in godfs.walk(s, root, rsize)}
    hdr = next(p for p in files if p.startswith("gen/") and p.endswith(".hdr"))
    start, n = files[hdr]
    dec = arkhdr.decrypt(s.read(start * SECTOR, n))
    ver, sizes, names, entries, _ = arklist.parse(dec)
    arks = sorted(p for p in files if p.startswith("gen/") and p.endswith(".ark"))
    bases, acc = [], 0
    for sz in sizes:
        bases.append(acc)
        acc += sz
    count = 0
    for off, size, _, path in entries:
        if not any(fnmatch.fnmatch(path, pat) for pat in pats):
            continue
        i = max(k for k, b in enumerate(bases) if b <= off)
        ark_start = files[arks[i]][0] * SECTOR
        data = s.read(ark_start + off - bases[i], size)
        dst = os.path.join(out, *path.split("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        open(dst, "wb").write(data)
        count += 1
    print(f"extracted {count} files")


if __name__ == "__main__":
    main()

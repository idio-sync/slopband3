"""QB key -> name, from GHWT's own debug pak (DATA/COMPRESSED/PAK/dbg.pak.xen).

usage: names.py [<dbg.pak.xen>] [--out <names.txt>]

GHWT's dbg.pak holds 2680 .dbg text files (`[Checksums]` sections of `0x<key> <name>` lines),
about 97,000 names in all: file paths, QB symbols and, unlike GH3's, the skeletons' bone names.
The list is built from the user's own disc at run time and cached outside the repo (the work
folder), never committed.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import wtpak  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_DBG = rb_imports.path(r"extract\x_ghwt\DATA\COMPRESSED\PAK\dbg.pak.xen")
DEFAULT_CACHE = rb_imports.path(r"ghwt-work\ghwt_names.txt")
LINE = re.compile(r"0x([0-9a-fA-F]{8})\s+(\S[^\r\n]*)")


def from_dbg(path=DEFAULT_DBG):
    """Names whose QB key checks out win; otherwise the first seen (the dbg files also list
    keys under names that don't hash to them, e.g. `GH_Rocker_Male_Ozzy_original` for the key of
    `c:/gh4/data/skeletons/gh_rocker_male_ozzy.ske.xen`)."""
    out, verified = {}, set()
    for e in wtpak.Pak(path).entries:
        for m in LINE.finditer(e.data.decode("latin-1")):
            k, v = int(m.group(1), 16), m.group(2).strip()
            if k in verified:
                continue
            if qbkey_ok(k, v):
                out[k] = v
                verified.add(k)
            else:
                out.setdefault(k, v)
    return out


def qbkey_ok(k, v):
    try:
        return wtpak.qbkey(v) == k
    except UnicodeEncodeError:
        return False


def load(path=DEFAULT_CACHE, dbg=DEFAULT_DBG):
    """The cached list, built from the dbg pak first if it isn't there yet. {} when neither is."""
    if path and os.path.isfile(path):
        out = {}
        with open(path, encoding="latin-1") as f:
            for line in f:
                k, _, v = line.rstrip("\n").partition(" ")
                if k.startswith("0x"):
                    out[int(k, 16)] = v
        return out
    if not os.path.isfile(dbg):
        return {}
    out = from_dbg(dbg)
    if path:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="latin-1") as f:
            for k, v in sorted(out.items()):
                f.write(f"0x{k:08x} {v}\n")
    return out


def main():
    dbg = sys.argv[1] if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else DEFAULT_DBG
    out = sys.argv[sys.argv.index("--out") + 1] if "--out" in sys.argv else DEFAULT_CACHE
    if os.path.isfile(out):
        os.remove(out)
    n = load(out, dbg)
    print(f"{len(n)} names to {out}")


if __name__ == "__main__":
    main()

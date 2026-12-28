"""Guitar Hero III (Xbox 360) skeleton (.ske) reader.

usage: skeleton.py <global.pak.xen> <skeleton name, e.g. gh3_guitarist_axel> [--names <file>]

GH3 keeps every skeleton in DATA/COMPRESSED/ZONES/global.pak.xen (+ .pab), not in the
character paks: `gh3_guitarist_<name>[_2]` per guitarist outfit (axel, axel_2, casey, ...,
slash, morello, ripper, rockgod, satan), plus gh3_guitar, gh3_bassist, gh3_drummer,
gh3_singer_male / _female, gh3_ped. File names are found by hashing candidates (pak.qbkey).

Layout (big-endian):

    u16 version (1), u16 0x30, u32 bone count n, u32 0, u32 0
    0x10  u32 offsets: names, parents, mirror names, mirror indices, flags (n bytes),
          inverse bind matrices, local translations, local rotations
    names     n x u32 QB key of the bone name
    parents   n x u32 QB key of the parent (0 for the root)
    mirror    n x u32 QB key of the left/right twin (0 if none), then n x i32 its index
    flags     n bytes (0..10; looks like a LOD/priority level), padded
    ibm       n x 4x4 f32, row-vector convention (translation in the last row): the inverse
              of each bone's bind world matrix
    trans     n x vec4 local translation (x, y, z, 1)
    rot       n x vec4 local rotation quaternion (x, y, z, w)

Space: metres, Y up, the character facing +Z with its left at +X.
"""
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import pak  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_GLOBAL = rb_imports.path(r"extract\x_gh3\DATA\COMPRESSED\ZONES\global.pak.xen")
INCH = 1.0 / 0.0254

# GH3 (metres, Y up, facing +Z, left +X) -> Milo (inches, Z up, facing +Y, left -X):
# (x, y, z) -> (-x, z, y) * 39.37. A proper rotation (det +1) times a scale.
TO_MILO = np.array([[-1.0, 0.0, 0.0],
                    [0.0, 0.0, 1.0],
                    [0.0, 1.0, 0.0]])


def points_to_milo(p):
    return (np.asarray(p, dtype=np.float64) @ TO_MILO) * INCH


def dirs_to_milo(d):
    return np.asarray(d, dtype=np.float64) @ TO_MILO


def matrix_to_milo(m):
    """A GH3 row-vector world matrix to Milo space: rows are the bone's axes, then position."""
    out = np.eye(4)
    out[:3, :3] = TO_MILO.T @ m[:3, :3] @ TO_MILO
    out[3, :3] = points_to_milo(m[3, :3])
    return out


def find_skeleton_name(char_name):
    """`axel_1` -> gh3_guitarist_axel, `Axel_2_color3` -> gh3_guitarist_axel_2."""
    return skeleton_candidates(char_name)[0]


def skeleton_candidates(char_name):
    """Skeleton names to try for a character pak, best first. Band members use gh3_bassist,
    gh3_drummer, gh3_singer_male / _female; `BoneMan_<who>` (the skeleton
    costumes) try <who>'s guitarist skeleton; anything else falls back to the generic
    gh3_guitar (same 125 bones)."""
    base = char_name.lower().replace(".pak.xen", "")
    for suf in ("_color2", "_color3", "_color4", "_anims"):
        base = base.replace(suf, "")
    band = {"bassist": "gh3_bassist", "drummer": "gh3_drummer", "singer_male": "gh3_singer_male",
            "singer_brett": "gh3_singer_male", "singer_female": "gh3_singer_female"}
    if base in band:
        return [band[base], "gh3_guitar"]
    parts = base.split("_")
    if parts[0] == "boneman" and len(parts) > 1:
        parts = parts[1:]
    who = parts[0]
    outfit = parts[1] if len(parts) > 1 and parts[1].isdigit() else "1"
    first = f"gh3_guitarist_{who}" + ("" if outfit == "1" else f"_{outfit}")
    return [first, f"gh3_guitarist_{who}", "gh3_guitar"]


class Skeleton:
    def __init__(self, data, name=""):
        self.name = name
        # the count is the low half of the u32 at 4: GH3 leaves the high half 0, Guitar Hero:
        # Aerosmith puts 0x3760 there (meaning unknown)
        ver, _, _, n = struct.unpack_from(">HHHH", data, 0)
        if ver != 1:
            raise ValueError(f"skeleton version {ver}")
        o_names, o_par, o_mir, o_miri, o_flags, o_ibm, o_tr, o_rot = struct.unpack_from(">8I", data, 0x10)
        self.n = n
        self.keys = list(struct.unpack_from(f">{n}I", data, o_names))
        par = struct.unpack_from(f">{n}I", data, o_par)
        index = {k: i for i, k in enumerate(self.keys)}
        self.parent = [index.get(p, -1) if p else -1 for p in par]
        self.mirror = list(struct.unpack_from(f">{n}i", data, o_miri))
        self.flags = list(data[o_flags:o_flags + n])
        self.ibm = np.frombuffer(data, ">f4", n * 16, o_ibm).reshape(n, 4, 4).astype(np.float64)
        self.local_t = np.frombuffer(data, ">f4", n * 4, o_tr).reshape(n, 4)[:, :3].astype(np.float64)
        self.local_q = np.frombuffer(data, ">f4", n * 4, o_rot).reshape(n, 4).astype(np.float64)
        self.world = np.stack([np.linalg.inv(m) for m in self.ibm])     # GH3 space
        self.index = index

    def children(self, i):
        return [k for k, p in enumerate(self.parent) if p == i]

    def ancestors(self, i):
        out = []
        p = self.parent[i]
        while p >= 0:
            out.append(p)
            p = self.parent[p]
        return out

    def milo_world(self, i):
        return matrix_to_milo(self.world[i])

    def milo_pos(self, i):
        return points_to_milo(self.world[i][3, :3])


def load(global_pak=DEFAULT_GLOBAL, name="gh3_guitarist_axel"):
    pk = pak.Pak(global_pak)
    k = pak.qbkey(name)
    for e in pk.entries:
        if e.full == k and e.ext() == ".ske":
            return Skeleton(e.data, name)
    raise KeyError(f"skeleton {name} not in {global_pak}")


def load_names(path):
    """Optional QB-key -> name dictionary (lines `0x1234abcd name` or `name`), kept outside
    the repo; names given bare are hashed."""
    out = {}
    if not path or not os.path.isfile(path):
        return out
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split(None, 1)
            if parts[0].lower().startswith("0x") and len(parts) == 2:
                out[int(parts[0], 16)] = parts[1]
            else:
                out[pak.qbkey(line)] = line
    return out


def main():
    sk = load(sys.argv[1], sys.argv[2])
    names = load_names(sys.argv[sys.argv.index("--names") + 1]) if "--names" in sys.argv else {}
    for i in range(sk.n):
        p = sk.milo_pos(i)
        par = sk.parent[i]
        print(f"{i:3d} {sk.keys[i]:08x} {names.get(sk.keys[i], ''):26s} parent {par:3d} "
              f"milo ({p[0]:7.2f} {p[1]:7.2f} {p[2]:7.2f}) mirror {sk.mirror[i]}")


if __name__ == "__main__":
    main()

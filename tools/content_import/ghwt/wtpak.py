"""Guitar Hero World Tour (Xbox 360) pak reader: GH3's pak layout (tools/gh3/pak.py) inside CHNK.

usage: pak.py list <file.pak.xen> [--names <dbg names>]
       pak.py extract <file.pak.xen> <out dir>

Differences from GH3 (GHWT_FORMAT_NOTES.md, "Paks"):
- the .pak.xen / .pab.xen files are CHNK containers (chnk.py), or stored plain (small paks, and
  the .pak half of a .pak/.pab pair);
- with a .pab, the pab's bytes follow the pak's *header*, which runs to the first entry's data
  offset (0x1000-aligned: 0x2000 for ZONES/global.pak), not to the end of the stored file (the
  disc pads every file to 32 KB).
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
_GH = os.path.normpath(os.path.join(HERE, "..", "gh"))
if _GH not in sys.path:
    sys.path.insert(0, _GH)
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import chnk  # noqa: E402
import pak as gh3pak  # noqa: E402

qbkey = gh3pak.qbkey
Entry = gh3pak.Entry
EXT_NAME = gh3pak.EXT_NAME


def header_size(data):
    """The smallest absolute data offset in the table (where a .pab's bytes begin)."""
    p, low = 0, len(data)
    last = qbkey(".last")
    while p + 32 <= len(data):
        typ, off, size = struct.unpack_from(">3I", data, p)
        flags = struct.unpack_from(">I", data, p + 28)[0]
        if size:
            low = min(low, p + off)
        p += 32 + (0xA0 if flags & 0x20 else 0)
        if typ == last:
            break
    return low


def load(path):
    data = chnk.load(path)
    low = path.lower()
    if low.endswith(".pak.xen"):
        base = path[:-8]
        for c in (base + ".pab.xen", base + ".PAB.xen"):
            if os.path.isfile(c):
                data = data[:header_size(data)] + chnk.load(c)
                break
    return data


class Pak(gh3pak.Pak):
    def __init__(self, path):
        super().__init__(path, load(path))


def main():
    cmd, path = sys.argv[1], sys.argv[2]
    names = {}
    if "--names" in sys.argv:
        sys.path.insert(0, HERE)
        import names as nm
        names = nm.load(sys.argv[sys.argv.index("--names") + 1])
    elif cmd == "list":
        sys.path.insert(0, HERE)
        import names as nm
        names = nm.load()
    pk = Pak(path)
    if cmd == "list":
        for e in pk.entries:
            print(f"{e.index:4d} {e.ext():8s} off {e.offset:8x} size {e.size:8x} full {e.full:08x} "
                  f"name {e.name:08x} parent {e.parent:08x} flags {e.flags:x} "
                  f"{e.filename or names.get(e.full, '')}")
    elif cmd == "extract":
        out = sys.argv[3]
        os.makedirs(out, exist_ok=True)
        for e in pk.entries:
            fn = f"{e.index:03d}_{e.full:08x}{e.ext()}"
            with open(os.path.join(out, fn), "wb") as f:
                f.write(e.data)
        print(f"{len(pk.entries)} files to {out}")


if __name__ == "__main__":
    main()

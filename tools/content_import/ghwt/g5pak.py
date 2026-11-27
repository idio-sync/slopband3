"""Guitar Hero 5 / Warriors of Rock / Band Hero (Xbox 360) archive paks: DATA/PAK/ARCHIVE/*.pak.xen
with a .pab.xen beside it (cas_pieces: every Create-A-Rocker part and every whole-body character;
cas_globalarchive: the CAR bodies' shared heads).

usage: g5pak.py list <archive.pak.xen> [--names <names.txt>]
       g5pak.py extract <archive.pak.xen> <out dir> [--names <names.txt>] [--match <substring>]

The .pak is stored plain (no CHNK): a table of 32-byte big-endian entries,

    u32 type      QB key of the extension (".skin", ".tex", ".img", ...)
    u32 offset    of the entry's data in the .pab
    u32 stored    bytes in the .pab (0x800-aligned)
    u32 size      decompressed size
    u32 full      QB key of the full path (names from the disc's dbg.pak)
    u32 chunks    CHNK chunks in the stored data
    u32 first     the first chunk's stored length
    u32 flags     0x200

ending with a ".last" entry. Each entry's data is its own CHNK chain in the .pab (tools/ghwt/
chnk.py), so one file can be read without inflating the rest of a 500-600 MB pab. There are no
name/parent keys (World Tour's paks have them); a .skin's .tex has the same path with .tex.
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
EXT_NAME = gh3pak.EXT_NAME
LAST = qbkey(".last")


class Entry:
    __slots__ = ("index", "type", "offset", "stored", "size", "full", "chunks", "first", "flags",
                 "archive")

    def ext(self):
        return EXT_NAME.get(self.type, f"#{self.type:08x}")

    def read(self):
        return self.archive.read(self)

    def __repr__(self):
        return f"<{self.ext()} {self.full:08x} {self.size} bytes>"


def is_archive(b):
    """A plain table whose first entry's offset is 0 and flags 0x200 (a World Tour pak's first
    offset is the table length, relative to the entry)."""
    if len(b) < 32:
        return False
    _, off, stored, size, _, _, _, flags = struct.unpack_from(">8I", b, 0)
    return off == 0 and flags == 0x200 and 0 < stored <= size


class Archive:
    def __init__(self, path=None, *, pak_bytes=None, read_slice=None):
        self.path = path
        self._read_slice = read_slice
        if pak_bytes is not None:
            b = pak_bytes
            self.pab = None
        else:
            with open(path, "rb") as f:
                b = f.read()
            base = path[:-8] if path.lower().endswith(".pak.xen") else os.path.splitext(path)[0]
            self.pab = None
            for c in (base + ".pab.xen", base + ".PAB.xen"):
                if os.path.isfile(c):
                    self.pab = c
                    break
        self.entries = []
        p = 0
        while p + 32 <= len(b):
            e = Entry()
            (e.type, e.offset, e.stored, e.size, e.full, e.chunks, e.first,
             e.flags) = struct.unpack_from(">8I", b, p)
            if e.type == LAST:
                break
            e.index = len(self.entries)
            e.archive = self
            self.entries.append(e)
            p += 32
        self.by_full = {e.full: e for e in self.entries}

    def read(self, e):
        if self._read_slice is not None:
            raw = self._read_slice(e.offset, e.stored)
        else:
            with open(self.pab, "rb") as f:
                f.seek(e.offset)
                raw = f.read(e.stored)
        data = chnk.decompress(raw)
        if len(data) < e.size:
            raise ValueError(f"{e}: {len(data)} bytes after inflating")
        return data[:e.size]

    def get(self, name):
        """Entry by full path (any case, / or \\) or QB key."""
        k = name if isinstance(name, int) else qbkey(name.replace("/", "\\"))
        if k not in self.by_full and not isinstance(name, int):
            k = qbkey(name.replace("\\", "/"))
        return self.by_full.get(k)


def main():
    cmd, path = sys.argv[1], sys.argv[2]
    names = {}
    if "--names" in sys.argv:
        import names as nm
        names = nm.load(sys.argv[sys.argv.index("--names") + 1], None)
    match = sys.argv[sys.argv.index("--match") + 1].lower() if "--match" in sys.argv else ""
    a = Archive(path)
    if cmd == "list":
        for e in a.entries:
            nm_ = names.get(e.full, "")
            if match and match not in nm_.lower():
                continue
            print(f"{e.index:5d} {e.ext():6s} {e.offset:9x} {e.stored:8x} {e.size:8x} {e.full:08x} {nm_}")
    elif cmd == "extract":
        out = sys.argv[3]
        os.makedirs(out, exist_ok=True)
        n = 0
        for e in a.entries:
            nm_ = names.get(e.full, "")
            if match and match not in nm_.lower():
                continue
            fn = os.path.basename(nm_.replace("\\", "/")) if nm_ else f"{e.full:08x}{e.ext()}"
            with open(os.path.join(out, fn), "wb") as f:
                f.write(e.read())
            n += 1
        print(f"{n} files to {out}")


if __name__ == "__main__":
    main()

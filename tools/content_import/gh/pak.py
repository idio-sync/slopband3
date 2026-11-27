"""Guitar Hero III (Xbox 360) .pak.xen / .pab.xen reader.

usage: pak.py list <file.pak.xen> [--names <dbg dict>]
       pak.py extract <file.pak.xen> <out dir>

On the 360 disc every DATA/COMPRESSED/PAK/*.pak.xen (and .pab.xen) is one raw-deflate stream
(zlib wbits -15). Decompressed, a pak is a table of 32-byte big-endian entries:

    u32 type      QB key of the extension (".tex", ".skin", ".ska", ".qb", ...)
    u32 offset    from the start of this entry to the file's data
    u32 size
    u32 pak       QB key of the pak's own name (same in every entry)
    u32 full      QB key of the file's full name
    u32 name      QB key of the file's short name (no extension)
    u32 parent    QB key of the file this one belongs to (a .skin points at its .tex dict)
    u32 flags     0x20: a 0xA0-byte zero-padded file name follows the entry

The table ends with a ".last" entry. A .pak with a .pab beside it holds only the table; the
.pab's data follows the .pak's (decompressed) bytes, so offsets run on into the .pab.

QB keys are CRC-32 (reflected poly 0xEDB88320, init 0xFFFFFFFF, no final xor) of the
lower-cased string.
"""
import os
import struct
import sys
import zlib

KNOWN_EXT = [".tex", ".skin", ".ske", ".ska", ".qb", ".last", ".scn", ".img", ".col", ".mdl",
             ".rag", ".fam", ".fnv", ".pimg", ".dbg", ".cif", ".clt", ".nqb", ".pfx", ".mqb",
             ".shd", ".tvx", ".qs", ".qs.en", ".fnc", ".fnt", ".note", ".perm", ".stex",
             ".tex.xen", ".skin.xen", ".ske.xen", ".ska.xen", ".qb.xen", ".scn.xen",
             ".img.xen", ".col.xen"]


def qbkey(s):
    return (zlib.crc32(s.lower().encode("latin-1")) ^ 0xFFFFFFFF) & 0xFFFFFFFF


EXT_NAME = {qbkey(e): e for e in KNOWN_EXT}


def inflate(raw):
    """Raw deflate as on the disc; already-plain data passes through."""
    try:
        d = zlib.decompressobj(-15)
        out = d.decompress(raw) + d.flush()
        if d.eof:
            return out
    except zlib.error:
        pass
    return raw


def load(path):
    """Decompressed pak bytes, with the .pab's appended when there is one."""
    with open(path, "rb") as f:
        data = inflate(f.read())
    pab = None
    low = path.lower()
    if low.endswith(".pak.xen"):
        cand = path[:-8] + (".pab.xen" if path[-8:].islower() else ".PAB.xen")
        for c in (cand, path[:-8] + ".pab.xen"):
            if os.path.isfile(c):
                pab = c
                break
    if pab:
        with open(pab, "rb") as f:
            data += inflate(f.read())
    return data


class Entry:
    __slots__ = ("index", "type", "offset", "size", "pak", "full", "name", "parent", "flags",
                 "filename", "data")

    def ext(self):
        return EXT_NAME.get(self.type, f"#{self.type:08x}")

    def __repr__(self):
        nm = self.filename or f"{self.full:08x}"
        return f"<{self.ext()} {nm} {self.size} bytes>"


class Pak:
    def __init__(self, path, data=None):
        """`data`: the pak's decompressed bytes when the caller has them (GHWT's CHNK files)."""
        self.path = path
        self.data = load(path) if data is None else data
        self.entries = []
        p, i = 0, 0
        while p + 32 <= len(self.data):
            e = Entry()
            (e.type, off, e.size, e.pak, e.full, e.name, e.parent,
             e.flags) = struct.unpack_from(">8I", self.data, p)
            e.index = i
            e.offset = p + off
            e.filename = ""
            p += 32
            if e.flags & 0x20:
                e.filename = self.data[p:p + 0xA0].split(b"\0")[0].decode("latin-1")
                p += 0xA0
            if EXT_NAME.get(e.type) == ".last":
                break
            if e.offset + e.size > len(self.data):
                raise ValueError(f"entry {i} runs past the end ({e.offset:x}+{e.size:x})")
            e.data = self.data[e.offset:e.offset + e.size]
            self.entries.append(e)
            i += 1

    def by_ext(self, ext):
        k = qbkey(ext)
        return [e for e in self.entries if e.type == k]


def main():
    cmd, path = sys.argv[1], sys.argv[2]
    pk = Pak(path)
    if cmd == "list":
        for e in pk.entries:
            print(f"{e.index:4d} {e.ext():8s} off {e.offset:8x} size {e.size:8x} full {e.full:08x} "
                  f"name {e.name:08x} parent {e.parent:08x} flags {e.flags:x} {e.filename}")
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

"""Decompress a .milo_xbox and print its version and object table.

usage: miloinfo.py <file.milo_xbox> [--types]   (--types: type histogram only)
"""
import collections
import struct
import sys
import zlib


def decompress(buf):
    magic, start, nblk, _ = struct.unpack_from("<IIII", buf, 0)
    sizes = struct.unpack_from(f"<{nblk}I", buf, 16)
    out, p = bytearray(), start
    for raw in sizes:
        sz = raw & 0x00FFFFFF
        stored = magic == 0xCDBEDEAF and (raw & 0x01000000)
        blk = buf[p:p + sz]
        p += sz
        if stored:
            out += blk
            continue
        if magic == 0xCABEDEAF:            # uncompressed blocks
            out += blk
        elif magic == 0xCBBEDEAF:          # raw deflate
            out += zlib.decompress(blk, -15)
        elif magic == 0xCCBEDEAF:          # gzip
            out += zlib.decompress(blk, 31)
        elif magic == 0xCDBEDEAF:          # u32 inflated size + raw deflate (or stored)
            out += zlib.decompress(blk[4:], -15)
        else:
            raise SystemExit(f"unknown magic {magic:08x}")
    return magic, bytes(out)


class R:
    def __init__(self, b):
        self.b, self.p = b, 0

    def u32(self):
        v = struct.unpack_from(">I", self.b, self.p)[0]
        self.p += 4
        return v

    def s(self):
        n = self.u32()
        v = self.b[self.p:self.p + n].decode("latin-1")
        self.p += n
        return v


def main():
    buf = open(sys.argv[1], "rb").read()
    magic, d = decompress(buf)
    r = R(d)
    ver = r.u32()
    dtype, dname = r.s(), r.s()
    a, b2 = r.u32(), r.u32()
    n = r.u32()
    objs = [(r.s(), r.s()) for _ in range(n)]
    if "--revs" in sys.argv:
        # Object payloads follow the table, each ending in ADDEADDE; the dir's
        # own payload comes first.  First u32 of each payload = rev (alt<<16).
        chunks = d[r.p:].split(b"\xAD\xDE\xAD\xDE")
        revs = collections.defaultdict(set)
        dir_rev = struct.unpack_from(">I", chunks[0], 0)[0] if len(chunks[0]) >= 4 else None
        for (t, _), c in zip(objs, chunks[1:]):
            if len(c) >= 4:
                v = struct.unpack_from(">I", c, 0)[0]
                revs[t].add((v & 0xFFFF, v >> 16))
        print(f"milo v{ver} {dtype} dir-rev {dir_rev and (dir_rev & 0xFFFF, dir_rev >> 16)} objs {n} chunks {len(chunks)}")
        for t in sorted(revs):
            print(f"  {t:20s} " + " ".join(f"{a}/{b}" if b else str(a) for a, b in sorted(revs[t])))
        return
    if "--types" in sys.argv:
        c = collections.Counter(t for t, _ in objs)
        print(f"magic {magic:08x} milo v{ver} {dtype} '{dname}' objs {n}")
        print("  " + ", ".join(f"{t}:{k}" for t, k in sorted(c.items())))
        return
    print(f"magic {magic:08x} milo v{ver} {dtype} '{dname}' ({a},{b2}) objs {n} bytes {len(d)}")
    for t, nm in objs:
        print(f"  {t:20s} {nm}")


if __name__ == "__main__":
    main()

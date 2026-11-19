"""Read-only Games on Demand (GoD) + XDVDFS reader.

usage:
  godfs.py list    <god .data dir>
  godfs.py extract <god .data dir> <out dir> [glob ...]
"""
import fnmatch
import os
import struct
import sys

BLOCK = 0x1000
DATA_PER_SUB = 0xCC          # data blocks after each sub hash table
SUBS_PER_FILE = 0xCB         # sub hash tables per DataNNNN file
DATA_PER_FILE = DATA_PER_SUB * SUBS_PER_FILE
SECTOR = 0x800
MAGIC = b"MICROSOFT*XBOX*MEDIA"


class GodStream:
    def __init__(self, data_dir):
        names = sorted(n for n in os.listdir(data_dir) if n.startswith("Data"))
        self.files = [open(os.path.join(data_dir, n), "rb") for n in names]
        self.base = 0

    def _block(self, n):
        f = self.files[n // DATA_PER_FILE]
        r = n % DATA_PER_FILE
        sub, idx = divmod(r, DATA_PER_SUB)
        f.seek((2 + sub * (DATA_PER_SUB + 1) + idx) * BLOCK)
        return f.read(BLOCK)

    def read(self, off, size):
        off += self.base
        out = bytearray()
        while size > 0:
            b, o = divmod(off, BLOCK)
            chunk = self._block(b)[o:o + size]
            if not chunk:
                raise EOFError(hex(off))
            out += chunk
            off += len(chunk)
            size -= len(chunk)
        return bytes(out)


def find_volume(s):
    # Normally the GoD stream starts at the game partition; try a few known bases.
    for base in (0, 0xFD90000, 0x2080000, 0x18300000):
        s.base = 0
        try:
            if s.read(base + 32 * SECTOR, 20) == MAGIC:
                s.base = base
                return struct.unpack("<II", s.read(32 * SECTOR + 20, 8))
        except (EOFError, IndexError):
            pass
    raise SystemExit("no XDVDFS volume found")


def walk(s, sector, size, prefix=""):
    data = s.read(sector * SECTOR, size)
    seen = set()
    stack = [0]
    while stack:
        off = stack.pop()
        if off in seen or off + 14 > len(data):
            continue
        seen.add(off)
        left, right, start, length, attr, nlen = struct.unpack_from("<HHIIBB", data, off)
        if left == 0xFFFF and right == 0xFFFF:
            continue
        name = data[off + 14:off + 14 + nlen].decode("latin-1")
        path = prefix + name
        if attr & 0x10:
            if length:
                yield from walk(s, start, length, path + "/")
        else:
            yield path, start, length
        if left:
            stack.append(left * 4)
        if right:
            stack.append(right * 4)


def main():
    cmd, d = sys.argv[1], sys.argv[2]
    s = GodStream(d)
    root, rsize = find_volume(s)
    entries = sorted(walk(s, root, rsize))
    if cmd == "list":
        for p, _, n in entries:
            print(f"{n:12d}  {p}")
    elif cmd == "extract":
        out, pats = sys.argv[3], sys.argv[4:] or ["*"]
        for p, start, n in entries:
            if not any(fnmatch.fnmatch(p, pat) for pat in pats):
                continue
            dst = os.path.join(out, *p.split("/"))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, "wb") as f:
                off = start * SECTOR
                while n:
                    k = min(n, 1 << 22)
                    f.write(s.read(off, k))
                    off += k
                    n -= k
            print("extracted", p)


if __name__ == "__main__":
    main()

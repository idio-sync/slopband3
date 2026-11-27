"""Block-preserving Milo container editing.

Retail RB3's ChunkStream asserts a single read never crosses a block, so the
original block boundaries are kept: untouched blocks are copied byte for byte,
and an edit is spliced inside the one block that holds it.
"""
import struct
import zlib

STORED = 0x01000000
MASK = 0x00FFFFFF


class Milo:
    def __init__(self, path):
        b = open(path, "rb").read()
        self.magic, self.start, n, self.maxsz = struct.unpack_from("<IIII", b, 0)
        if self.magic not in (0xCBBEDEAF, 0xCDBEDEAF):
            raise ValueError(f"unsupported container {self.magic:08x}")
        self.header_tail = b[16 + 4 * n:self.start]
        sizes = struct.unpack_from(f"<{n}I", b, 16)
        self.blocks = []  # [raw_bytes, flags, data or None (decoded lazily)]
        p = self.start
        for raw in sizes:
            sz = raw & MASK
            self.blocks.append([b[p:p + sz], raw & ~MASK, None])
            p += sz

    def _data(self, i):
        raw, flags, data = self.blocks[i]
        if data is None:
            if flags & STORED:
                data = raw
            elif self.magic == 0xCDBEDEAF:
                data = zlib.decompress(raw[4:], -15)
            else:
                data = zlib.decompress(raw, -15)
            self.blocks[i][2] = data
        return data

    def stream(self):
        return b"".join(self._data(i) for i in range(len(self.blocks)))

    def locate(self, off):
        acc = 0
        for i in range(len(self.blocks)):
            n = len(self._data(i))
            if off < acc + n:
                return i, off - acc
            acc += n
        raise IndexError(off)

    def splice(self, off, delete, insert, expect=None):
        """Replace `delete` bytes at stream offset `off` with `insert`."""
        i, o = self.locate(off)
        data = self._data(i)
        if o + delete > len(data):
            raise ValueError("edit crosses a block boundary")
        if expect is not None and data[o:o + len(expect)] != expect:
            raise ValueError(f"unexpected bytes at {off}: {data[o:o + len(expect)].hex()}")
        new = data[:o] + insert + data[o + delete:]
        if self.blocks[i][1] & STORED:
            raw = new
        elif self.magic == 0xCDBEDEAF:
            c = zlib.compressobj(9, zlib.DEFLATED, -15)
            raw = struct.pack("<I", len(new)) + c.compress(new) + c.flush()
        else:
            c = zlib.compressobj(9, zlib.DEFLATED, -15)
            raw = c.compress(new) + c.flush()
        self.blocks[i] = [raw, self.blocks[i][1], new]
        self.maxsz = max(self.maxsz, len(new))

    def _reencode(self, i, new):
        if self.blocks[i][1] & STORED:
            raw = new
        else:
            c = zlib.compressobj(9, zlib.DEFLATED, -15)
            raw = c.compress(new) + c.flush()
            if self.magic == 0xCDBEDEAF:
                raw = struct.pack("<I", len(new)) + raw
        self.blocks[i] = [raw, self.blocks[i][1], new]

    def delete_range(self, start, end):
        """Remove stream bytes [start, end), which may span blocks. Both ends must be
        read boundaries (object starts), so the remaining blocks stay safe."""
        i, o = self.locate(start)
        if end >= sum(len(self._data(k)) for k in range(len(self.blocks))):
            j, o2 = len(self.blocks) - 1, len(self._data(len(self.blocks) - 1))
        else:
            j, o2 = self.locate(end)
        if i == j:
            self.splice(start, end - start, b"")
            return
        di, dj = self._data(i), self._data(j)
        self._reencode(i, di[:o])
        self._reencode(j, dj[o2:])
        del self.blocks[i + 1:j]
        self.blocks = [b for b in self.blocks if len(b[2]) > 0]

    def save(self, path):
        n = len(self.blocks)
        start = max(self.start, 16 + 4 * n)
        head = struct.pack("<IIII", self.magic, start, n, self.maxsz)
        head += b"".join(struct.pack("<I", len(r) | f) for r, f, _ in self.blocks)
        head += b"\0" * (start - len(head))
        with open(path, "wb") as f:
            f.write(head)
            for r, _, _ in self.blocks:
                f.write(r)


def bstr(s):
    s = s.encode("latin-1")
    return struct.pack(">I", len(s)) + s

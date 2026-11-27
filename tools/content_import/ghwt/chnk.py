"""Guitar Hero World Tour (Xbox 360) "CHNK" container: the compression on most of the disc's files.

usage: chnk.py <file.xen> [<out>]     (prints the chunk table; writes the decompressed bytes)

A file is a run of chunks, each aligned to 0x800 in the file (big-endian):

    0x00  "CHNK"
    0x04  u32 header size (0x80); the deflate data follows the header
    0x08  u32 compressed size (raw deflate, zlib wbits -15)
    0x0C  u32 offset of the next chunk from this one (0xFFFFFFFF: the last chunk)
    0x10  u32 the next chunk's length in the file (header + data, 0x800-aligned; 0 on the last)
    0x14  u32 decompressed size of this chunk (0x80000 for all but the last)
    0x18  u32 offset of this chunk's bytes in the decompressed file
    0x1C  zero to 0x80

Every chunk is an independent deflate stream of at most 512 KB output. Files that don't start
with "CHNK" (some small paks, the .pak of a .pak/.pab pair, a few textures) are stored plain.
The disc pads every file to 32 KB; the padding after the last chunk is zero.
"""
import struct
import sys
import zlib

MAGIC = b"CHNK"


def chunks(b):
    """[(file offset, compressed size, decompressed size, output offset)]"""
    out = []
    off = 0
    while True:
        if b[off:off + 4] != MAGIC:
            raise ValueError(f"no CHNK at {off:#x}")
        hsize, csize, nxt, _nlen, dsize, doff = struct.unpack_from(">6I", b, off + 4)
        out.append((off + hsize, csize, dsize, doff))
        if nxt == 0xFFFFFFFF:
            return out
        off += nxt


def is_chnk(b):
    return b[:4] == MAGIC


GZ_MAGIC = b"GZ\0\0"


def is_gz(b):
    return b[:4] == GZ_MAGIC


def gunzip(b):
    """A "GZ" entry (Guitar Hero: Metallica and Van Halen compress each entry of their
    DATA/PAK/CAS paks this way): "GZ\\0\\0", u32 decompressed size, 8 zero bytes, raw deflate."""
    size = struct.unpack_from(">I", b, 4)[0]
    d = zlib.decompressobj(-15)
    out = d.decompress(b[16:]) + d.flush()
    if len(out) != size:
        raise ValueError(f"GZ entry: {len(out)} bytes, header says {size}")
    return out


def decompress(b):
    """The file's bytes: CHNK chunks inflated and placed, a GZ entry inflated, anything else
    returned as is."""
    if is_gz(b):
        return gunzip(b)
    if not is_chnk(b):
        return bytes(b)
    table = chunks(b)
    total = max(doff + dsize for _, _, dsize, doff in table)
    out = bytearray(total)
    for start, csize, dsize, doff in table:
        d = zlib.decompressobj(-15)
        part = d.decompress(b[start:start + csize]) + d.flush()
        if len(part) != dsize:
            raise ValueError(f"chunk at {start - 0x80:#x}: {len(part)} bytes, header says {dsize}")
        out[doff:doff + dsize] = part
    return bytes(out)


def load(path):
    with open(path, "rb") as f:
        return decompress(f.read())


def main():
    with open(sys.argv[1], "rb") as f:
        b = f.read()
    if not is_chnk(b):
        print("not CHNK: stored plain")
    else:
        for start, csize, dsize, doff in chunks(b):
            print(f"chunk @{start - 0x80:#08x}: {csize:#x} -> {dsize:#x} at {doff:#x}")
    if len(sys.argv) > 2:
        data = decompress(b)
        with open(sys.argv[2], "wb") as f:
            f.write(data)
        print(f"{len(data)} bytes to {sys.argv[2]}")


if __name__ == "__main__":
    main()

"""Guitar Hero III (Xbox 360) texture dictionary (.tex inside a pak) reader.

usage: tex.py <file.pak.xen> <out dir> [--all-mips]   (decodes every .tex in the pak to PNGs)

Layout (big-endian):

    header  FA CE CA A7 01 1C | u16 count | u32 table offset | u32 table end
            | u32 -1 | u32 log2-ish | u32 28 | 0xEF padding
    table   count x 0x28-byte entries at `table offset`:
            u8 version (10) | u8 entry size (0x28) | u8 flags | u8 type
            u32 checksum (QB key of the texture's name; materials refer to it)
            u16 width, u16 height, u16 1, u16 width, u16 height, u16 1
            u8 mip count, u8 texel depth, u8 DXT n (1, 5; 2 for DXN), u8 0
            u32 offset of mips 1.. (mip 0 runs from the texel data offset to here),
            u32 offset of a 0x34-byte D3DTexture header, u32 total texel data size (0 in
            some entries), u32 texel data offset
    D3D     the usual Xbox 360 D3DBaseTexture: 7 dwords, then the 6-dword GPU fetch
            constant: dword 0 bit 31 = tiled, dword 1 bits 0-5 = GPUTEXTUREFORMAT
            (0x12 DXT1, 0x13 DXT2/3, 0x14 DXT4/5, 0x31 DXN), bits 6-7 = endian
            (1 = 8-in-16), dword 2 = (height-1) << 13 | (width-1).

Texel data is tiled (XGAddress2DTiledOffset, per 4x4 block) and 16-bit byte-swapped; mip 0
is at the texel data offset. Decoding reuses tools/gh2/xtex.py.
"""
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "gh2"))
import xtex  # noqa: E402

GPU_DXT1, GPU_DXT3, GPU_DXT5, GPU_DXN, GPU_ARGB = 0x12, 0x13, 0x14, 0x31, 0x06
FMT_NAME = {GPU_DXT1: "DXT1", GPU_DXT3: "DXT3", GPU_DXT5: "DXT5", GPU_DXN: "DXN", GPU_ARGB: "A8R8G8B8"}
ENC = {GPU_DXT1: xtex.ENC_DXT1, GPU_DXT5: xtex.ENC_DXT5, GPU_DXN: xtex.ENC_DXN}


class Texture:
    def __init__(self, buf, p):
        (ver, esize, self.flags, self.type, self.checksum, self.width, self.height, _,
         _, _, _, self.mips, self.depth, self.dxt, _, self.mip_off, self.d3d_off,
         self.data_size, self.data_off) = struct.unpack_from(">4BI6H4B4I", buf, p)
        if ver != 10 or esize != 0x28:
            raise ValueError(f"texture entry at {p:x}: version {ver}, size {esize:#x}")
        fetch = struct.unpack_from(">6I", buf, self.d3d_off + 0x1C)
        self.tiled = bool(fetch[0] >> 31)
        self.gpu_format = fetch[1] & 0x3F
        self.endian = (fetch[1] >> 6) & 3
        w = (fetch[2] & 0x1FFF) + 1
        h = ((fetch[2] >> 13) & 0x1FFF) + 1
        if (w, h) != (self.width, self.height):
            raise ValueError(f"texture {self.checksum:08x}: fetch size {w}x{h} vs {self.width}x{self.height}")
        end = self.mip_off if self.mip_off > self.data_off else self.data_off + self.data_size
        self.data = buf[self.data_off:end]   # mip 0 only

    @property
    def format_name(self):
        return FMT_NAME.get(self.gpu_format, f"gpu#{self.gpu_format:02x}")

    def decode(self):
        """Mip 0 as an (h, w, 4) RGBA uint8 array (DXN: R, G, rebuilt Z, 255)."""
        if self.gpu_format == GPU_DXT3:
            return _decode_dxt3(self)
        if self.gpu_format == GPU_ARGB:
            return _decode_argb(self)
        enc = ENC.get(self.gpu_format)
        if enc is None:
            raise ValueError(f"texture {self.checksum:08x}: format {self.format_name} not supported")
        if self.endian != 1:
            raise ValueError(f"texture {self.checksum:08x}: endian mode {self.endian}")
        return xtex.decode(self.data, self.width, self.height, enc, tiled=self.tiled)[:self.height, :self.width]

    def __repr__(self):
        return (f"<tex {self.checksum:08x} {self.width}x{self.height} {self.format_name} mips {self.mips}"
                f"{' tiled' if self.tiled else ''}>")


def _decode_dxt3(t):
    blocks = xtex.untile_blocks(t.data, t.width, t.height, xtex.ENC_DXT5, t.tiled)
    px = xtex._bc1(blocks[..., 8:], force_four=True)
    a = blocks[..., :8]
    nib = np.stack([(a >> 0) & 15, (a >> 4) & 15], -1).reshape(a.shape[:-1] + (16,))
    px[..., 3] = (nib * 17).reshape(a.shape[:-1] + (4, 4))
    hb, wb = blocks.shape[:2]
    return px.transpose(0, 2, 1, 3, 4).reshape(hb * 4, wb * 4, 4)[:t.height, :t.width]


def _decode_argb(t):
    src = np.frombuffer(t.data, np.uint8)
    n = t.width * t.height
    if t.tiled:
        idx = xtex.tiled_offsets(t.width, t.height, 4)
        px = src[: (idx.max() + 1) * 4].reshape(-1, 4)[idx]
    else:
        px = src[: n * 4].reshape(t.height, t.width, 4)
    return np.ascontiguousarray(px[..., [1, 2, 3, 0]])   # A R G B -> R G B A


def read_img(buf):
    """A standalone .img (one texture entry at offset 0, texel data at 0x1000; the entry's
    data offset is 0 there). GH3's character paks carry one: the select-screen photo."""
    t = Texture(buf, 0)
    if t.data_off == 0:
        t.data_off = 0x1000
        t.data = buf[0x1000:0x1000 + t.data_size]
    return t


class TexDict:
    def __init__(self, buf):
        if buf[:6] != b"\xFA\xCE\xCA\xA7\x01\x1C":
            raise ValueError("not a GH3 texture dictionary")
        count, table = struct.unpack_from(">HI", buf, 6)
        self.textures = [Texture(buf, table + i * 0x28) for i in range(count)]
        self.by_checksum = {t.checksum: t for t in self.textures}

    def get(self, checksum):
        return self.by_checksum.get(checksum)


def main():
    import pak
    from PIL import Image
    pk = pak.Pak(sys.argv[1])
    out = sys.argv[2]
    os.makedirs(out, exist_ok=True)
    for e in pk.by_ext(".img"):
        t = read_img(e.data)
        fn = os.path.join(out, f"img_{e.full:08x}.png")
        Image.fromarray(t.decode()).save(fn)
        print(fn, t)
    for e in pk.by_ext(".tex"):
        td = TexDict(e.data)
        for t in td.textures:
            try:
                img = t.decode()
            except ValueError as ex:
                print("skip", t, ex)
                continue
            fn = os.path.join(out, f"{e.full:08x}_{t.checksum:08x}.png")
            Image.fromarray(img).save(fn)
            print(fn, t)


if __name__ == "__main__":
    main()

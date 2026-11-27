"""Decode Xbox 360 Milo bitmaps (tiled, 16-bit endian-swapped DXT1/DXT5/DXN) to RGBA arrays.

The tiling formula is the well-known XGAddress2DTiledOffset (as described for Xenia and
other 360 tools), applied per 4x4 block for compressed formats. Encodings are Milo's
RndBitmap values: 8 = DXT1, 24 = DXT5, 32 = DXN/ATI2 (two BC4 blocks).

usage: xtex.py <file.milo_xbox> <tex name> <out.png>   (or --all <out dir>)
"""
import os
import sys

import numpy as np

ENC_DXT1, ENC_DXT5, ENC_DXN = 8, 24, 32
BLOCK_BYTES = {ENC_DXT1: 8, ENC_DXT5: 16, ENC_DXN: 16}


def tiled_offsets(width_blocks, height_blocks, bpp_bytes):
    """Block index (in units of blocks) in the tiled source for every (y, x) block."""
    y, x = np.mgrid[0:height_blocks, 0:width_blocks]
    aligned_w = (width_blocks + 31) & ~31
    log_bpp = (bpp_bytes >> 2) + ((bpp_bytes >> 1) >> (bpp_bytes >> 2))
    macro = ((x >> 5) + (y >> 5) * (aligned_w >> 5)) << (log_bpp + 7)
    micro = ((x & 7) + ((y & 6) << 2)) << log_bpp
    off = macro + ((micro & ~15) << 1) + (micro & 15) + ((y & 8) << (3 + log_bpp)) + ((y & 1) << 4)
    return (((off & ~511) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7)
            + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)) >> log_bpp


def untile_blocks(data, width, height, enc, tiled=False):
    """Return a (hb, wb, block_bytes) array of linear-order, byte-swapped blocks.
    GH2's Milo bitmaps turned out to be stored linear (only endian-swapped); `tiled`
    applies the 360 tiling for data that is stored tiled."""
    bb = BLOCK_BYTES[enc]
    wb, hb = max(1, (width + 3) // 4), max(1, (height + 3) // 4)
    src = np.frombuffer(data, dtype=np.uint8)
    # 16-bit endian swap (k_8in16) first; tiling works on whole blocks.
    src = src[: len(src) & ~1].reshape(-1, 2)[:, ::-1].reshape(-1)
    nblocks = len(src) // bb
    blocks = src[: nblocks * bb].reshape(nblocks, bb)
    idx = np.arange(wb * hb).reshape(hb, wb)
    if tiled:
        t = tiled_offsets(wb, hb, bb)
        if t.max() < nblocks:
            idx = t
    if idx.max() >= nblocks:
        raise ValueError("bitmap too small for its size")
    return blocks[idx]


def _roughness(img):
    f = img[..., :3].astype(np.float32)
    return float(np.abs(np.diff(f, axis=0)).mean() + np.abs(np.diff(f, axis=1)).mean())


def _bc4(blocks):
    """blocks: (..., 8) uint8 -> (..., 4, 4) uint8."""
    a0 = blocks[..., 0].astype(np.int32)
    a1 = blocks[..., 1].astype(np.int32)
    bits = np.zeros(blocks.shape[:-1], dtype=np.uint64)
    for i in range(6):
        bits |= blocks[..., 2 + i].astype(np.uint64) << np.uint64(8 * i)
    codes = np.stack([(bits >> np.uint64(3 * i)) & np.uint64(7) for i in range(16)], -1).astype(np.int32)
    pal = np.zeros(blocks.shape[:-1] + (8,), dtype=np.int32)
    pal[..., 0], pal[..., 1] = a0, a1
    big = a0 > a1
    for i in range(1, 7):
        pal[..., 1 + i] = np.where(big, ((7 - i) * a0 + i * a1) // 7, 0)
    for i in range(1, 5):
        pal[..., 1 + i] = np.where(big, pal[..., 1 + i], ((5 - i) * a0 + i * a1) // 5)
    pal[..., 6] = np.where(big, pal[..., 6], 0)
    pal[..., 7] = np.where(big, pal[..., 7], 255)
    out = np.take_along_axis(pal, codes, -1)
    return out.reshape(blocks.shape[:-1] + (4, 4)).astype(np.uint8)


def _bc1(blocks, force_four=False):
    """blocks: (..., 8) uint8 -> (..., 4, 4, 4) RGBA uint8."""
    c0 = blocks[..., 0].astype(np.int32) | (blocks[..., 1].astype(np.int32) << 8)
    c1 = blocks[..., 2].astype(np.int32) | (blocks[..., 3].astype(np.int32) << 8)
    idx = (blocks[..., 4].astype(np.uint32) | (blocks[..., 5].astype(np.uint32) << 8)
           | (blocks[..., 6].astype(np.uint32) << 16) | (blocks[..., 7].astype(np.uint32) << 24))

    def rgb(c):
        r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
        return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], -1)

    p0, p1 = rgb(c0), rgb(c1)
    four = (c0 > c1) | force_four
    four3 = four[..., None]
    p2 = np.where(four3, (2 * p0 + p1) // 3, (p0 + p1) // 2)
    p3 = np.where(four3, (p0 + 2 * p1) // 3, 0)
    pal = np.stack([p0, p1, p2, p3], -2)                       # (..., 4, 3)
    alpha = np.full(blocks.shape[:-1] + (4,), 255, dtype=np.int32)
    alpha[..., 3] = np.where(four, 255, 0)
    pal = np.concatenate([pal, alpha[..., None]], -1)          # (..., 4, 4)
    codes = np.stack([(idx >> np.uint32(2 * i)) & np.uint32(3) for i in range(16)], -1).astype(np.int64)
    out = np.take_along_axis(pal, codes[..., None].repeat(4, -1), -2)
    return out.reshape(blocks.shape[:-1] + (4, 4, 4)).astype(np.uint8)


def decode(data, width, height, enc, tiled="auto"):
    """Return an (height, width, 4) uint8 RGBA image (dims padded to multiples of 4).
    DXN: R = first BC4 block, G = second, B = reconstructed Z, A = 255.
    tiled: True / False / "auto" (decode both ways, keep the smoother image)."""
    if enc not in BLOCK_BYTES:
        raise ValueError(f"bitmap encoding {enc} not supported")
    if tiled == "auto":
        lin = decode(data, width, height, enc, False)
        try:
            til = decode(data, width, height, enc, True)
        except ValueError:
            return lin
        return til if _roughness(til) < 0.8 * _roughness(lin) else lin
    blocks = untile_blocks(data, width, height, enc, tiled)
    hb, wb = blocks.shape[:2]
    if enc == ENC_DXT1:
        px = _bc1(blocks)
    elif enc == ENC_DXT5:
        px = _bc1(blocks[..., 8:], force_four=True)
        px[..., 3] = _bc4(blocks[..., :8])
    else:
        r = _bc4(blocks[..., :8]).astype(np.float64)
        g = _bc4(blocks[..., 8:]).astype(np.float64)
        x, y = r / 127.5 - 1.0, g / 127.5 - 1.0
        z = np.sqrt(np.clip(1.0 - x * x - y * y, 0.0, 1.0))
        px = np.stack([r, g, np.round((z + 1.0) * 127.5), np.full_like(r, 255)], -1).astype(np.uint8)
    img = px.transpose(0, 2, 1, 3, 4).reshape(hb * 4, wb * 4, 4)
    return img


def decode_tex(tex):
    b = tex["bitmap"]
    return decode(b["levels"][0], b["width"], b["height"], b["encoding"])


def main():
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import milo
    from PIL import Image
    d = milo.MiloDir(sys.argv[1])
    if sys.argv[2] == "--all":
        os.makedirs(sys.argv[3], exist_ok=True)
        for n in d.names("Tex"):
            t = d.get(n)
            if not t.get("bitmap"):
                continue
            img = decode_tex(t)
            out = os.path.join(sys.argv[3], n.replace(" ", "").replace(".tex", "") + ".png")
            Image.fromarray(img).save(out)
            print(out, img.shape, "enc", t["bitmap"]["encoding"])
        return
    img = decode_tex(d.get(sys.argv[2]))
    Image.fromarray(img).save(sys.argv[3])


if __name__ == "__main__":
    main()

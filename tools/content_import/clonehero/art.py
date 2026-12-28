"""Album art (album.png / album.jpg) as Rock Band 3's `<shortname>_keep.png_xbox`.

The file is a RndBitmap: a 32-byte little-endian header (version 1, 4 bits per pixel, encoding 8 = DXT1,
4 mip levels, 256 x 256, 128 bytes per line of blocks, zeros), then the 256, 128, 64, 32 and
16 pixel levels, each DXT1 in linear order with its 16-bit words byte-swapped (the Xbox 360's
order), as Rock Band 2's disc album art is: 43,680 bytes in all. DXT1 comes from
gh/milo_writer.py's NumPy compressor.
"""
from __future__ import annotations

import io
import struct

import numpy as np

SIZE = 256
MIPS = 4  # levels after the first: 128, 64, 32, 16
ENC_DXT1 = 8
HEADER = 32
ART_NAMES = ("album.png", "album.jpg", "album.jpeg")


class ArtError(Exception):
    pass


def find_art(names) -> str | None:
    """The album art's file name among a song's files (any case), or None."""
    by_lower = {n.lower(): n for n in names}
    for name in ART_NAMES:
        if name in by_lower:
            return by_lower[name]
    return None


def png_xbox_header(width: int, height: int, mips: int) -> bytes:
    header = struct.pack("<BBIBHHH", 1, 4, ENC_DXT1, mips, width, height, width * 4 // 8)
    return header + bytes(HEADER - len(header))


def keep_png_xbox(image_bytes: bytes) -> bytes:
    """album.png / .jpg bytes -> a 256 x 256 DXT1 _keep.png_xbox with its mip levels."""
    from PIL import Image  # noqa: PLC0415  (Content Import's runtime)

    from ..gh.milo_writer import ENC_DXT1 as WRITER_DXT1, encode_bitmap_xbox  # noqa: PLC0415

    try:
        with Image.open(io.BytesIO(image_bytes)) as im:
            im.load()
            rgb = im.convert("RGB")
    except Exception as exc:  # noqa: BLE001 (Pillow raises many kinds)
        raise ArtError(f"the album art can't be read ({type(exc).__name__})") from exc
    level = rgb.resize((SIZE, SIZE), Image.LANCZOS)
    out = bytearray(png_xbox_header(SIZE, SIZE, MIPS))
    size = SIZE
    for _ in range(MIPS + 1):
        arr = np.ascontiguousarray(np.asarray(level, dtype=np.uint8))
        out += encode_bitmap_xbox(arr, WRITER_DXT1)
        size //= 2
        if size >= 4:
            level = level.resize((size, size), Image.BOX)
    return bytes(out)


def decode_png_xbox(data: bytes) -> np.ndarray:
    """The first level of a DXT1 png_xbox as (h, w, 3) uint8 (for tests and checks)."""
    version, bpp, enc, mips, width, height, _ = struct.unpack_from("<BBIBHHH", data)
    if version != 1 or enc != ENC_DXT1 or bpp != 4:
        raise ValueError("not a DXT1 png_xbox")
    raw = np.frombuffer(data[HEADER:HEADER + width * height // 2], np.uint8)
    raw = raw.reshape(-1, 2)[:, ::-1].reshape(-1, 8)  # undo the 16-bit swap
    c0 = raw[:, 0].astype(np.int32) | raw[:, 1].astype(np.int32) << 8
    c1 = raw[:, 2].astype(np.int32) | raw[:, 3].astype(np.int32) << 8
    idx = (raw[:, 4].astype(np.uint32) | raw[:, 5].astype(np.uint32) << 8
           | raw[:, 6].astype(np.uint32) << 16 | raw[:, 7].astype(np.uint32) << 24)

    def rgb(c):
        r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
        return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], axis=1)

    p0, p1 = rgb(c0), rgb(c1)
    four = (c0 > c1)[:, None]
    p2 = np.where(four, (2 * p0 + p1) // 3, (p0 + p1) // 2)
    p3 = np.where(four, (p0 + 2 * p1) // 3, 0)
    pal = np.stack([p0, p1, p2, p3], axis=1)  # (n, 4, 3)
    codes = (idx[:, None] >> (2 * np.arange(16, dtype=np.uint32))[None, :]) & 3
    px = np.take_along_axis(pal, codes[:, :, None].astype(np.int64).repeat(3, axis=2), axis=1)
    bw, bh = width // 4, height // 4
    return px.reshape(bh, bw, 4, 4, 3).transpose(0, 2, 1, 3, 4).reshape(height, width, 3).astype(np.uint8)

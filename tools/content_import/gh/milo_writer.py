"""Pure-Python RB3 Character Milo v28 writer (glTF .glb -> .milo_xbox).

Writes an uncompressed Milo v28 (`0xCABEDEAF`) big-endian `Character` scene
for Rock Band 3 from a skinned `.glb` in Milo space (Z up, inches, facing +Y),
matching the object layout expected by Rock Band 3 and by `matlight.py`,
`ao.py`, and `hairphys.py`:

  - `Character` root dir (rev 17 / RndDir rev 10 / ObjectDir rev 27) with
    subdir `../../shared/char_shared.milo`.
  - `Tex` (rev 11): embedded RndBitmap (rev 1, linear, 16-bit word-swapped)
    encoded as DXT1 (opaque diffuse/emissive), DXT5 (alpha diffuse/specular),
    or BC5/DXN (normal maps) using vectorized NumPy block compressors.
  - `Mat` (rev 68): RB3 character material with `_skin` / `_hair` shader
    variation, alpha cut/blend, cull, wrap, and texture references.
  - `Mesh` (rev 38): RB3 Xbox compressed 36-byte vertices (compression type 1),
    top-4 skin weights renormalised, greedy splitting at 40 bones / 65,535
    vertices (`<name>.mesh`, `<name>.01.mesh`, ...), bone offset matrices
    derived from glTF node rest world transforms.
  - `Trans` (rev 9): extra non-RB3 joints parented to their glTF parent.
  - `CharHair` (rev 11, `hair.hair`): strands formed from weighted
    `bone_hair_*` joints so `hairphys.patch` can apply fitted collides and
    physics.

Written cleanly from RB3's documented Milo binary formats (see `milo.py`,
`matlight.py`, `ao.py`, `hairphys.py`, and `tools/gh2/GLTFMILO_NOTES.md`).
"""
from __future__ import annotations

import io
import json
import os
from pathlib import Path
import struct
from typing import Iterable

import numpy as np
from PIL import Image

MARKER = b"\xAD\xDE\xAD\xDE"
MILO_MAGIC_UNCOMPRESSED = 0xCABEDEAF
MILO_HEADER_SIZE = 2064  # 16-byte header + 512 u32 block slots (room for hairphys.patch)
MAX_BONES_PER_MESH = 40
MAX_VERTS_PER_MESH = 65535
TARGET_BLOCK_BYTES = 512 * 1024  # keep uncompressed blocks comfortably below 1 MB

ENC_DXT1 = 8
ENC_DXT5 = 24
ENC_DXN = 32

_GLTF_CTYPE = {
    5120: np.int8,
    5121: np.uint8,
    5122: np.int16,
    5123: np.uint16,
    5125: np.uint32,
    5126: np.float32,
}
_GLTF_NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}

# glTF sampler wrap -> Milo TexWrap (0=clamp, 1=repeat, 2=mirror)
_WRAP_MAP = {
    33071: 0,  # CLAMP_TO_EDGE
    10497: 1,  # REPEAT
    33648: 2,  # MIRRORED_REPEAT
}


# ------------------------------------------------------------------ binary writer

class _Writer:
    def __init__(self, endian: str = ">"):
        self.e = endian
        self.b = bytearray()

    def u8(self, v: int) -> None:
        self.b.append(v & 0xFF)

    def bool(self, v: bool) -> None:
        self.b.append(1 if v else 0)

    def u16(self, v: int) -> None:
        self.b += struct.pack(self.e + "H", v)

    def u32(self, v: int) -> None:
        self.b += struct.pack(self.e + "I", v)

    def i32(self, v: int) -> None:
        self.b += struct.pack(self.e + "i", v)

    def f32(self, *vals: float) -> None:
        self.b += struct.pack(f"{self.e}{len(vals)}f", *vals)

    def sym(self, s: str) -> None:
        raw = s.encode("latin-1")
        self.u32(len(raw))
        self.b += raw

    def matrix(self, m: np.ndarray) -> None:
        m = np.asarray(m, dtype=np.float64).reshape(4, 4)
        self.f32(
            float(m[0, 0]), float(m[0, 1]), float(m[0, 2]),
            float(m[1, 0]), float(m[1, 1]), float(m[1, 2]),
            float(m[2, 0]), float(m[2, 1]), float(m[2, 2]),
            float(m[3, 0]), float(m[3, 1]), float(m[3, 2]),
        )

    def raw(self, data: bytes | bytearray) -> None:
        self.b += data

    def obj_fields(self) -> None:
        """Standard Hmx::Object rev 2 header (empty type, no typeprops, empty note)."""
        self.u32(2)
        self.sym("")
        self.u8(0)
        self.sym("")


# ------------------------------------------------------------------ glb reader

def _load_glb(path: str | Path) -> tuple[dict, bytes]:
    data = Path(path).read_bytes()
    if len(data) < 12:
        raise ValueError(f"{path}: truncated glb")
    magic, ver, total = struct.unpack_from("<III", data, 0)
    if magic != 0x46546C67 or ver != 2:
        raise ValueError(f"{path}: not a glb v2")
    p, js, binc = 12, None, b""
    while p + 8 <= total:
        ln, typ = struct.unpack_from("<II", data, p)
        chunk = data[p + 8:p + 8 + ln]
        if typ == 0x4E4F534A:
            js = json.loads(chunk.decode("utf-8"))
        elif typ == 0x004E4942:
            binc = chunk
        p += 8 + ln
    if js is None:
        raise ValueError(f"{path}: missing JSON chunk")
    return js, binc


def _accessor(js: dict, binc: bytes, idx: int) -> np.ndarray:
    a = js["accessors"][idx]
    v = js["bufferViews"][a["bufferView"]]
    n = _GLTF_NCOMP[a["type"]]
    dt = np.dtype(_GLTF_CTYPE[a["componentType"]])
    off = v.get("byteOffset", 0) + a.get("byteOffset", 0)
    stride = v.get("byteStride", 0)
    if stride and stride != n * dt.itemsize:
        raw = np.frombuffer(binc, dtype=np.uint8, count=a["count"] * stride, offset=off)
        raw = raw.reshape(a["count"], stride)[:, :n * dt.itemsize]
        arr = np.ascontiguousarray(raw).view(dt).reshape(a["count"], n)
    else:
        arr = np.frombuffer(binc, dtype=dt, count=a["count"] * n, offset=off)
        arr = arr.reshape(a["count"], n) if n > 1 else arr
    return arr


def _node_local(nd: dict) -> np.ndarray:
    if "matrix" in nd:
        return np.array(nd["matrix"], dtype=np.float64).reshape(4, 4)
    m = np.eye(4, dtype=np.float64)
    if "rotation" in nd:
        x, y, z, w = nd["rotation"]
        r = np.array([
            [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
            [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
            [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
        ], dtype=np.float64)
        m[:3, :3] = r.T
    if "scale" in nd:
        m[:3, :3] = np.diag(nd["scale"]) @ m[:3, :3]
    if "translation" in nd:
        m[3, :3] = nd["translation"]
    return m


def _node_transforms(js: dict) -> tuple[list[np.ndarray], list[np.ndarray], dict[int, int]]:
    nodes = js.get("nodes", [])
    parent: dict[int, int] = {}
    for i, nd in enumerate(nodes):
        for c in nd.get("children", []):
            parent[c] = i
    locals_ = [_node_local(nd) for nd in nodes]
    worlds: dict[int, np.ndarray] = {}

    def world(i: int) -> np.ndarray:
        if i not in worlds:
            worlds[i] = locals_[i] @ world(parent[i]) if i in parent else locals_[i].copy()
        return worlds[i]

    return locals_, [world(i) for i in range(len(nodes))], parent


def _decode_glb_image(js: dict, binc: bytes, tex_index: int) -> Image.Image:
    src_idx = js["textures"][tex_index]["source"]
    img_desc = js["images"][src_idx]
    bv = js["bufferViews"][img_desc["bufferView"]]
    off = bv.get("byteOffset", 0)
    raw = binc[off:off + bv["byteLength"]]
    return Image.open(io.BytesIO(raw))


# ------------------------------------------------------------------ vectorized DXT encoders

def _swap16(data: bytes) -> bytes:
    arr = np.frombuffer(data, dtype=np.uint8)
    return arr.reshape(-1, 2)[:, ::-1].tobytes()


def _encode_bc4_blocks(vals: np.ndarray) -> np.ndarray:
    """Encode (N, 16) uint8 channel blocks into (N, 8) uint8 BC4 blocks (PC byte order)."""
    n = vals.shape[0]
    a0 = vals.max(axis=1).astype(np.int32)
    a1 = vals.min(axis=1).astype(np.int32)
    out = np.zeros((n, 8), dtype=np.uint8)
    out[:, 0] = a0.astype(np.uint8)
    out[:, 1] = a1.astype(np.uint8)

    vary = a0 > a1
    if not vary.any():
        return out

    v = vals[vary].astype(np.int32)  # (M, 16)
    hi = a0[vary]  # (M,)
    lo = a1[vary]  # (M,)
    # 8-entry BC4 palette (a0 > a1 mode): [a0, a1, (6a0+a1)//7, ..., (a0+6a1)//7]
    pal = np.empty((v.shape[0], 8), dtype=np.int32)
    pal[:, 0] = hi
    pal[:, 1] = lo
    for k in range(1, 7):
        pal[:, 1 + k] = ((7 - k) * hi + k * lo) // 7

    diff = np.abs(v[:, :, None] - pal[:, None, :])  # (M, 16, 8)
    codes = np.argmin(diff, axis=2).astype(np.uint64)  # (M, 16)
    bits = np.zeros(v.shape[0], dtype=np.uint64)
    for i in range(16):
        bits |= codes[:, i] << np.uint64(3 * i)

    packed = np.empty((v.shape[0], 6), dtype=np.uint8)
    for b in range(6):
        packed[:, b] = ((bits >> np.uint64(8 * b)) & np.uint64(0xFF)).astype(np.uint8)
    out[vary, 2:8] = packed
    return out


def _rgb8_to_565(rgb: np.ndarray) -> np.ndarray:
    r = ((rgb[..., 0].astype(np.int32) * 31 + 127) // 255) & 31
    g = ((rgb[..., 1].astype(np.int32) * 63 + 127) // 255) & 63
    b = ((rgb[..., 2].astype(np.int32) * 31 + 127) // 255) & 31
    return (r << 11) | (g << 5) | b


def _rgb565_to_8(c: np.ndarray) -> np.ndarray:
    r = (c >> 11) & 31
    g = (c >> 5) & 63
    b = c & 31
    return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], axis=-1)


def _encode_bc1_blocks(rgb: np.ndarray) -> np.ndarray:
    """Encode (N, 16, 3) uint8 RGB blocks into (N, 8) uint8 4-color BC1 blocks (PC byte order)."""
    n = rgb.shape[0]
    pts = rgb.astype(np.float32)  # (N, 16, 3)
    mean = pts.mean(axis=1, keepdims=True)  # (N, 1, 3)
    centered = pts - mean  # (N, 16, 3)
    # 3x3 covariance per block + 4 power iterations for principal colour axis
    cov = np.einsum("npi,npj->nij", centered, centered)  # (N, 3, 3)
    axis = np.ones((n, 3), dtype=np.float32)
    for _ in range(4):
        axis = np.einsum("nij,nj->ni", cov, axis)
        scale = np.max(np.abs(axis), axis=1, keepdims=True)
        axis = np.where(scale > 1e-6, axis / np.maximum(scale, 1e-6), 1.0)

    proj = np.einsum("npi,ni->np", centered, axis)  # (N, 16)
    hi_idx = np.argmax(proj, axis=1)
    lo_idx = np.argmin(proj, axis=1)
    rows = np.arange(n)
    hi_col = rgb[rows, hi_idx]  # (N, 3)
    lo_col = rgb[rows, lo_idx]  # (N, 3)

    c0 = _rgb8_to_565(hi_col)
    c1 = _rgb8_to_565(lo_col)
    swap = c0 < c1
    c0_f = np.where(swap, c1, c0)
    c1_f = np.where(swap, c0, c1)

    out = np.zeros((n, 8), dtype=np.uint8)
    out[:, 0] = (c0_f & 0xFF).astype(np.uint8)
    out[:, 1] = ((c0_f >> 8) & 0xFF).astype(np.uint8)
    out[:, 2] = (c1_f & 0xFF).astype(np.uint8)
    out[:, 3] = ((c1_f >> 8) & 0xFF).astype(np.uint8)

    vary = c0_f > c1_f
    if not vary.any():
        return out

    p0 = _rgb565_to_8(c0_f[vary])  # (M, 3)
    p1 = _rgb565_to_8(c1_f[vary])
    p2 = (2 * p0 + p1) // 3
    p3 = (p0 + 2 * p1) // 3
    pal = np.stack([p0, p1, p2, p3], axis=1).astype(np.int32)  # (M, 4, 3)

    v = rgb[vary].astype(np.int32)  # (M, 16, 3)
    diff = v[:, :, None, :] - pal[:, None, :, :]  # (M, 16, 4, 3)
    # Perceptual RGB weighting (matching typical DXT compressors)
    dist = diff[..., 0] * diff[..., 0] * 3 + diff[..., 1] * diff[..., 1] * 6 + diff[..., 2] * diff[..., 2]
    codes = np.argmin(dist, axis=2).astype(np.uint32)  # (M, 16)

    idx_word = np.zeros(v.shape[0], dtype=np.uint32)
    for i in range(16):
        idx_word |= codes[:, i] << np.uint32(2 * i)

    out[vary, 4] = (idx_word & 0xFF).astype(np.uint8)
    out[vary, 5] = ((idx_word >> 8) & 0xFF).astype(np.uint8)
    out[vary, 6] = ((idx_word >> 16) & 0xFF).astype(np.uint8)
    out[vary, 7] = ((idx_word >> 24) & 0xFF).astype(np.uint8)
    return out


def _image_to_blocks(arr: np.ndarray) -> np.ndarray:
    """Reshape (H, W, C) image into (H/4 * W/4, 16, C) blocks (H, W multiples of 4)."""
    h, w, c = arr.shape
    return arr.reshape(h // 4, 4, w // 4, 4, c).transpose(0, 2, 1, 3, 4).reshape(-1, 16, c)


def encode_bitmap_xbox(arr: np.ndarray, enc: int) -> bytes:
    """Encode (H, W, C) uint8 image to Xbox 360 linear, 16-bit-swapped DXT1/DXT5/DXN bytes."""
    h, w = arr.shape[:2]
    if h % 4 or w % 4:
        raise ValueError(f"texture dimensions {w}x{h} must be multiples of 4")
    blocks = _image_to_blocks(arr)
    if enc == ENC_DXT1:
        raw = _encode_bc1_blocks(blocks[..., :3]).tobytes()
    elif enc == ENC_DXT5:
        if blocks.shape[2] < 4:
            a = np.full((blocks.shape[0], 16), 255, dtype=np.uint8)
        else:
            a = blocks[..., 3]
        ab = _encode_bc4_blocks(a)
        cb = _encode_bc1_blocks(blocks[..., :3])
        raw = np.concatenate([ab, cb], axis=1).tobytes()
    elif enc == ENC_DXN:
        rb = _encode_bc4_blocks(blocks[..., 0])
        gb = _encode_bc4_blocks(blocks[..., 1])
        raw = np.concatenate([rb, gb], axis=1).tobytes()
    else:
        raise ValueError(f"unsupported encoding {enc}")
    return _swap16(raw)


def _prepare_image(im: Image.Image, mode: str, max_size: int | None) -> np.ndarray:
    if im.mode != mode:
        im = im.convert(mode)
    w, h = im.size
    if max_size is not None and max(w, h) > max_size:
        s = max_size / max(w, h)
        nw = max(4, int(round(w * s / 4)) * 4)
        nh = max(4, int(round(h * s / 4)) * 4)
        im = im.resize((nw, nh), Image.LANCZOS)
        w, h = nw, nh
    if (w % 4) or (h % 4):
        nw = max(4, ((w + 3) // 4) * 4)
        nh = max(4, ((h + 3) // 4) * 4)
        im = im.resize((nw, nh), Image.LANCZOS)
    return np.ascontiguousarray(np.asarray(im, dtype=np.uint8))


# ------------------------------------------------------------------ RB3 object serializers

def _write_character_dir_data(dir_name: str) -> bytes:
    """Serialize RB3 Character root dir data (Character rev 17 / RndDir rev 10 / ObjectDir rev 27)."""
    w = _Writer(">")
    # Character rev 17, RndDir rev 10, ObjectDir rev 27
    w.u32(17)
    w.u32(10)
    w.u32(27)
    # ObjectDir's Hmx::Object header (rev 2, empty type, no typeprops, empty note)
    w.obj_fields()
    # Viewport header (3-byte alignment/flags + 7 identity 3x4 viewports, active=6)
    w.raw(b"\x00\x00\x00")
    w.u32(7)
    eye = np.eye(4, dtype=np.float64)
    for _ in range(7):
        w.matrix(eye)
    w.u32(6)
    # inline_proxy=0, proxy_file=""
    w.u8(0)
    w.sym("")
    # subdirs: ["../../shared/char_shared.milo"]
    w.u32(1)
    w.sym("../../shared/char_shared.milo")
    # inline_subdir=0, n_inline_subdirs=0, n_sub_dir_names=0, extra_zero=0, pad=0
    w.raw(bytes(18))
    # RndAnimatable rev 4 (frame=0.0, rate=0)
    w.u32(4)
    w.f32(0.0)
    w.u32(0)
    # RndDrawable rev 3 (showing=1, sphere=(0,0,0,10000.0), draw_order=0.0)
    w.u32(3)
    w.u8(1)
    w.f32(0.0, 0.0, 0.0, 10000.0)
    w.f32(0.0)
    # RndTransformable rev 9 (local=I, world=I, constraint=0, target="", preserve_scale=0, parent="")
    w.u32(9)
    w.matrix(eye)
    w.matrix(eye)
    w.u32(0)
    w.sym("")
    w.u8(0)
    w.sym("")
    # RndDir environ="", test_event="", plus Character rev 17 header
    w.sym("")
    w.sym("")
    w.raw(bytes(5))
    w.u32(0)
    w.sym(dir_name)
    w.raw(bytes(25))
    w.u32(15)
    w.raw(bytes(20))
    w.sym("none")
    w.raw(bytes(13))
    return bytes(w.b)


def _write_tex(arr: np.ndarray, enc: int, external_name: str, use_external: bool = True) -> bytes:
    """Serialize RB3 Tex rev 11 with embedded big-endian RndBitmap rev 1."""
    h, w_px = arr.shape[:2]
    bpp = 4 if enc == ENC_DXT1 else 8
    bpl = w_px * bpp // 8
    pixels = encode_bitmap_xbox(arr, enc)

    w = _Writer(">")
    w.u32(11)
    w.obj_fields()
    w.u32(w_px)
    w.u32(h)
    w.u32(bpp)
    w.sym(external_name)
    w.f32(-8.0)
    w.u32(1)  # kRegular
    w.u8(1 if use_external else 0)
    w.u8(0)   # rev 11 byte
    # Embedded RndBitmap rev 1 (32-byte header, big-endian)
    w.u8(1)   # bmp_rev
    w.u8(bpp)
    w.u32(enc)
    w.u8(0)   # mips = 0
    w.u16(w_px)
    w.u16(h)
    w.u16(bpl)
    w.u16(0)
    w.raw(bytes(17))
    w.raw(pixels)
    return bytes(w.b)


def _write_mat(
    *,
    name: str,
    diffuse_tex: str,
    normal_tex: str,
    specular_tex: str,
    emissive_tex: str,
    alpha_mode: str,
    alpha_cutoff: float,
    double_sided: bool,
    tex_wrap: int,
) -> bytes:
    """Serialize RB3 Mat rev 68 matching milo.read_mat and matlight.patch."""
    w = _Writer(">")
    w.u32(68)
    w.obj_fields()
    blend = 3 if alpha_mode == "BLEND" else 1
    alpha_cut = alpha_mode == "MASK"
    alpha_threshold = int(alpha_cutoff * 255.0) if alpha_cut else 0
    alpha_write = alpha_mode == "BLEND"
    shader_var = 1 if "_skin" in name else (2 if "_hair" in name else 0)

    w.i32(blend)
    w.f32(1.0, 1.0, 1.0, 1.0)          # color
    w.bool(True)                        # use_environ
    w.bool(False)                       # prelit
    w.i32(1)                            # z_mode (kZModeNormal)
    w.bool(alpha_cut)
    w.i32(alpha_threshold)
    w.bool(alpha_write)
    w.i32(0)                            # tex_gen
    w.i32(tex_wrap)
    w.matrix(np.zeros((4, 4)))          # tex_xfm (unused when tex_gen == 0)
    w.sym(diffuse_tex)
    w.sym("")                           # next_pass
    w.bool(False)                       # intensify
    w.bool(not double_sided)            # cull
    w.f32(1.0)                          # emissive_mult
    w.f32(1.0, 1.0, 1.0)                # specular_rgb (matlight sets)
    w.f32(0.0)                          # specular_power (matlight sets)
    w.sym(normal_tex)
    w.sym(emissive_tex)
    w.sym(specular_tex)
    w.sym("")                           # environ_map (matlight sets)
    w.raw(b"\x00\x00")                  # tail_unk0 (environ_map_falloff, specmask)
    w.bool(True)                        # per_pixel_lit
    w.i32(0)                            # stencil_mode
    w.sym("")                           # fur
    w.f32(0.0, 0.0)                     # de_normal, anisotropy
    w.f32(1.0, 0.0)                     # normal_detail_tiling, normal_detail_strength
    w.sym("")                           # normal_detail_map
    w.bool(True)                        # point_lights
    w.raw(b"\x00\x00\x00")              # tail_unk1
    w.f32(0.0, 0.0, 0.0)                # rim_rgb
    w.f32(4.0)                          # rim_power
    w.sym("")                           # rim_map
    w.raw(b"\x00\x00")                  # tail_unk2
    w.i32(shader_var)
    w.f32(1.0, 1.0, 1.0)                # specular2_rgb
    w.f32(0.0)                          # specular2_power
    w.raw(bytes(12))                    # tail_rest
    return bytes(w.b)


def _write_trans(local: np.ndarray, world: np.ndarray, parent: str) -> bytes:
    """Serialize RB3 Trans rev 9."""
    w = _Writer(">")
    w.u32(9)
    w.obj_fields()
    w.matrix(local)
    w.matrix(world)
    w.u32(0)         # constraint
    w.sym("")        # target
    w.bool(False)    # preserve_scale
    w.sym(parent)
    return bytes(w.b)


def _pack_s10_vec3(v: np.ndarray, top2: np.ndarray | None = None) -> np.ndarray:
    """Pack (N, 3) floats in [-1, 1] into signed 10:10:10 + optional 2-bit w."""
    q = np.clip(np.round(v * 511.0), -511, 511).astype(np.int32)
    qx = (q[:, 0] & 0x3FF).astype(np.uint32)
    qy = (q[:, 1] & 0x3FF).astype(np.uint32)
    qz = (q[:, 2] & 0x3FF).astype(np.uint32)
    out = qx | (qy << np.uint32(10)) | (qz << np.uint32(20))
    if top2 is not None:
        out |= (top2.astype(np.uint32) & np.uint32(3)) << np.uint32(30)
    return out


def _pack_ng_vertices(
    pos: np.ndarray,
    nrm: np.ndarray,
    tan: np.ndarray,
    uv: np.ndarray,
    weights: np.ndarray,
    bone_idx: np.ndarray,
    colors: np.ndarray | None = None,
) -> bytes:
    """Pack RB3 Xbox compressed 36-byte vertices (compression type 1, big-endian)."""
    n = len(pos)
    buf = np.empty((n, 9), dtype=">u4")
    # 0..2: f32 x, y, z
    buf[:, 0:3] = np.ascontiguousarray(pos, dtype=">f4").view(">u4")
    # 3: u32 ARGB color
    if colors is None:
        buf[:, 3] = 0xFFFFFFFF
    else:
        buf[:, 3] = colors.astype(">u4")
    # 4: half u (high 16), half v (low 16)
    uv_h = np.ascontiguousarray(uv, dtype=">f2").view(">u2")
    buf[:, 4] = (uv_h[:, 0].astype(np.uint32) << np.uint32(16)) | uv_h[:, 1].astype(np.uint32)
    # 5: packed normal (10:10:10 signed)
    buf[:, 5] = _pack_s10_vec3(nrm)
    # 6: packed tangent (10:10:10 signed + 2-bit w sign: +1 -> 1, -1 -> 3)
    w_bits = np.where(tan[:, 3] < 0.0, 3, 1).astype(np.uint32)
    buf[:, 6] = _pack_s10_vec3(tan[:, :3], w_bits)
    # 7: packed weights (10:10:10 unsigned for w0, w1, w2; w3 = 1 - rest)
    qw = np.clip(np.round(weights[:, :3] * 1023.0), 0, 1023).astype(np.uint32)
    buf[:, 7] = qw[:, 0] | (qw[:, 1] << np.uint32(10)) | (qw[:, 2] << np.uint32(20))
    # 8: u8[4] bone indices (bone k in byte k from low end)
    bi = bone_idx.astype(np.uint32) & np.uint32(0xFF)
    buf[:, 8] = bi[:, 0] | (bi[:, 1] << np.uint32(8)) | (bi[:, 2] << np.uint32(16)) | (bi[:, 3] << np.uint32(24))
    return buf.tobytes()


def _write_mesh(
    *,
    mesh_name: str,
    mat_name: str,
    parent_name: str,
    local: np.ndarray,
    world: np.ndarray,
    pos: np.ndarray,
    nrm: np.ndarray,
    tan: np.ndarray,
    uv: np.ndarray,
    weights: np.ndarray,
    bone_idx: np.ndarray,
    faces: np.ndarray,
    bones: list[tuple[str, np.ndarray]],
    has_ao: bool,
    colors: np.ndarray | None = None,
) -> bytes:
    """Serialize RB3 Mesh rev 38."""
    w = _Writer(">")
    w.u32(38)
    w.obj_fields()
    # RndTransformable rev 9 (embedded)
    w.u32(9)
    w.matrix(local)
    w.matrix(world)
    w.u32(0)
    w.sym("")
    w.bool(False)
    w.sym(parent_name)
    # RndDrawable rev 3 (embedded)
    w.u32(3)
    w.bool(True)
    w.f32(0.0, 0.0, 0.0, 0.0)
    w.f32(0.0)
    # Mesh fields
    w.sym(mat_name)
    w.sym(mesh_name)  # geom_owner
    w.u32(0)          # mutable
    w.u32(1)          # volume (kVolumeTriangles)
    w.u8(0)           # no BSP tree
    # Vertices
    w.u32(len(pos))
    w.bool(True)      # next-gen compressed
    w.u32(36)         # vertex stride
    w.u32(1)          # compression type 1 (Xbox 360)
    w.raw(_pack_ng_vertices(pos, nrm, tan, uv, weights, bone_idx, colors))
    # Faces
    nf = len(faces)
    w.u32(nf)
    w.raw(np.ascontiguousarray(faces, dtype=">u2").tobytes())
    # Group sizes (chunks of 255 faces)
    groups = [255] * (nf // 255) + ([nf % 255] if nf % 255 else [])
    w.u32(len(groups))
    w.raw(bytes(groups))
    # Bone list (name + offset matrix)
    w.u32(len(bones))
    for bname, offset in bones:
        w.sym(bname)
        w.matrix(offset)
    # rev 38 tail: keep_mesh_data, has_ao_calculation
    w.bool(True)
    w.bool(has_ao)
    return bytes(w.b)


def _write_char_hair(
    strands: list[list[str]],
    node_worlds: dict[str, np.ndarray],
    node_parents: dict[str, str],
    physics: dict[str, float],
    wind: str = "world.wind",
) -> bytes:
    """Serialize initial RB3 CharHair rev 11 (`hair.hair`) from weighted `bone_hair_*` chains."""
    w = _Writer(">")
    w.u32(11)
    w.obj_fields()
    w.f32(
        float(physics.get("stiffness", 0.04)),
        float(physics.get("torsion", 0.1)),
        float(physics.get("inertia", 0.7)),
        float(physics.get("gravity", 1.0)),
        float(physics.get("weight", 0.5)),
        float(physics.get("friction", 0.3)),
        float(physics.get("min_slack", 0.0)),
        float(physics.get("max_slack", 0.0)),
    )
    w.u32(len(strands))
    for ch in strands:
        root = ch[0]
        par = node_parents.get(root)
        pw = node_worlds.get(par, np.eye(4)) if par else np.eye(4)
        pw_inv = np.linalg.inv(pw)
        root_local = node_worlds[root] @ pw_inv
        rot9 = [float(x) for x in root_local[:3, :3].reshape(-1)]

        w.sym(root)
        w.f32(0.0)  # angle
        w.u32(len(ch))
        prev_len = 2.0
        for k, bname in enumerate(ch):
            bw = node_worlds[bname]
            if k + 1 < len(ch):
                nxt_pos = node_worlds[ch[k + 1]][3, :3]
                seg_len = float(np.linalg.norm(nxt_pos - bw[3, :3]))
                pt_pos = nxt_pos
                prev_len = seg_len if seg_len > 1e-4 else prev_len
            else:
                if k == 0 and par and par in node_worlds:
                    d_par = float(np.linalg.norm(bw[3, :3] - pw[3, :3]))
                    seg_len = d_par if d_par > 1e-4 else prev_len
                else:
                    seg_len = prev_len
                y_axis = bw[1, :3]
                yl = float(np.linalg.norm(y_axis))
                y_axis = y_axis / yl if yl > 1e-6 else np.array([0.0, 0.0, -1.0])
                pt_pos = bw[3, :3] + y_axis * seg_len
            reset = (np.r_[pt_pos, 1.0] @ pw_inv)[:3]
            t = 1.0 - (k / max(len(ch), 1))
            w.f32(float(pt_pos[0]), float(pt_pos[1]), float(pt_pos[2]))
            w.sym(bname)
            w.f32(float(seg_len), float(t), float(t), -1.0)
            w.f32(float(reset[0]), float(reset[1]), float(reset[2]))
        w.f32(*rot9)  # base
        w.f32(*rot9)  # root_mat
        w.u32(0)      # hookup (hairphys.patch sets real hookup flags)
    w.bool(True)      # simulate
    w.sym(wind)
    return bytes(w.b)


# ------------------------------------------------------------------ mesh splitting

def _split_mesh_chunks(
    faces: np.ndarray,
    v_bones: np.ndarray,
    v_weights: np.ndarray,
    max_bones: int = MAX_BONES_PER_MESH,
    max_verts: int = MAX_VERTS_PER_MESH,
) -> list[tuple[np.ndarray, np.ndarray, list[int]]]:
    """Partition triangles into chunks each using <= max_bones bones and <= max_verts verts.

    Returns list of (old_vert_indices, remapped_faces, chunk_global_bone_indices).
    """
    n_verts = len(v_bones)
    active = v_weights > 0.0
    all_bones = sorted({int(b) for b in v_bones[active].tolist()})
    if len(all_bones) <= max_bones and n_verts <= max_verts:
        return [(np.arange(n_verts, dtype=np.int64), faces.astype(np.int64), all_bones)]

    # Per-vertex set of active global bone indices
    vb_sets: list[frozenset[int]] = []
    for i in range(n_verts):
        bs = [int(v_bones[i, k]) for k in range(4) if active[i, k]]
        vb_sets.append(frozenset(bs))

    # Precompute per-triangle bone sets
    n_faces = len(faces)
    tri_bones: list[frozenset[int]] = []
    for fi in range(n_faces):
        a, b, c = int(faces[fi, 0]), int(faces[fi, 1]), int(faces[fi, 2])
        tb = vb_sets[a] | vb_sets[b] | vb_sets[c]
        if len(tb) > max_bones:
            raise ValueError(f"triangle {fi} references {len(tb)} bones (> {max_bones})")
        tri_bones.append(tb)

    remaining = list(range(n_faces))
    chunks: list[tuple[np.ndarray, np.ndarray, list[int]]] = []
    while remaining:
        cur_bones: set[int] = set()
        cur_vmap: dict[int, int] = {}
        cur_verts: list[int] = []
        cur_faces: list[tuple[int, int, int]] = []
        next_remaining: list[int] = []

        for fi in remaining:
            tb = tri_bones[fi]
            a, b, c = int(faces[fi, 0]), int(faces[fi, 1]), int(faces[fi, 2])
            new_v = (0 if a in cur_vmap else 1) + (0 if b in cur_vmap else 1) + (0 if c in cur_vmap else 1)
            if len(cur_verts) + new_v > max_verts:
                next_remaining.append(fi)
                continue
            added_bones = tb - cur_bones
            if len(cur_bones) + len(added_bones) > max_bones:
                next_remaining.append(fi)
                continue
            cur_bones |= added_bones
            ra = cur_vmap.get(a)
            if ra is None:
                ra = len(cur_verts)
                cur_vmap[a] = ra
                cur_verts.append(a)
            rb = cur_vmap.get(b)
            if rb is None:
                rb = len(cur_verts)
                cur_vmap[b] = rb
                cur_verts.append(b)
            rc = cur_vmap.get(c)
            if rc is None:
                rc = len(cur_verts)
                cur_vmap[c] = rc
                cur_verts.append(c)
            cur_faces.append((ra, rb, rc))

        chunks.append((
            np.array(cur_verts, dtype=np.int64),
            np.array(cur_faces, dtype=np.int64),
            sorted(cur_bones),
        ))
        remaining = next_remaining

    return chunks


# ------------------------------------------------------------------ main conversion

def load_rb3_bone_names(skeleton_milo_path: str | Path) -> set[str]:
    """Return the set of RB3 skeleton Trans names from RB3's skeleton.milo_xbox."""
    try:
        from . import milo as milo_mod
    except ImportError:
        import milo as milo_mod  # type: ignore[no-redef]
    d = milo_mod.MiloDir(str(skeleton_milo_path))
    return set(d.names("Trans"))


def convert_glb_to_milo(
    glb_path: str | Path,
    out_milo_path: str | Path,
    rb3_bones: Iterable[str],
    *,
    ignore_tex_size_limits: bool = True,
    dir_name: str | None = None,
) -> Path:
    """Convert a skinned Milo-space `.glb` into an RB3 Character `.milo_xbox`."""
    glb_path = Path(glb_path)
    out_milo_path = Path(out_milo_path)
    rb3_bone_set = set(rb3_bones)
    stem = dir_name or glb_path.stem

    js, binc = _load_glb(glb_path)
    nodes = js.get("nodes", [])
    locals_, worlds, parent_idx = _node_transforms(js)
    node_names = [nd.get("name", f"node_{i}") for i, nd in enumerate(nodes)]

    # Build joint lookup from skins
    skins = js.get("skins", [])
    skin_joint_indices: set[int] = set()
    for sk in skins:
        skin_joint_indices.update(sk.get("joints", []))

    # Collect materials & textures
    tex_objects: list[tuple[str, bytes]] = []
    mat_objects: list[tuple[str, bytes]] = []
    mat_has_normal: list[bool] = []
    mat_milo_names: list[str] = []
    samplers = js.get("samplers", [])
    max_tex = None if ignore_tex_size_limits else 512

    for mi, m in enumerate(js.get("materials", [])):
        mname = m.get("name") or f"mat_{mi}"
        mat_milo = f"{mname}.mat"
        mat_milo_names.append(mat_milo)
        pbr = m.get("pbrMetallicRoughness", {})
        alpha_mode = m.get("alphaMode", "OPAQUE")
        alpha_cutoff = float(m.get("alphaCutoff", 0.5))
        double_sided = bool(m.get("doubleSided", False))

        # Wrap mode from baseColorTexture sampler
        tex_wrap = 1
        bc_ref = pbr.get("baseColorTexture")
        diffuse_tex_name = ""
        if bc_ref is not None:
            t_idx = bc_ref["index"]
            s_idx = js["textures"][t_idx].get("sampler")
            if s_idx is not None and s_idx < len(samplers):
                tex_wrap = _WRAP_MAP.get(samplers[s_idx].get("wrapS", 10497), 1)
            im = _decode_glb_image(js, binc, t_idx)
            has_alpha = False
            if im.mode in ("RGBA", "LA", "PA"):
                rgba = _prepare_image(im, "RGBA", max_tex)
                has_alpha = bool(rgba[..., 3].min() < 255)
            else:
                rgba = _prepare_image(im, "RGBA", max_tex)
            use_dxt5 = has_alpha or alpha_mode in ("MASK", "BLEND")
            enc = ENC_DXT5 if use_dxt5 else ENC_DXT1
            diffuse_tex_name = f"{mname}.tex"
            tex_objects.append((diffuse_tex_name, _write_tex(rgba, enc, f"{mname}.png", True)))
            if alpha_mode == "OPAQUE" and has_alpha:
                alpha_mode = "BLEND"

        # Normal map (BC5 / DXN)
        norm_tex_name = ""
        n_ref = m.get("normalTexture")
        if n_ref is not None:
            im = _decode_glb_image(js, binc, n_ref["index"])
            rgb = _prepare_image(im, "RGB", max_tex)
            norm_tex_name = f"{mname}_norm.tex"
            tex_objects.append((norm_tex_name, _write_tex(rgb, ENC_DXN, f"{mname}_norm.png", True)))
        mat_has_normal.append(bool(norm_tex_name))

        # Emissive map (DXT1)
        emissive_tex_name = ""
        e_ref = m.get("emissiveTexture")
        if e_ref is not None:
            im = _decode_glb_image(js, binc, e_ref["index"])
            rgb = _prepare_image(im, "RGB", max_tex)
            emissive_tex_name = f"{mname}_emissive.tex"
            tex_objects.append((emissive_tex_name, _write_tex(rgb, ENC_DXT1, f"{mname}_emissive.png", True)))

        # Specular map (KHR_materials_specular.specularColorTexture -> DXT5)
        spec_tex_name = ""
        ext_spec = m.get("extensions", {}).get("KHR_materials_specular", {})
        sp_ref = ext_spec.get("specularColorTexture")
        if sp_ref is not None:
            im = _decode_glb_image(js, binc, sp_ref["index"])
            rgba = _prepare_image(im, "RGBA", max_tex)
            spec_tex_name = f"{mname}_spec.tex"
            tex_objects.append((spec_tex_name, _write_tex(rgba, ENC_DXT5, f"{mname}_spec.png", False)))

        mat_objects.append((
            mat_milo,
            _write_mat(
                name=mname,
                diffuse_tex=diffuse_tex_name,
                normal_tex=norm_tex_name,
                specular_tex=spec_tex_name,
                emissive_tex=emissive_tex_name,
                alpha_mode=alpha_mode,
                alpha_cutoff=alpha_cutoff,
                double_sided=double_sided,
                tex_wrap=tex_wrap,
            ),
        ))

    # Build meshes and track which joints actually weight vertices
    mesh_objects: list[tuple[str, bytes]] = []
    weighted_joint_nodes: set[int] = set()

    for ni, nd in enumerate(nodes):
        if "mesh" not in nd:
            continue
        mesh_def = js["meshes"][nd["mesh"]]
        base_name = nd.get("name") or mesh_def.get("name") or f"mesh_{ni}"
        sk_idx = nd.get("skin")
        skin_joints = skins[sk_idx]["joints"] if (sk_idx is not None and sk_idx < len(skins)) else []
        mesh_local = locals_[ni]
        mesh_world = worlds[ni]

        for pi, prim in enumerate(mesh_def.get("primitives", [])):
            attrs = prim["attributes"]
            pos = _accessor(js, binc, attrs["POSITION"]).astype(np.float64)
            nrm = _accessor(js, binc, attrs["NORMAL"]).astype(np.float64)
            uv = _accessor(js, binc, attrs["TEXCOORD_0"]).astype(np.float64)
            n_verts = len(pos)
            if "TANGENT" in attrs:
                tan = _accessor(js, binc, attrs["TANGENT"]).astype(np.float64)
            else:
                tan = np.zeros((n_verts, 4), dtype=np.float64)
                tan[:, 0] = 1.0
                tan[:, 3] = 1.0
            faces = _accessor(js, binc, prim["indices"]).astype(np.int64).reshape(-1, 3)

            mi = prim.get("material", 0)
            mat_milo = mat_milo_names[mi] if mi < len(mat_milo_names) else ""
            has_norm = mat_has_normal[mi] if mi < len(mat_has_normal) else False

            colors = None
            if not has_norm and "COLOR_0" in attrs:
                c_raw = _accessor(js, binc, attrs["COLOR_0"])
                if c_raw.dtype == np.float32:
                    c8 = np.clip(np.round(c_raw * 255.0), 0, 255).astype(np.uint32)
                else:
                    c8 = c_raw.astype(np.uint32)
                if c8.shape[1] == 3:
                    a8 = np.full(n_verts, 255, dtype=np.uint32)
                else:
                    a8 = c8[:, 3]
                colors = (a8 << 24) | (c8[:, 0] << 16) | (c8[:, 1] << 8) | c8[:, 2]

            # Read skin influences (JOINTS_0/WEIGHTS_0 + optional JOINTS_1/WEIGHTS_1),
            # drop neutral_bone, keep top 4 sorted descending, renormalise.
            v_bones = np.zeros((n_verts, 4), dtype=np.int64)
            v_weights = np.zeros((n_verts, 4), dtype=np.float64)
            if skin_joints and "JOINTS_0" in attrs and "WEIGHTS_0" in attrs:
                j0 = _accessor(js, binc, attrs["JOINTS_0"]).astype(np.int64)
                w0 = _accessor(js, binc, attrs["WEIGHTS_0"]).astype(np.float64)
                if "JOINTS_1" in attrs and "WEIGHTS_1" in attrs:
                    j1 = _accessor(js, binc, attrs["JOINTS_1"]).astype(np.int64)
                    w1 = _accessor(js, binc, attrs["WEIGHTS_1"]).astype(np.float64)
                    j_all = np.concatenate([j0, j1], axis=1)
                    w_all = np.concatenate([w0, w1], axis=1)
                else:
                    j_all, w_all = j0, w0

                # Map skin joint index -> glTF node index, zero out neutral_bone
                neutral_local = {k for k, jn in enumerate(skin_joints) if node_names[jn] == "neutral_bone"}
                if neutral_local:
                    for nk in neutral_local:
                        w_all = np.where(j_all == nk, 0.0, w_all)

                # Sort descending per vertex and take top 4
                order = np.argsort(-w_all, axis=1)[:, :4]
                rows = np.arange(n_verts)[:, None]
                top_j = j_all[rows, order]
                top_w = w_all[rows, order]
                wsum = top_w.sum(axis=1, keepdims=True)
                top_w = np.where(wsum > 1e-9, top_w / np.maximum(wsum, 1e-9), 0.0)

                skin_arr = np.array(skin_joints, dtype=np.int64)
                v_bones = skin_arr[top_j]
                v_weights = top_w
                weighted_joint_nodes.update(int(x) for x in np.unique(v_bones[v_weights > 0.0]))

            chunks = _split_mesh_chunks(faces, v_bones, v_weights)
            prim_stem = base_name if pi == 0 else f"{base_name}_{pi}"

            for ci, (vert_sel, chunk_faces, chunk_joint_nodes) in enumerate(chunks):
                chunk_name = f"{prim_stem}.mesh" if ci == 0 else f"{prim_stem}.{ci:02d}.mesh"
                # Remap global joint node indices to 0..len(chunk_bones)-1
                local_bone_map = {jn: k for k, jn in enumerate(chunk_joint_nodes)}
                cw = v_weights[vert_sel]
                cb_global = v_bones[vert_sel]
                cb_local = np.zeros_like(cb_global)
                for k in range(4):
                    mask = cw[:, k] > 0.0
                    if mask.any():
                        cb_local[mask, k] = [local_bone_map[int(jn)] for jn in cb_global[mask, k]]

                bone_entries: list[tuple[str, np.ndarray]] = []
                for jn in chunk_joint_nodes:
                    # Row-vector Milo convention: offset = mesh_world @ inv(joint_world)
                    offset = mesh_world @ np.linalg.inv(worlds[jn])
                    bone_entries.append((node_names[jn], offset))

                mesh_bytes = _write_mesh(
                    mesh_name=chunk_name,
                    mat_name=mat_milo,
                    parent_name=stem,
                    local=mesh_local,
                    world=mesh_world,
                    pos=pos[vert_sel],
                    nrm=nrm[vert_sel],
                    tan=tan[vert_sel],
                    uv=uv[vert_sel],
                    weights=cw,
                    bone_idx=cb_local,
                    faces=chunk_faces,
                    bones=bone_entries,
                    has_ao=has_norm,
                    colors=colors[vert_sel] if colors is not None else None,
                )
                mesh_objects.append((chunk_name, mesh_bytes))

    # Extra non-RB3 Trans objects for skin joints not in RB3's skeleton
    trans_objects: list[tuple[str, bytes]] = []
    for jn in sorted(skin_joint_indices):
        jname = node_names[jn]
        if jname in rb3_bone_set or jname == "neutral_bone":
            continue
        p_idx = parent_idx.get(jn)
        p_name = node_names[p_idx] if p_idx is not None else stem
        trans_objects.append((jname, _write_trans(locals_[jn], worlds[jn], p_name)))

    # CharHair (`hair.hair`) from `bone_hair_*` chains in the skin that have at least one weighted joint.
    # Unweighted leaf/tip joints of an active strand (e.g. a cape tip) stay in the strand so
    # hairphys.patch sees the full bone chain, just as glTFMilo emits.
    hair_objects: list[tuple[str, bytes]] = []
    all_hair_nodes = sorted(
        jn for jn in skin_joint_indices
        if node_names[jn].lower().startswith("bone_hair_")
    )
    if all_hair_nodes:
        all_hair_set = set(all_hair_nodes)
        kids: dict[int, list[int]] = {jn: [] for jn in all_hair_nodes}
        roots: list[int] = []
        for jn in all_hair_nodes:
            p = parent_idx.get(jn)
            if p in all_hair_set:
                kids[p].append(jn)
            else:
                roots.append(jn)

        # Build strands (split at branch points so each bone belongs to one strand),
        # keeping any strand that has at least one weighted joint.
        strands: list[list[str]] = []
        active_hair_nodes: list[int] = []

        def walk_strand(start: int) -> None:
            chain_idx = [start]
            cur = start
            while kids[cur]:
                ch_list = sorted(kids[cur], key=lambda idx: node_names[idx])
                if len(ch_list) == 1:
                    cur = ch_list[0]
                    chain_idx.append(cur)
                else:
                    # First branch continues current strand, additional branches start new strands
                    cur = ch_list[0]
                    chain_idx.append(cur)
                    for extra in ch_list[1:]:
                        walk_strand(extra)
                    continue
            if any(idx in weighted_joint_nodes for idx in chain_idx):
                strands.append([node_names[idx] for idx in chain_idx])
                active_hair_nodes.extend(chain_idx)

        for r in sorted(roots, key=lambda idx: node_names[idx]):
            walk_strand(r)

        if strands:
            # Optional physics overrides from hair joint extras
            physics: dict[str, float] = {}
            wind = "world.wind"
            for jn in active_hair_nodes:
                ex = nodes[jn].get("extras")
                if isinstance(ex, dict):
                    for key in ("stiffness", "torsion", "inertia", "gravity", "weight", "friction"):
                        ek = f"milo_hair_{key}"
                        if ek in ex and key not in physics:
                            physics[key] = float(ex[ek])
                    if "milo_hair_wind" in ex:
                        wind = str(ex["milo_hair_wind"])

            name_to_world = {node_names[i]: worlds[i] for i in range(len(nodes))}
            name_to_parent = {
                node_names[i]: node_names[parent_idx[i]]
                for i in range(len(nodes))
                if i in parent_idx
            }
            hair_objects.append((
                "hair.hair",
                _write_char_hair(strands, name_to_world, name_to_parent, physics, wind=wind),
            ))

    # Assemble Milo v28 body: Trans, Mesh, CharHair, Mat, Tex (same order as reference)
    entries: list[tuple[str, str, bytes]] = []
    for nm, data in trans_objects:
        entries.append(("Trans", nm, data))
    for nm, data in mesh_objects:
        entries.append(("Mesh", nm, data))
    for nm, data in hair_objects:
        entries.append(("CharHair", nm, data))
    for nm, data in mat_objects:
        entries.append(("Mat", nm, data))
    for nm, data in tex_objects:
        entries.append(("Tex", nm, data))

    dir_w = _Writer(">")
    dir_w.u32(28)
    dir_w.sym("Character")
    dir_w.sym(stem)
    dir_w.u32(2 * len(entries) + 4)  # string table count hint
    dir_w.u32(0)                     # string table size hint
    dir_w.u32(len(entries))
    for cls, nm, _ in entries:
        dir_w.sym(cls)
        dir_w.sym(nm)
    header_part = bytes(dir_w.b) + _write_character_dir_data(stem) + MARKER

    # Partition into uncompressed blocks (splitting only between objects so hairphys/matlight
    # never encounter a block boundary inside the object table, and keeping blocks compact).
    blocks: list[bytes] = []
    cur_blk = bytearray(header_part)
    for _, _, data in entries:
        chunk = data + MARKER
        if len(cur_blk) > 0 and len(cur_blk) + len(chunk) > TARGET_BLOCK_BYTES:
            blocks.append(bytes(cur_blk))
            cur_blk = bytearray(chunk)
        else:
            cur_blk += chunk
    if cur_blk:
        blocks.append(bytes(cur_blk))

    if 16 + 4 * len(blocks) > MILO_HEADER_SIZE:
        raise ValueError(f"too many Milo blocks ({len(blocks)}) for {MILO_HEADER_SIZE}-byte header")

    sizes = [len(b) for b in blocks]
    hdr = bytearray(MILO_HEADER_SIZE)
    struct.pack_into("<IIII", hdr, 0, MILO_MAGIC_UNCOMPRESSED, MILO_HEADER_SIZE, len(sizes), max(sizes))
    struct.pack_into(f"<{len(sizes)}I", hdr, 16, *sizes)

    out_milo_path.parent.mkdir(parents=True, exist_ok=True)
    with open(out_milo_path, "wb") as f:
        f.write(hdr)
        for blk in blocks:
            f.write(blk)
    return out_milo_path

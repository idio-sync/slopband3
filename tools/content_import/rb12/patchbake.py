"""Bake an RB2 patch (a decal mesh with its own texture, drawn over a garment) into the
garment's diffuse texture, for garments whose RB3 versions have no patch.

RB2: <base>_patch.1.mesh lies on the garment's <base>_resource.mesh, textured with the design
(<base>_<design>_patch.tex, alpha = its shape). Each patch vertex is moved to the nearest point
on the garment and given the garment's UV there; the patch triangles are then drawn into the
garment's texture with the patch's own UVs, the design composited over the shirt. The texture's
alpha (RB2: where it keeps its own colours, made RB3's interp by outfitmilo.white_keep_alpha)
takes the patch's shape too, so the design isn't tinted.

Textures are Xbox DXT (16-bit words byte-swapped, linear block order); see decode/encode.
"""
import struct

import numpy as np

import outfitmilo
import rb2mesh

UV_AT = 48   # the UV's two floats in an RB2 rev 34 vertex (80 bytes)


# ---------- textures ----------

def bitmap_at(tex):
    rev = struct.unpack_from(">I", tex, 0)[0]
    return outfitmilo.tex_path_end(tex) + (10 if rev == 11 else 9)


def header(tex):
    at = bitmap_at(tex)
    enc = struct.unpack_from(">I", tex, at + 2)[0]
    mips = tex[at + 6]
    w, h = struct.unpack_from(">HH", tex, at + 7)
    return at, enc, mips, w, h


def _565(c):
    r = ((c >> 11) & 31) * 255 // 31
    g = ((c >> 5) & 63) * 255 // 63
    b = (c & 31) * 255 // 31
    return np.stack([r, g, b], -1).astype(np.float32)


def decode(tex):
    """The top mip of a DXT1/DXT5 Tex as float RGBA (h, w, 4), 0..255."""
    at, enc, mips, w, h = header(tex)
    bs = 16 if enc == 24 else 8
    nb = (w // 4) * (h // 4)
    raw = np.frombuffer(tex, np.uint8, nb * bs, at + 32).reshape(nb, bs)
    raw = raw.reshape(nb, bs // 2, 2)[:, :, ::-1].reshape(nb, bs)    # un-swap 16-bit words
    col = raw[:, 8:] if enc == 24 else raw
    c0 = col[:, 0].astype(np.uint32) | (col[:, 1].astype(np.uint32) << 8)
    c1 = col[:, 2].astype(np.uint32) | (col[:, 3].astype(np.uint32) << 8)
    a, b = _565(c0), _565(c1)
    four = (c0 > c1) | (enc == 24)
    pal = np.stack([a, b,
                    np.where(four[:, None], (2 * a + b) / 3, (a + b) / 2),
                    np.where(four[:, None], (a + 2 * b) / 3, 0)], 1)          # (nb, 4, 3)
    bits = col[:, 4].astype(np.uint32) | (col[:, 5].astype(np.uint32) << 8) | \
        (col[:, 6].astype(np.uint32) << 16) | (col[:, 7].astype(np.uint32) << 24)
    idx = (bits[:, None] >> (2 * np.arange(16, dtype=np.uint32))) & 3            # (nb, 16)
    rgb = np.take_along_axis(pal, idx[:, :, None].repeat(3, 2).astype(np.int64), 1)
    if enc == 24:
        a0, a1 = raw[:, 0].astype(np.float32), raw[:, 1].astype(np.float32)
        steps = np.arange(8, dtype=np.float32)
        p8 = np.where((a0 > a1)[:, None],
                      np.concatenate([a0[:, None], a1[:, None],
                                      ((7 - steps[1:7]) * a0[:, None] + steps[1:7] * a1[:, None]) / 7], 1),
                      np.concatenate([a0[:, None], a1[:, None],
                                      ((5 - steps[1:5]) * a0[:, None] + steps[1:5] * a1[:, None]) / 5,
                                      np.zeros((nb, 1)), np.full((nb, 1), 255.0)], 1))
        abits = np.zeros(nb, np.uint64)
        for k in range(6):
            abits |= raw[:, 2 + k].astype(np.uint64) << np.uint64(8 * k)
        aidx = (abits[:, None] >> (3 * np.arange(16, dtype=np.uint64))) & np.uint64(7)
        alpha = np.take_along_axis(p8, aidx.astype(np.int64), 1)
    else:
        alpha = np.where(idx == 3, np.where(four[:, None], 255.0, 0.0), 255.0)
    px = np.concatenate([rgb, alpha[:, :, None]], 2)                        # (nb, 16, 4)
    img = px.reshape(h // 4, w // 4, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(h, w, 4)
    return img


def _encode_level(img):
    """One mip level (h, w, 4) as DXT5 blocks, Xbox word order."""
    h, w = img.shape[:2]
    bh, bw = max(1, h // 4), max(1, w // 4)
    if h < 4 or w < 4:
        img = np.pad(img, ((0, max(0, 4 - h)), (0, max(0, 4 - w)), (0, 0)), mode="edge")
    blk = img[:bh * 4, :bw * 4].reshape(bh, 4, bw, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)
    n = blk.shape[0]
    # alpha: endpoints max/min, 8-level palette (a0 > a1)
    al = blk[:, :, 3]
    a0 = np.round(al.max(1)).astype(np.int32)
    a1 = np.round(al.min(1)).astype(np.int32)
    same = a0 == a1
    a0 = np.where(same & (a0 < 255), a0 + 1, a0)
    a1 = np.where(same & (a0 == 255) & (a1 == 255), 254, a1)
    steps = np.arange(8)
    ap = np.concatenate([a0[:, None], a1[:, None],
                         ((7 - steps[1:7]) * a0[:, None] + steps[1:7] * a1[:, None]) / 7], 1)
    aidx = np.abs(al[:, :, None] - ap[:, None, :]).argmin(2).astype(np.uint64)
    abits = np.zeros(n, np.uint64)
    for i in range(16):
        abits |= aidx[:, i] << np.uint64(3 * i)
    # colour: bounding-box endpoints, 4-colour mode (c0 > c1)
    rgb = blk[:, :, :3]
    hi, lo = rgb.max(1), rgb.min(1)

    def q(c):
        r = np.clip(np.round(c[:, 0] * 31 / 255), 0, 31).astype(np.uint32)
        g = np.clip(np.round(c[:, 1] * 63 / 255), 0, 63).astype(np.uint32)
        b = np.clip(np.round(c[:, 2] * 31 / 255), 0, 31).astype(np.uint32)
        return (r << 11) | (g << 5) | b

    c0, c1 = q(hi), q(lo)
    swap = c0 < c1
    c0, c1 = np.where(swap, c1, c0), np.where(swap, c0, c1)
    eq = c0 == c1
    c0 = np.where(eq & (c0 < 0xFFFF), c0 + 1, c0)
    c1 = np.where(eq & (c0 == 0xFFFF) & (c1 == 0xFFFF), 0xFFFE, c1)
    e0, e1 = _565(c0), _565(c1)
    pal = np.stack([e0, e1, (2 * e0 + e1) / 3, (e0 + 2 * e1) / 3], 1)
    cidx = ((rgb[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(3).argmin(2).astype(np.uint32)
    cbits = np.zeros(n, np.uint32)
    for i in range(16):
        cbits |= cidx[:, i] << np.uint32(2 * i)
    out = np.zeros((n, 16), np.uint8)
    out[:, 0], out[:, 1] = a0, a1
    for k in range(6):
        out[:, 2 + k] = ((abits >> np.uint64(8 * k)) & np.uint64(255)).astype(np.uint8)
    out[:, 8], out[:, 9] = c0 & 255, c0 >> 8
    out[:, 10], out[:, 11] = c1 & 255, c1 >> 8
    for k in range(4):
        out[:, 12 + k] = (cbits >> np.uint32(8 * k)) & 255
    return out.reshape(n, 8, 2)[:, :, ::-1].tobytes()                       # Xbox word order


def as_dxt5(tex):
    """A DXT1 Tex's header made DXT5's (bitmap bpp 8, encoding 24; the Tex's own bpp too), its
    pixel data emptied: for encode_into. A DXT5 Tex comes back as it is."""
    at, enc, mips, w, h = header(tex)
    if enc == 24:
        return tex
    if enc != 8:
        raise ValueError(f"encoding {enc}")
    b = bytearray(tex)
    b[at + 1] = 8
    struct.pack_into(">I", b, at + 2, 24)
    # the Tex's own w, h, bpp: just before its path string
    p = 4 + 4
    p += 4 + struct.unpack_from(">I", b, p)[0]
    p += 4 + 1
    struct.pack_into(">I", b, p + 8, 8)
    data = 0
    W, H = w, h
    for _ in range(mips + 1):
        data += max(1, W // 4) * max(1, H // 4) * 16
        W, H = W // 2, H // 2
    return bytes(b[:at + 32]) + bytes(data) + bytes(b[-4:])


def rb3_mask(tex):
    """An RB2 mask (the second colour's parts white in its colour channels, alpha opaque) as
    RB3 keeps one (white, those parts in alpha), DXT5."""
    img = decode(tex)
    out = np.full_like(img, 255.0)
    out[:, :, 3] = img[:, :, :3].mean(2)
    return encode_into(as_dxt5(tex), out)


def encode_into(tex, img):
    """tex (DXT5, same size as img) with its pixels and mips replaced by img's."""
    at, enc, mips, w, h = header(tex)
    if enc != 24 or img.shape[:2] != (h, w):
        raise ValueError("encode_into needs a DXT5 texture of the image's size")
    data = bytearray()
    level = img.astype(np.float32)
    for m in range(mips + 1):
        data += _encode_level(level)
        if level.shape[0] >= 2 and level.shape[1] >= 2:
            hh, ww = level.shape[0] // 2, level.shape[1] // 2
            level = level[:hh * 2, :ww * 2].reshape(hh, 2, ww, 2, 4).mean((1, 3))
    start = at + 32
    end = len(tex) - 4
    if start + len(data) != end:
        raise ValueError(f"mip data {len(data)} != {end - start}")
    return tex[:start] + bytes(data) + tex[end:]


# ---------- meshes ----------

def mesh_arrays(mesh_blob):
    lay = rb2mesh.find_layout(mesh_blob)
    if not lay:
        raise ValueError("no vertex layout")
    p, v, s, q, f = lay
    raw = np.frombuffer(mesh_blob, ">f4", v * s // 4, p + 4).reshape(v, s // 4).astype(np.float64)
    pos = raw[:, 0:3]
    uv = raw[:, UV_AT // 4:UV_AT // 4 + 2]
    faces = np.frombuffer(mesh_blob, ">u2", f * 3, q + 4).reshape(f, 3).astype(np.int64)
    return pos, uv, faces


def closest_on_triangles(p, a, b, c):
    """Closest points to p on triangles (a, b, c) (arrays (n, 3)) -> (points, barycentrics)."""
    ab, ac, ap = b - a, c - a, p - a
    d1, d2 = (ab * ap).sum(1), (ac * ap).sum(1)
    bp = p - b
    d3, d4 = (ab * bp).sum(1), (ac * bp).sum(1)
    cp = p - c
    d5, d6 = (ab * cp).sum(1), (ac * cp).sum(1)
    va = d3 * d6 - d5 * d4
    vb = d5 * d2 - d1 * d6
    vc = d1 * d4 - d3 * d2
    den = va + vb + vc
    den = np.where(np.abs(den) < 1e-12, 1e-12, den)
    v = vb / den
    w = vc / den
    u = 1 - v - w
    bary = np.stack([u, v, w], 1)
    # clamp outside points to the triangle by clipping and renormalizing (good enough here)
    bary = np.clip(bary, 0, 1)
    bary /= bary.sum(1, keepdims=True)
    pts = bary[:, :1] * a + bary[:, 1:2] * b + bary[:, 2:] * c
    return pts, bary


def _nearest_centroids(points, cent, k, chunk_size=256):
    """Exact k nearest centroid indices for each point using vectorized NumPy (no scipy)."""
    n = len(points)
    m = len(cent)
    kk = min(k, m)
    if kk <= 0 or n == 0:
        return np.empty((n, 0), dtype=np.int64)
    cent_sq = (cent * cent).sum(1)  # (m,)
    out = np.empty((n, kk), dtype=np.int64)
    for start in range(0, n, chunk_size):
        chunk = points[start:start + chunk_size]  # (c, 3)
        chunk_sq = (chunk * chunk).sum(1)[:, None]  # (c, 1)
        # Squared Euclidean distances via ||a||^2 + ||b||^2 - 2 a.b
        d2 = chunk_sq + cent_sq[None, :] - 2.0 * (chunk @ cent.T)
        if kk < m:
            idx = np.argpartition(d2, kk - 1, axis=1)[:, :kk]
            # Sort the k candidates deterministically by distance then index
            rows = np.arange(len(chunk))[:, None]
            cand_d2 = d2[rows, idx]
            order = np.lexsort((idx, cand_d2), axis=1)
            out[start:start + len(chunk)] = idx[rows, order]
        else:
            order = np.argsort(d2, axis=1, kind="stable")
            out[start:start + len(chunk)] = order
    return out


def garment_uv(points, gpos, guv, gfaces, k=24):
    """Each point's garment UV, at the nearest point of the garment's surface."""
    cent = gpos[gfaces].mean(1)
    cand = _nearest_centroids(points, cent, k)
    out = np.zeros((len(points), 2))
    dist = np.zeros(len(points))
    for i, p in enumerate(points):
        tris = gfaces[cand[i]]
        pts, bary = closest_on_triangles(np.repeat(p[None], len(tris), 0),
                                         gpos[tris[:, 0]], gpos[tris[:, 1]], gpos[tris[:, 2]])
        d = ((pts - p) ** 2).sum(1)
        j = d.argmin()
        out[i] = (bary[j, :, None] * guv[tris[j]]).sum(0)
        dist[i] = d[j] ** 0.5
    return out, dist


# ---------- the bake ----------

def sample(img, uv):
    """Bilinear sample of img (h, w, 4) at uv (n, 2), clamped (v down the image)."""
    h, w = img.shape[:2]
    x = np.clip(uv[:, 0], 0, 1) * (w - 1)
    y = np.clip(uv[:, 1], 0, 1) * (h - 1)
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
    x1, y1 = np.minimum(x0 + 1, w - 1), np.minimum(y0 + 1, h - 1)
    fx, fy = (x - x0)[:, None], (y - y0)[:, None]
    return (img[y0, x0] * (1 - fx) * (1 - fy) + img[y0, x1] * fx * (1 - fy) +
            img[y1, x0] * (1 - fx) * fy + img[y1, x1] * fx * fy)


def bake(diffuse_tex, patch_tex, patch_mesh, garment_mesh, max_dist=1.0):
    """The garment's diffuse Tex with the patch drawn in -> (new tex, report dict)."""
    shirt = decode(diffuse_tex)
    patch = decode(patch_tex)
    ppos, puv, pfaces = mesh_arrays(patch_mesh)
    gpos, guv, gfaces = mesh_arrays(garment_mesh)
    tuv, dist = garment_uv(ppos, gpos, guv, gfaces)
    h, w = shirt.shape[:2]
    out = shirt.copy()
    covered = np.zeros((h, w), np.float32)
    skipped = 0
    for f in pfaces:
        if dist[f].max() > max_dist:
            skipped += 1
            continue
        A = tuv[f] * [w, h]
        # a triangle stretched across a UV seam would smear the design over the texture
        span = np.ptp(A, 0).max()
        sp = np.linalg.norm(ppos[f[0]] - ppos[f[1]]) + np.linalg.norm(ppos[f[1]] - ppos[f[2]])
        if span > max(64, sp * 40):
            skipped += 1
            continue
        x0, y0 = np.floor(A.min(0)).astype(int)
        x1, y1 = np.ceil(A.max(0)).astype(int)
        x0, y0, x1, y1 = max(x0, 0), max(y0, 0), min(x1, w - 1), min(y1, h - 1)
        if x1 < x0 or y1 < y0:
            continue
        xs, ys = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        P = np.stack([xs.ravel(), ys.ravel()], 1)
        a, b, c = A
        v0, v1, v2 = b - a, c - a, P - a
        d00, d01, d11 = v0 @ v0, v0 @ v1, v1 @ v1
        den = d00 * d11 - d01 * d01
        if abs(den) < 1e-9:
            continue
        d20, d21 = v2 @ v0, v2 @ v1
        bv = (d11 * d20 - d01 * d21) / den
        bw = (d00 * d21 - d01 * d20) / den
        bu = 1 - bv - bw
        inside = (bu >= -1e-4) & (bv >= -1e-4) & (bw >= -1e-4)
        if not inside.any():
            continue
        bary = np.stack([bu, bv, bw], 1)[inside]
        uvp = bary @ puv[f]
        col = sample(patch, uvp)
        px = (P[inside] - 0.5).astype(int)
        cov = covered[px[:, 1], px[:, 0]]
        a_ = col[:, 3:4] / 255
        out[px[:, 1], px[:, 0], :3] = out[px[:, 1], px[:, 0], :3] * (1 - a_) + col[:, :3] * a_
        out[px[:, 1], px[:, 0], 3] = np.maximum(out[px[:, 1], px[:, 0], 3], col[:, 3])
        covered[px[:, 1], px[:, 0]] = np.maximum(cov, a_[:, 0])
    rep = dict(patch_verts=len(ppos), faces=len(pfaces), skipped=skipped,
               max_dist=float(dist.max()), uv_box=[np.round(tuv.min(0), 3).tolist(), np.round(tuv.max(0), 3).tolist()],
               covered_px=int((covered > 0.05).sum()))
    return encode_into(diffuse_tex, out), rep, out

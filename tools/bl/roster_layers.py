"""Bake static Br?tal Legend material layers into the diffuse atlas."""
import numpy as np
from PIL import Image


def sample(image, uv):
    """Bilinear repeat sampling in the same top-down UV convention as the GLB."""
    h, w = image.shape[:2]
    texel = uv * (w, h) - .5
    origin = np.floor(texel).astype(int)
    x, y = origin.T
    a, b = (texel - origin).T[:, :, None]
    return ((image[y % h, x % w] * (1 - a) + image[y % h, (x + 1) % w] * a) * (1 - b)
            + (image[(y + 1) % h, x % w] * (1 - a) + image[(y + 1) % h, (x + 1) % w] * a) * b)


def remap(layer, size, parts, tile):
    """Rasterize detail UVs through the base UV triangles and pad the seams."""
    w, h = size
    image = np.zeros((h, w, 4), np.float32)
    covered = np.zeros((h, w), bool)
    for part in parts:
        for face in part.faces:
            target = part.uv[face] * (w, h) - .5
            detail = part.uv_detail[face]
            if not np.isfinite(detail).all():
                raise ValueError("Non-finite secondary UV")
            if np.ptp(detail, axis=0).max() < 1e-6:
                continue
            a, b, c = target
            edge = np.array([b - a, c - a])
            det = np.linalg.det(edge)
            if abs(det) < 1e-6:
                continue
            lo = np.ceil(target.min(0)).astype(int)
            hi = np.floor(target.max(0)).astype(int)
            xx, yy = np.meshgrid(np.arange(lo[0], hi[0] + 1), np.arange(lo[1], hi[1] + 1))
            coords = np.column_stack((xx.ravel(), yy.ravel()))
            bary = (coords - a) @ np.linalg.inv(edge)
            keep = (bary.min(1) >= -1e-6) & (bary.sum(1) <= 1 + 1e-6)
            x, y = coords[keep].T
            x, y = x % w, y % h
            values = sample(layer, (detail[0] + bary[keep] @ (detail[1:] - detail[0])) * tile)
            stronger = ~covered[y, x] | (values[:, 3] > image[y, x, 3])
            image[y[stronger], x[stronger]] = values[stronger]
            covered[y, x] = True
    for _ in range(4):
        padded = covered.copy()
        for axis, shift in ((0, -1), (0, 1), (1, -1), (1, 1)):
            pad = np.roll(covered, shift, axis) & ~padded
            yy, xx = np.nonzero(pad)
            if axis == 0:
                image[yy, xx] = image[(yy - shift) % h, xx]
            else:
                image[yy, xx] = image[yy, (xx - shift) % w]
            padded |= pad
        covered = padded
    return image


def mask_image(size, parts):
    """Rasterize the parts' per-vertex layer masks (Part.layer_mask) through their base UVs,
    padded like remap(); 0 where no triangle of these parts lies, or None without masks."""
    if not parts or any(p.layer_mask is None for p in parts):
        return None
    w, h = size
    image = np.zeros((h, w), np.float32)
    covered = np.zeros((h, w), bool)
    for part in parts:
        for face in part.faces:
            target = part.uv[face] * (w, h) - .5
            a, b, c = target
            edge = np.array([b - a, c - a])
            if abs(np.linalg.det(edge)) < 1e-6:
                continue
            lo = np.ceil(target.min(0)).astype(int)
            hi = np.floor(target.max(0)).astype(int)
            xx, yy = np.meshgrid(np.arange(lo[0], hi[0] + 1), np.arange(lo[1], hi[1] + 1))
            coords = np.column_stack((xx.ravel(), yy.ravel()))
            bary = (coords - a) @ np.linalg.inv(edge)
            keep = (bary.min(1) >= -1e-6) & (bary.sum(1) <= 1 + 1e-6)
            x, y = coords[keep].T % [[w], [h]]
            m = part.layer_mask[face]
            values = m[0] + bary[keep] @ (m[1:] - m[0])
            # where UV islands overlap (mirrored halves), the stronger mask wins
            image[y, x] = np.where(covered[y, x], np.maximum(image[y, x], values), values)
            covered[y, x] = True
    for _ in range(4):
        padded = covered.copy()
        for axis, shift in ((0, -1), (0, 1), (1, -1), (1, 1)):
            pad = np.roll(covered, shift, axis) & ~padded
            yy, xx = np.nonzero(pad)
            if axis == 0:
                image[yy, xx] = image[(yy - shift) % h, xx]
            else:
                image[yy, xx] = image[yy, (xx - shift) % w]
            padded |= pad
        covered = padded
    return image


def bake(base, overlay, parts, color, strength, tile, detail_uv, mode):
    size = base.size if base else overlay.size
    if not base:
        base = Image.new("RGBA", size, (255, 255, 255, 255))
    if detail_uv and min(size) < 512:
        size = tuple(v * max(1, 512 // min(size)) for v in size)
        base = base.resize(size, Image.Resampling.BILINEAR)
    src = np.asarray(base.convert("RGBA"), np.float32) / 255
    layer = np.asarray(overlay.convert("RGBA"), np.float32) / 255
    if detail_uv:
        detail = remap(layer, size, parts, tile)
    else:
        w, h = size
        x, y = np.meshgrid((np.arange(w) + .5) / w, (np.arange(h) + .5) / h)
        detail = sample(layer, np.column_stack((x.ravel(), y.ravel())) * tile).reshape(h, w, 4)
    base_rgb = src[..., :3] * color
    rgb = detail[..., :3]
    if mode == "kLBM_LinearLightDecal":
        rgb = np.clip(base_rgb + 2 * rgb - 1, 0, 1)
    alpha = np.clip(detail[..., 3:] * strength, 0, 1)
    mask = mask_image(size, parts)
    if mask is not None:
        alpha = alpha * mask[..., None]
    src[..., :3] = (1 - alpha) * base_rgb + alpha * rgb
    return Image.fromarray(np.round(np.clip(src, 0, 1) * 255).astype(np.uint8))

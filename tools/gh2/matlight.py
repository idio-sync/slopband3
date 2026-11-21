"""The lighting fields of the Mats glTFMilo writes, set from the source game's materials.

glTFMilo gives every Mat specular (1, 1, 1) at power 0, specular2 (1, 1, 1) at power 0, no
specular map and no rim. RB3 floors the power at 0.5 (PS c2.w), so every point light added about
0.4 of its colour over the whole side of a character facing it, nearly whatever the angle: the
GH characters looked flat and evenly lit next to RB3's own (whose clothes have specular maps and
powers of 10-50). The exporters now hand glTFMilo each GH material's specular map
(KHR_materials_specular's colour texture: glTFMilo writes it as `<material>_spec.tex`) and write
`<prefab>.light.json` beside the glb with what glTF can't carry (glTFMilo takes the power from
specularFactor, which glTF caps at 1); `patch` writes those values into the milo's Mats in place
(the fields are fixed-size, so nothing else moves).

Per material, any of:
    "color":     [r, g, b, a]       the material colour (PS c0; times the texture)
    "specular":  [r, g, b, power]   PS c2 (times the specular map's rgb; power times its alpha)
    "specular2": [r, g, b, power]   PS c19: the hair shader's broad strand sheen
    "rim":       [r, g, b, power]   the rim light (RB3's skin: a warm edge where a light is behind)

usage: python -I matlight.py <milo> [<light.json>]   (prints the Mats' lighting fields; with a
       sidecar, patches the milo and prints them again)
"""
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import milo  # noqa: E402

EXT = ".light.json"
FIELDS = {"color": ("color", None), "specular": ("specular_rgb", "specular_power"),
          "specular2": ("specular2_rgb", "specular2_power"), "rim": ("rim_rgb", "rim_power")}

# RB3's own values (char/main: every head skin Mat; male_hair_* and female_hair_* hair Mats)
RB3_SKIN_RIM = [0.925, 0.157, 0.027, 3.0]
RB3_HAIR_SPECULAR = [0.235, 0.275, 0.314, 20.0]
RB3_HAIR_SPECULAR2 = [0.204, 0.118, 0.180, 10.0]
NO_SPECULAR = [0.0, 0.0, 0.0, 10.0]
# A specular map is kept at this size at most: highlights don't need the diffuse's detail, and
# glTFMilo gives each material its own copy (DXT5, a byte a texel).
SPEC_MAP_MAX = 512
# GH3's powers reach 100-255; RB3 normalises its highlight by (power + 2) / 2pi, so a power that
# high makes a pin-point several times the light's colour. RB3's own characters stay within 50.
MAX_POWER = 60.0
# The GH games' highlights aren't normalised (a plain pow), RB3's are: a material's specular
# colour is scaled so its peak is at most what RB3's normalisation gives at power 10 (about
# 1.9x), the power the highlight's spread is still kept at. Without it GH3's skin at power 60-100
# shone like wet plastic in the venues.
PEAK_POWER = 10.0


def normalisation(power):
    """RB3's specular normalisation, (power + 2) / 2pi (shade.hlsli's spec_norm)."""
    return power * 0.159155 + 0.31831


def kind_of(material_name):
    """glTFMilo's shader variation from the name: "_skin" 1, "_hair" 2."""
    return "skin" if "_skin" in material_name else "hair" if "_hair" in material_name else ""


def entry(material_name, has_spec_map, specular=None, specular2=None, color=None, gloss=1.0):
    """A material's sidecar entry. Without a specular map a material gets no specular (rather
    than glTFMilo's white one at power 0); hair gets RB3's hair sheen unless given its own; skin
    gets RB3's skin rim. `gloss` is the specular map's mean alpha (RB3 multiplies the power by
    it), for the peak's scale."""
    kind = kind_of(material_name)
    e = {}
    if kind == "hair":
        e["specular"] = list(specular or RB3_HAIR_SPECULAR)
        e["specular2"] = list(specular2 or RB3_HAIR_SPECULAR2)
    elif has_spec_map and specular is not None:
        e["specular"] = list(specular)
    else:
        e["specular"] = list(NO_SPECULAR)
    e["specular"][3] = float(min(max(e["specular"][3], 1.0), MAX_POWER))
    if kind != "hair":
        k = min(1.0, normalisation(PEAK_POWER) / normalisation(max(e["specular"][3] * gloss, 0.5)))
        e["specular"][:3] = [c * k for c in e["specular"][:3]]
    if kind != "hair":
        e["specular2"] = [0.0, 0.0, 0.0, 10.0]
    if kind == "skin":
        e["rim"] = list(RB3_SKIN_RIM)
    if color is not None:
        e["color"] = [float(c) for c in color]
    return {k: [round(float(x), 4) for x in v] for k, v in e.items()}


def spec_map_image(arr):
    """A specular map's pixels (H x W x 3|4 uint8) at SPEC_MAP_MAX a side at most, sides kept
    multiples of 4 (glTFMilo needs them)."""
    import numpy as np
    from PIL import Image
    h, w = arr.shape[:2]
    s = min(1.0, SPEC_MAP_MAX / max(h, w))
    nw, nh = max(4, int(round(w * s / 4)) * 4), max(4, int(round(h * s / 4)) * 4)
    if (nw, nh) == (w, h):
        return np.ascontiguousarray(arr)
    mode = "RGBA" if arr.shape[2] == 4 else "RGB"
    return np.asarray(Image.fromarray(arr, mode).resize((nw, nh), Image.LANCZOS))


def gloss_of(arr):
    """A specular map's mean alpha, 0..1 (1 without alpha)."""
    return float(arr[..., 3].mean()) / 255.0 if arr.shape[2] == 4 else 1.0


def specular_extension(texture_index):
    """The glTF material extension that gives glTFMilo the specular map (factor and colour
    factor at their defaults, 1; `patch` sets the power and colour)."""
    return {"KHR_materials_specular": {"specularColorTexture": {"index": texture_index}}}


def write(path, mats):
    with open(path, "w", encoding="utf-8") as f:
        json.dump(mats, f, indent=1, sort_keys=True)
    return path


def _mats(b, e=">"):
    """[(name, start, end)] of the Mats in an uncompressed v28 milo body."""
    r = milo.Reader(b, e)
    if r.u32() != 28:
        raise ValueError("milo v28 expected")
    r.sym(), r.sym()
    r.u32(), r.u32()
    n = r.u32()
    ents = [(r.sym(), r.sym()) for _ in range(n)]
    out, p = [], r.p
    for i in range(n + 1):
        q = b.find(milo.MARKER, p)
        if q < 0:
            raise ValueError("fewer objects than the table lists")
        if i and ents[i - 1][0] == "Mat":
            out.append((ents[i - 1][1], p, q))
        p = q + 4
    return out


def read(milo_path):
    """{Mat name: milo.read_mat's dict} of an uncompressed milo (glTFMilo's)."""
    d = milo.MiloDir(milo_path)
    return {nm: d.get(nm) for nm in d.names("Mat")}


def patch(milo_path, mats, note=print):
    """Write each listed Mat's fields into the milo in place; every listed Mat must be there.
    Returns the number of Mats changed."""
    with open(milo_path, "rb") as f:
        raw = bytearray(f.read())
    magic, start = struct.unpack_from("<II", raw, 0)
    if magic != 0xCABEDEAF:
        raise ValueError(f"{milo_path}: not an uncompressed milo (glTFMilo's output)")
    e = ">"
    body = bytes(raw[start:])
    found = {nm: (a, q) for nm, a, q in _mats(body, e)}
    missing = sorted(set(mats) - set(found))
    if missing:
        raise ValueError(f"Mats not in {os.path.basename(milo_path)}: {missing}")
    changed = 0
    for nm, want in mats.items():
        a, q = found[nm]
        m = milo.read_mat(milo.Reader(body[a:q], e), 28)
        if m["mat_rev"] != 68:
            raise ValueError(f"{nm}: Mat rev {m['mat_rev']}, 68 expected")
        for key, v in want.items():
            rgb_f, pow_f = FIELDS[key]
            if pow_f is None:
                struct.pack_into(e + "4f", raw, start + a + m["_at"][rgb_f], *v)
            else:
                struct.pack_into(e + "3f", raw, start + a + m["_at"][rgb_f], *v[:3])
                struct.pack_into(e + "f", raw, start + a + m["_at"][pow_f], v[3])
        changed += 1
    with open(milo_path, "wb") as f:
        f.write(bytes(raw))
    # read back as the tools read milos
    back = read(milo_path)
    for nm, want in mats.items():
        for key, v in want.items():
            rgb_f, pow_f = FIELDS[key]
            got = list(back[nm][rgb_f]) + ([back[nm][pow_f]] if pow_f else [])
            if any(abs(x - y) > 1e-4 for x, y in zip(got, v)):
                raise AssertionError(f"{nm}.{key} reads back {got}, not {v}")
    note(f"lit {os.path.basename(milo_path)}: {changed} Mats")
    return changed


def describe(m):
    f = lambda v: "(" + ", ".join(f"{x:.3f}" for x in v) + ")"  # noqa: E731
    return (f"var {m.get('shader_variation')} color {f(m['color'])} specular {f(m['specular_rgb'])} "
            f"pow {m['specular_power']:.1f} map {m['specular_map'] or '-'} specular2 {f(m['specular2_rgb'])} "
            f"pow {m['specular2_power']:.1f} rim {f(m['rim_rgb'])} pow {m['rim_power']:.1f}")


def main():
    path = sys.argv[1]
    if len(sys.argv) > 2:
        with open(sys.argv[2], encoding="utf-8") as f:
            patch(path, json.load(f))
    for nm, m in read(path).items():
        print(f"{nm:40s} {describe(m)}")


if __name__ == "__main__":
    main()

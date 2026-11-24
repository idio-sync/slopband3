"""The lighting fields of the Mats glTFMilo writes, set from the source game's materials.

glTFMilo gives every Mat specular (1, 1, 1) at power 0, specular2 (1, 1, 1) at power 0, no
specular map and no rim. RB3 floors the power at 0.5 (PS c2.w), so every point light added about
0.4 of its colour over the whole side of a character facing it, nearly whatever the angle: the
GH characters looked flat and evenly lit next to RB3's own (whose clothes have specular maps and
powers of 10-50). The exporters now hand glTFMilo each GH material's specular map
(KHR_materials_specular's colour texture: glTFMilo writes it as `<material>_spec.tex`) and write
`<prefab>.light.json` beside the glb with what glTF can't carry (glTFMilo takes the power from
specularFactor, which glTF caps at 1); `patch` writes those values into the milo's Mats.

Per material, any of:
    "color":         [r, g, b, a]       the material colour (PS c0; times the texture)
    "specular":      [r, g, b, power]   PS c2 (times the specular map's rgb; power times its alpha)
    "specular2":     [r, g, b, power]   PS c19: the hair shader's broad strand sheen
    "rim":           [r, g, b, power]   the rim light (RB3's skin: a warm edge where a light is behind)
    "environ":       {"map", "falloff", "specmask"}   an environment cube (metal)
    "normal_detail": {"map", "tiling", "strength"} or null   a detail normal map (null: none)

RB3's skin and hair detail and its instruments' environment cube aren't copied: the Mats name
RB3's own objects, which live in `char/main/shared/colorpalettes.milo` (a RndDir the game keeps
loaded). RB3's own outfits do the same: char_shared's skin Mats and every hair resource milo
name `poredetail_norm.tex` / `hair_detail_normals.tex` without holding them, the instruments
`instruments.cube`. `patch` gives each skin Mat (shader variation 1) and hair Mat (2) with a
normal map RB3's detail unless its sidecar entry says otherwise, at a tiling that puts the
detail at the size RB3's has on its own heads and hair (the Mat's inches of surface per UV unit
against RB3's).

Symbols change a Mat's length, so `patch` rebuilds the changed Mats and the container's block
table; every other object keeps its bytes (checked after writing, as are the Mats' other fields).

usage: python -I matlight.py <milo> [<light.json>] [--no-detail]   (prints the Mats' lighting
       fields; with a sidecar, patches the milo and prints them again)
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

# RB3's detail normal maps: char_shared's skin Mats (tiling 9, strength 1; the skin shader puts
# it in the specular only) and the hair resource milos' (tiling 7, strength 0.3-0.4).
SKIN_DETAIL = {"map": "poredetail_norm.tex", "tiling": 9.0, "strength": 1.0}
HAIR_DETAIL = {"map": "hair_detail_normals.tex", "tiling": 7.0, "strength": 0.4}
# Inches of surface per UV unit (sqrt(world area / UV area)) where RB3 uses those tilings: its
# heads (male 18.2, female 16.6) and hair (bedhead 32.6, billyidol 32.5, longstraight 29.4,
# long 38.0). A GH Mat's tiling is RB3's times its own inches per UV over these, so the pores
# and strands come out the size they are on RB3's characters.
RB3_SKIN_IN_PER_UV = 17.4
RB3_HAIR_IN_PER_UV = 33.1
TILING_RANGE = (1.0, 80.0)
# RB3's instruments' environment cube and flags (every guitar, bass and most drum Mats:
# instruments.cube, falloff on, specmask off). The reflection is cube.rgb x cube.a, times
# (1 - N.V) with the falloff, added to the diffuse texture before lighting
# (out/research/m2_shader_ucode.md 6).
ENVIRON = {"map": "instruments.cube", "falloff": True, "specmask": False}


def normalisation(power):
    """RB3's specular normalisation, (power + 2) / 2pi (shade.hlsli's spec_norm)."""
    return power * 0.159155 + 0.31831


def kind_of(material_name):
    """glTFMilo's shader variation from the name: "_skin" 1, "_hair" 2."""
    return "skin" if "_skin" in material_name else "hair" if "_hair" in material_name else ""


def entry(material_name, has_spec_map, specular=None, specular2=None, color=None, gloss=1.0, environ=False):
    """A material's sidecar entry. Without a specular map a material gets no specular (rather
    than glTFMilo's white one at power 0); hair gets RB3's hair sheen unless given its own; skin
    gets RB3's skin rim. `gloss` is the specular map's mean alpha (RB3 multiplies the power by
    it), for the peak's scale. `environ`: the source game's material reflects an environment
    map (metal): RB3's instruments' cube."""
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
    out = {k: [round(float(x), 4) for x in v] for k, v in e.items()}
    if environ:
        out["environ"] = dict(ENVIRON)
    return out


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


# ---- detail maps ---------------------------------------------------------------------------------

def mat_geometry(d):
    """{Mat name: (inches of surface per UV unit, strands-along-v share)} over the Mats' meshes
    in a MiloDir. The second is, over the triangles that hang (not near-horizontal), the
    area-weighted |z| of the surface's +v direction against its +u's: hair cards whose strands
    run down v (RB3's long hair and nearly all the GH hair) score above 0.5."""
    import numpy as np
    acc = {}
    for nm in d.names("Mesh"):
        try:
            m = d.get(nm)
        except Exception:  # noqa: BLE001 - a mesh milo.py can't read adds nothing
            continue
        if m.get("pos") is None or not len(m.get("faces", [])):
            continue
        p, uv, f = m["pos"], m["uv"], m["faces"]
        e1, e2 = p[f[:, 1]] - p[f[:, 0]], p[f[:, 2]] - p[f[:, 0]]
        t1, t2 = uv[f[:, 1]] - uv[f[:, 0]], uv[f[:, 2]] - uv[f[:, 0]]
        cr = np.cross(e1, e2)
        wa = 0.5 * np.linalg.norm(cr, axis=1)
        det = t1[:, 0] * t2[:, 1] - t1[:, 1] * t2[:, 0]
        ok = (np.abs(det) > 1e-10) & (wa > 1e-9)
        r = 1.0 / np.where(ok, det, 1.0)
        du = (e1 * t2[:, 1:2] - e2 * t1[:, 1:2]) * r[:, None]
        dv = (e2 * t1[:, 0:1] - e1 * t2[:, 0:1]) * r[:, None]
        nz = np.abs(cr[:, 2]) / np.maximum(2 * wa, 1e-12)
        hang = ok & (nz < 0.6)
        cu = np.abs(du[:, 2]) / np.maximum(np.linalg.norm(du, axis=1), 1e-12)
        cv = np.abs(dv[:, 2]) / np.maximum(np.linalg.norm(dv, axis=1), 1e-12)
        a = acc.setdefault(m["mat"], [0.0, 0.0, 0.0, 0.0])
        a[0] += float(wa[ok].sum())
        a[1] += float((0.5 * np.abs(det))[ok].sum())
        a[2] += float((wa * hang * cv).sum())
        a[3] += float((wa * hang * (cu + cv)).sum())
    return {k: ((w / t) ** 0.5 if t > 0 else 0.0, (v / s) if s > 0 else 0.5) for k, (w, t, v, s) in acc.items()}


def detail_for(m, geom):
    """RB3's detail for a Mat of glTFMilo's (milo.read_mat's dict): skin (variation 1) or hair
    (2) with a normal map (the detail only bends a normal map's normal) and meshes; hair only
    where its strands run down v (the detail's strands do). (entry or None, why)."""
    var = m.get("shader_variation")
    if var not in (1, 2):
        return None, ""
    if not m.get("normal_map"):
        return None, "no normal map"
    g = geom.get(m["name"])
    if not g or g[0] <= 0:
        return None, "no meshes"
    in_per_uv, along_v = g
    if var == 2 and along_v < 0.5:
        return None, f"strands not along v ({along_v:.2f})"
    base, ref = (SKIN_DETAIL, RB3_SKIN_IN_PER_UV) if var == 1 else (HAIR_DETAIL, RB3_HAIR_IN_PER_UV)
    t = min(max(base["tiling"] * in_per_uv / ref, TILING_RANGE[0]), TILING_RANGE[1])
    return {"map": base["map"], "tiling": round(t, 2), "strength": base["strength"]}, \
        f"{in_per_uv:.1f} in/UV"


# ---- the container -------------------------------------------------------------------------------

def _split(raw):
    """(header, start, block sizes, body) of an uncompressed milo (glTFMilo's)."""
    magic, start, nblk, _ = struct.unpack_from("<IIII", raw, 0)
    if magic != 0xCABEDEAF:
        raise ValueError("not an uncompressed milo (glTFMilo's output)")
    sizes = list(struct.unpack_from(f"<{nblk}I", raw, 16))
    if any(s & 0xFF000000 for s in sizes):
        raise ValueError("block flags not expected in an uncompressed milo")
    return raw[:start], start, sizes, raw[start:start + sum(sizes)]


def _objects(b, e=">"):
    """[(class, name, start, end)] of a v28 body's objects, end at the marker (excluded)."""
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
        if i:
            out.append((ents[i - 1][0], ents[i - 1][1], p, q))
        p = q + 4
    if p != len(b):
        raise ValueError(f"{len(b) - p} bytes after the last object")
    return out


def _sym(s):
    v = s.encode("latin-1")
    return struct.pack(">I", len(v)) + v


def mat_bytes(chunk, m, want, e=">"):
    """A rev 68 Mat's bytes with `want`'s fields set (m: milo.read_mat of `chunk`)."""
    at = m["_at"]
    edits = []      # (offset, old length, new bytes)
    for key, v in want.items():
        if key in FIELDS:
            rgb_f, pow_f = FIELDS[key]
            if pow_f is None:
                edits.append((at[rgb_f], 16, struct.pack(e + "4f", *v)))
            else:
                edits.append((at[rgb_f], 12, struct.pack(e + "3f", *v[:3])))
                edits.append((at[pow_f], 4, struct.pack(e + "f", v[3])))
        elif key == "environ":
            v = v or {"map": "", "falloff": False, "specmask": False}
            edits.append((at["environ_map"], 4 + len(m["environ_map"]), _sym(v["map"])))
            edits.append((at["tail_unk0"], 2, bytes([int(bool(v["falloff"])), int(bool(v["specmask"]))])))
        elif key == "normal_detail":
            v = v or {"map": "", "tiling": 1.0, "strength": 0.0}
            edits.append((at["normal_detail_tiling"], 8, struct.pack(e + "2f", v["tiling"], v["strength"])))
            edits.append((at["normal_detail_map"], 4 + len(m["normal_detail_map"]), _sym(v["map"])))
        else:
            raise ValueError(f"unknown Mat field {key!r}")
    out = bytearray(chunk)
    for off, n, new in sorted(edits, key=lambda x: -x[0]):
        out[off:off + n] = new
    return bytes(out)


def _rewrite(raw, new_chunks, e=">"):
    """The milo with the named objects' bytes replaced; the block table keeps its boundaries
    (one inside a changed object moves to its end)."""
    head, start, sizes, b = _split(raw)
    objs = _objects(b, e)
    changes = sorted((a, q, new_chunks[nm]) for _, nm, a, q in objs if nm in new_chunks)
    body, prev = bytearray(), 0
    for a, q, new in changes:
        body += b[prev:a] + new
        prev = q
    body += b[prev:]

    def moved(x):
        d = 0
        for a, q, new in changes:
            if x <= a:
                break
            d += len(new) - (q - a)
            if x < q:            # inside a changed object: to its end
                return q + d
        return x + d

    ends, acc = [], 0
    for s in sizes:
        acc += s
        ends.append(acc)
    new_sizes, last = [], 0
    for x in ends:
        y = moved(x)
        new_sizes.append(y - last)
        last = y
    if sum(new_sizes) != len(body) or min(new_sizes) <= 0:
        raise AssertionError("block table doesn't add up")
    hdr = bytearray(head)
    struct.pack_into("<I", hdr, 12, max(new_sizes))
    struct.pack_into(f"<{len(new_sizes)}I", hdr, 16, *new_sizes)
    return bytes(hdr) + bytes(body)


# ---- patch ---------------------------------------------------------------------------------------

def read(milo_path):
    """{Mat name: milo.read_mat's dict} of an uncompressed milo (glTFMilo's)."""
    d = milo.MiloDir(milo_path)
    return {nm: d.get(nm) for nm in d.names("Mat")}


def _same(a, b):
    if isinstance(a, (tuple, list)):
        return len(a) == len(b) and all(_same(x, y) for x, y in zip(a, b))
    if isinstance(a, float):
        return abs(a - b) <= 1e-4
    if hasattr(a, "shape"):
        import numpy as np
        return np.allclose(a, b)
    return a == b


def _wanted(key, v):
    """{read_mat field: value} a sidecar key sets."""
    if key in FIELDS:
        rgb_f, pow_f = FIELDS[key]
        return {rgb_f: list(v)} if pow_f is None else {rgb_f: list(v[:3]), pow_f: v[3]}
    if key == "environ":
        v = v or {"map": "", "falloff": False, "specmask": False}
        return {"environ_map": v["map"], "tail_unk0": bytes([int(bool(v["falloff"])), int(bool(v["specmask"]))])}
    v = v or {"map": "", "tiling": 1.0, "strength": 0.0}
    return {"normal_detail_map": v["map"], "normal_detail_tiling": v["tiling"],
            "normal_detail_strength": v["strength"]}


def patch(milo_path, mats, note=print, detail=True):
    """Write each listed Mat's fields into the milo; every listed Mat must be there. With
    `detail`, skin and hair Mats also get RB3's detail normal map (detail_for) unless their
    entry sets "normal_detail" (null: none). Returns the number of Mats changed."""
    with open(milo_path, "rb") as f:
        raw = f.read()
    e = ">"
    d = milo.MiloDir(milo_path)
    before = {nm: d.get(nm) for nm in d.names("Mat")}
    missing = sorted(set(mats) - set(before))
    if missing:
        raise ValueError(f"Mats not in {os.path.basename(milo_path)}: {missing}")
    want = {nm: dict(v) for nm, v in mats.items()}
    if detail:
        geom = mat_geometry(d)
        for nm, m in before.items():
            if "normal_detail" in want.get(nm, {}):
                continue
            nd, why = detail_for(m, geom)
            if nd:
                want.setdefault(nm, {})["normal_detail"] = nd
                note(f"  {nm}: {nd['map']} tiling {nd['tiling']} strength {nd['strength']} ({why})")
            elif why:
                note(f"  {nm}: no detail map ({why})")
    for nm in want:
        if before[nm]["mat_rev"] != 68:
            raise ValueError(f"{nm}: Mat rev {before[nm]['mat_rev']}, 68 expected")
    new_chunks = {nm: mat_bytes(d.data[nm], before[nm], w, e) for nm, w in want.items()}
    out = _rewrite(raw, new_chunks, e)
    with open(milo_path, "wb") as f:
        f.write(out)
    # read back as the tools read milos: every other object byte for byte, each Mat's fields
    d2 = milo.MiloDir(milo_path)
    if d2.entries != d.entries:
        raise AssertionError("the object table changed")
    for t, nm in d.entries:
        if nm not in new_chunks and d2.data[nm] != d.data[nm]:
            raise AssertionError(f"{t} {nm} changed")
    for nm, w in want.items():
        got = d2.get(nm)
        expect = dict(before[nm])
        for key, v in w.items():
            expect.update(_wanted(key, v))
        for k, v in expect.items():
            if k.startswith("_") or k in ("class", "name"):
                continue
            if not _same(v, got[k]):
                raise AssertionError(f"{nm}.{k} reads back {got[k]}, not {v}")
        if got.get("_left"):
            raise AssertionError(f"{nm}: {got['_left']} bytes left over")
    note(f"lit {os.path.basename(milo_path)}: {len(want)} Mats "
         f"({sum('normal_detail' in w and w['normal_detail'] is not None for w in want.values())} with a detail map, "
         f"{sum(bool(w.get('environ')) for w in want.values())} with an environment map)")
    return len(want)


def describe(m):
    f = lambda v: "(" + ", ".join(f"{x:.3f}" for x in v) + ")"  # noqa: E731
    s = (f"var {m.get('shader_variation')} color {f(m['color'])} specular {f(m['specular_rgb'])} "
         f"pow {m['specular_power']:.1f} map {m['specular_map'] or '-'} specular2 {f(m['specular2_rgb'])} "
         f"pow {m['specular2_power']:.1f} rim {f(m['rim_rgb'])} pow {m['rim_power']:.1f}")
    if m.get("normal_detail_map"):
        s += (f" detail {m['normal_detail_map']} x{m['normal_detail_tiling']:.2f} "
              f"str {m['normal_detail_strength']:.2f}")
    if m.get("environ_map"):
        s += f" environ {m['environ_map']} flags {m['tail_unk0'].hex()}"
    return s


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    path = args[0]
    if len(args) > 1:
        with open(args[1], encoding="utf-8") as f:
            patch(path, json.load(f), detail="--no-detail" not in sys.argv)
    for nm, m in read(path).items():
        print(f"{nm:40s} {describe(m)}")


if __name__ == "__main__":
    main()

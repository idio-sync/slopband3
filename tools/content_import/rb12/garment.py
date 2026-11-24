"""Rock Band 2 garments Rock Band 3 has nothing like, as RB3 outfit items.

usage: garment.py <extract root> <out game dir> <gender> <category> <item> [...]
       (as a module: build(ext, out, gender, category, item) -> report)

An RB2 item (char/<g>/outfits/<cat>/gen/<item>) holds only its textures, a config and a
reference to its model, <base>/<base>_resource.milo; its directory's props tell the game which
of the model's materials take which texture. RB3 merges an outfit's file into the character
(BandCharacter's FileMerger) and draws what that file's character draws: loaded as the item, the
model is merged in RB3 (an item with its model as a subdir draws nothing). RB2's model carries its
own copy of the skeleton (Trans bone_*/exo_*); RB3's outfits carry none (their meshes name the
bones of char_shared's skeleton.milo, which the merge points at the character's), so the merge
keeps the copy and the meshes follow it, unanimated at the origin: nothing shows. band3 fixes
that at merge time for the items in clothes.txt (src/Hooks/classic_clothes.cpp, BandCharacter::
Filter: a classic item's bone the character has is pointed at the character's). Bones the
character hasn't got (RB2's bone_L-upperTwist2, bone_neckTwist, the women's breast and butt bones)
stay the file's, so the meshes are moved off them. So the item is made from the model:
  - the dir renamed to the item,
  - the item's textures added, and each material the props target given its diffuse texture in
    place of RB2's dummy_torso.tex,
  - each mesh's RB2-only bones retargeted to the RB3 bone they hang from, with that bone's own
    rest matrix (from RB2's meshes), so the vertices stay put (twist and jiggle are lost).
Everything stays RB2's (Milo v25, old object revisions), which RB3 loads.
"""
import collections
import glob
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
import miloinfo  # noqa: E402
import rb2mesh  # noqa: E402
from miloedit import Milo, bstr  # noqa: E402

# RB2 bone -> the RB3 bone it hangs from (or is the same as)
RETARGET = {
    "bone_L-upperTwist2.mesh": "bone_L-upperTwist1.mesh",
    "bone_R-upperTwist2.mesh": "bone_R-upperTwist1.mesh",
    "bone_L-upperTwist1.mesh": "bone_L-upperArm.mesh",
    "bone_R-upperTwist1.mesh": "bone_R-upperArm.mesh",
    "bone_neckTwist.mesh": "bone_neck.mesh",
    "bone_L-breast.mesh": "bone_spine3.mesh",
    "bone_R-breast.mesh": "bone_spine3.mesh",
    "bone_L-butt.mesh": "bone_pelvis.mesh",
    "bone_R-butt.mesh": "bone_pelvis.mesh",
}
# bones RB3 names but doesn't hand an outfit: retargeted even so
FORCE = set()
# exo bones sit on a bone (same world transform in RB2's files), so they take its rest matrix
SAME_AS = {"exo_pelvis.mesh": "bone_pelvis.mesh"}


def objects(path):
    """(milo, head bytes, count offset, dir data, [[class, name, bytes]]) of an RB2 milo."""
    m = Milo(path)
    d = m.stream()
    p, count_off, ents, table_end = next(h for h in dropobjs.headers(d) if h[0] == 0)
    segs = dropobjs.segments(d, table_end, len(ents))
    if not segs or segs[-1][1] != len(d):
        raise ValueError(f"{path}: objects don't split at markers")
    return m, d[:table_end], count_off, d[table_end:segs[0][0]], \
        [[t, nm, d[s:e]] for (t, nm, _, _), (s, e) in zip(ents, segs)]


def mesh_bones(blob):
    """(head up to the bone list, [(name, 48-byte matrix)], tail after it) of an RB2 mesh."""
    p, v, s, q, f = rb2mesh.find_layout(blob)
    r = q + 4 + f * 6
    n = struct.unpack_from(">I", blob, r)[0]          # part group sizes
    r += 4 + n
    head_end = r
    c = struct.unpack_from(">I", blob, r)[0]
    r += 4
    bones = []
    for _ in range(c):
        ln = struct.unpack_from(">I", blob, r)[0]
        bones.append((blob[r + 4:r + 4 + ln].decode(), blob[r + 4 + ln:r + 4 + ln + 48]))
        r += 4 + ln + 48
    return blob[:head_end], bones, blob[r:]


def rb3_skeleton(ext, gender=None):
    """The bones of RB3's character skeleton (char/main/skeleton.milo, both genders): what an
    outfit's bones resolve against. It has every bone RB2's outfits use (the arm and neck twist
    bones, the breast and butt jiggle bones, their exo_ bones), some spelt differently."""
    _, d = miloinfo.decompress(open(os.path.join(ext, "x_rb3", "char", "main", "gen", "skeleton.milo_xbox"),
                                    "rb").read())
    return {m.decode() for m in re.findall(rb"(?:bone|exo)_[A-Za-z0-9_\-]+\.mesh", d)}


def respell(objs, skeleton, report):
    """RB2 bones RB3 spells differently (exo_L-upperarm, RB3's exo_L-upperArm) take RB3's spelling,
    in the object table and wherever they're named (same length, so bytes swap in place)."""
    lower = {n.lower(): n for n in skeleton}
    names = {nm for t, nm, _ in objs if t == "Trans"}
    for nm in sorted(names):
        rb3 = lower.get(nm.lower())
        if nm in skeleton or not rb3 or rb3 == nm:
            continue
        old, new = bstr(nm), bstr(rb3)
        for o in objs:
            if o[1] == nm:
                o[1] = rb3
            o[2] = o[2].replace(old, new)
        report[(nm, rb3)] += 1


def rest_matrices(ext, gender):
    """bone -> its 48-byte rest matrix as RB2's meshes of that gender store it."""
    out = {}
    for f in glob.glob(os.path.join(ext, "x_rb2", "char", gender, "outfits", "*", "*", "gen", "*_resource.milo_xbox")):
        try:
            _, _, _, _, objs = objects(f)
        except Exception:  # noqa: BLE001
            continue
        for t, nm, b in objs:
            if t != "Mesh":
                continue
            try:
                _, bones, _ = mesh_bones(b)
            except Exception:  # noqa: BLE001
                continue
            for name, mtx in bones:
                out.setdefault(name, mtx)
    return out


def retarget(blob, skeleton, rest, cat, report):
    head, bones, tail = mesh_bones(blob)
    new = []
    for name, mtx in bones:
        target = name
        while (target not in skeleton or target in FORCE) and not target.startswith(f"bone_{cat}") \
                and target in RETARGET:
            target = RETARGET[target]
        if target != name:
            src = SAME_AS.get(target, target)
            if src not in rest:
                raise ValueError(f"no rest matrix for {target}")
            report[(name, target)] += 1
            mtx = rest[src]
        elif name not in skeleton and not name.startswith(f"bone_{cat}") and not name.startswith("exo_"):
            report[(name, "?")] += 1
        new.append((target, mtx))
    body = struct.pack(">I", len(new)) + b"".join(bstr(n) + m for n, m in new)
    return head + body + tail


PALETTES = "../../../shared/colorpalettes.milo"  # RB3's, from char/main/<cat>/<gender>
_palettes = {}


def palette_objects(ext):
    """name -> ColorPalette bytes: RB3's palettes (char/main/shared/colorpalettes), then RB2's for
    any RB3 lacks. The same revision and layout in both games (RB3 kept RB2's bytes)."""
    if not _palettes:
        import outfitmilo
        rb2 = objects(os.path.join(ext, "x_rb2", "char", "gen", "colorpalettes.milo_xbox"))[4]
        rb3 = outfitmilo.load(os.path.join(ext, "x_rb3", "char", "main", "shared", "gen",
                                           "colorpalettes.milo_xbox")).objs
        for t, nm, b in list(rb2) + list(rb3):
            if t == "ColorPalette":
                _palettes[nm] = b
    return _palettes


def with_palettes(ext, objs, report):
    """The palettes the item's OutfitConfig names, as objects of the item. An RB2 item names them
    in a colorpalettes subdir, and RB3 doesn't load the subdirs of an RB2 (Milo v25) item merged
    into a character: the palettes came out null, so no colour and no colour choice."""
    have = {nm for _, nm, _ in objs}
    want = set()
    for t, _, b in objs:
        if t == "OutfitConfig":
            want |= {m.decode() for m in re.findall(rb"[A-Za-z0-9_]+\.pal", b)}
    pals = palette_objects(ext)
    for nm in sorted(want - have):
        if nm in pals:
            objs.append(["ColorPalette", nm, pals[nm]])
            report[("palette", nm)] += 1
        else:
            report[("palette missing", nm)] += 1


MARK = b"\xad\xde\xad\xde"
_rb3_objs = {}


def rb3_object(ext, rel, name):
    """An object's bytes from an RB3 milo (cached)."""
    if rel not in _rb3_objs:
        import outfitmilo
        _rb3_objs[rel] = {nm: b for _, nm, b in outfitmilo.load(os.path.join(ext, "x_rb3", rel)).objs}
    return _rb3_objs[rel][name]


def _rstr(b, p):
    n = struct.unpack_from(">I", b, p)[0]
    return b[p + 4:p + 4 + n].decode(), p + 4 + n


def old_config(b):
    """[(color index, [(mat, primary palette, secondary palette, [texs])])] of an RB2 (rev 3)
    OutfitConfig: per colour option, the materials it colours (RB3: OldColorOption)."""
    if struct.unpack_from(">I", b, 0)[0] != 3:
        raise ValueError("not a rev-3 OutfitConfig")
    def u32(p):
        return struct.unpack_from(">I", b, p)[0], p + 4

    p = 4 + 4
    _, p = _rstr(b, p)          # Hmx::Object: type
    p += 4 + 1                  # no props, and a byte
    out = []
    count, p = u32(p)
    for _ in range(count):
        idx, p = u32(p)
        n, p = u32(p)
        opts = []
        for _ in range(n):
            mat, p = _rstr(b, p)
            pri, p = _rstr(b, p)
            sec, p = _rstr(b, p)
            t, p = u32(p)
            texs = []
            for _ in range(t):
                x, p = _rstr(b, p)
                texs.append(x)
            opts.append((mat, pri, sec, texs))
        out.append((idx, opts))
    return out


def item_masks(dir_data):
    """{material: two-colour mask texture} the item's props set (target ... two_color_mask)."""
    s = [m.decode() for m in re.findall(rb"[A-Za-z0-9_./]{3,80}", dir_data)]
    out, mat = {}, None
    for i, w in enumerate(s):
        if w.startswith("target") and i + 1 < len(s) and s[i + 1].endswith(".mat"):
            mat = s[i + 1]
        elif w.startswith("two_color_mask") and mat and i + 1 < len(s) and s[i + 1].endswith(".tex"):
            out[mat] = s[i + 1]
    return out


def config_bytes(colors, rows):
    """An OutfitConfig as RB3 reads rev 5: Hmx::Object, two colour indices, MatSwaps
    (mat, resource mat, diffuse, interp, mask, palette 1, option 1, palette 2, option 2, no
    textures)."""
    colors = list(colors) + [0, 0]
    body = struct.pack(">I", 5) + struct.pack(">I", 2) + bstr("") + b"\x00" * 5
    body += struct.pack(">ii", colors[0], colors[1]) + struct.pack(">I", len(rows))
    for mat, res, dif, itp, msk, p1, o1, p2, o2 in rows:
        body += b"".join(bstr(x) for x in (mat, res, dif, itp, msk, p1)) + struct.pack(">i", o1)
        body += bstr(p2) + struct.pack(">iI", o2, 0)
    return body + MARK


def empty_config():
    """An OutfitConfig with no colours. Every item needs one: the creator's colour panel
    (ChooseColorPanel::Load) reads the item's config when it's confirmed, and crashed on an
    item without (Tattoo Gloves, RB2's had none); with no colours it skips the panel."""
    return config_bytes([], [])


def palette_color(ext, pal, index):
    """(r, g, b) 0..1 of a ColorPalette's entry (the list is 16-byte r g b a floats at the end)."""
    b = palette_objects(ext)[pal]
    body = b[:-4] if b.endswith(MARK) else b
    # layout: ... u32 count, count x (r g b a); find the count that ends exactly at the end
    for start in range(len(body) - 4, 0, -4):
        c = struct.unpack_from(">I", body, start)[0]
        if 0 < c < 256 and start + 4 + c * 16 == len(body):
            r, g, bl, _ = struct.unpack_from(">4f", body, start + 4 + (index % c) * 16)
            return r, g, bl
    raise ValueError(f"{pal}: no colour list")


def bake_colors(ext, objs, by_name, options, report):
    """An item with a skin-override material (RB2's skinshader: the zigzag leggings) with its
    default colours baked into its textures and no OutfitConfig: RB3 tears its legs mesh apart
    when such an item's colours change in the closet (seen 2026-11-19, cause not found), so the
    item keeps RB2's default look (each material: its palette's default entry over the parts
    RB2 tinted; the skin strip, where the diffuse's alpha is 0, as painted)."""
    import numpy as np
    import patchbake
    for i, (idx, opts) in enumerate(options):
        for mat, pri, sec, _ in opts:
            pal = pri or sec
            mo = by_name.get(mat)
            if not pal or not mo or pal not in palette_objects(ext):
                continue
            texs = [t.decode() for t in re.findall(rb"[A-Za-z0-9_]+\.tex", mo[2])]
            diffuse = next((t for t in texs if t in by_name and not t.startswith("dummy_")), None)
            if not diffuse:
                continue
            col = np.array(palette_color(ext, pal, idx)) * 255.0
            tex = by_name[diffuse]
            img = patchbake.decode(tex[2])
            tint = img[:, :, 3:4] / 255.0 if b"skinshader" in mo[2] else 1.0
            out = img.copy()
            out[:, :, :3] = img[:, :, :3] * (tint * col / 255.0 + (1 - tint))
            out[:, :, 3] = 255.0
            tex[2] = patchbake.encode_into(patchbake.as_dxt5(tex[2]), out)
            report[("baked colour", f"{mat} {pal}[{idx}]")] += 1


def recolor(ext, objs, item_dir, report):
    """The item's RB2 OutfitConfig (rev 3) rewritten as RB3 reads a rev-5 one, so each material
    with two colours (a primary and a secondary palette: hair and its highlights, Studtallica's
    leather and denim, the satin gloves' cloth and metal) gets RB3's two-colour compose: RB2
    drew the second colour in the material's shader through a mask, which RB3's materials don't
    do, so RB3 had a second colour to offer and nowhere to put it. Its material shows an output
    texture (render target, as RB3's swap materials do) that OutfitConfig::MatSwap::Compose
    draws: the first colour; the second through the interp's alpha; white (the texture's own
    colours) through the mask's alpha; then times the diffuse. So RB2's mask (the second
    colour's parts) becomes the interp, and there's no mask (RB2 tinted everywhere); hair takes
    RB3's own hair interp, as RB3's hair does. Materials with one colour stay as RB3 reads the
    old config (the material's colour from its palette)."""
    import patchbake
    cfg = next((o for o in objs if o[0] == "OutfitConfig"), None)
    if not cfg or struct.unpack_from(">I", cfg[2], 0)[0] != 3:
        return
    options = old_config(cfg[2])
    by_name = {o[1]: o for o in objs}
    coloured = {mat for _, opts in options for mat, _, _, _ in opts}
    if any(b"skinshader" in by_name[m][2] for m in coloured if m in by_name):
        bake_colors(ext, objs, by_name, options, report)
        cfg[2] = empty_config()
        return
    swaps = {}                  # mat -> [pal1, opt1, pal2, opt2]
    for i, (_, opts) in enumerate(options):
        for mat, pri, sec, _ in opts:
            s = swaps.setdefault(mat, ["", 0, "", 0])
            if pri:
                s[0], s[1] = pri, i
            if sec:
                s[2], s[3] = sec, i
    by_name = {o[1]: o for o in objs}
    masks = item_masks(item_dir)
    rows = []
    for mat, (pal1, opt1, pal2, opt2) in swaps.items():
        row = [mat, mat, "", "", "", pal1, opt1, pal2, opt2]
        mo = by_name.get(mat)
        texs = [t.decode() for t in re.findall(rb"[A-Za-z0-9_]+\.tex", mo[2])] if mo else []
        diffuse = next((t for t in texs if t in by_name and not t.startswith("dummy_")), None)
        mask = masks.get(mat) or next((t for t in texs if "mask" in t and t in by_name), None)
        if pal2 and not pal1:
            # only a second colour (Mall Bat's shirt; the zigzag leggings, whose mask is where the
            # nylon takes it, the rest the skin): RB3 tints a one-colour material only from its
            # first palette, so the palette moves there; with a mask, the rest keeps its own colours
            skin = b"skinshader" in mo[2] if mo else False
            if (mask or skin) and diffuse:
                stem = diffuse[:-4]
                # a skin-override material (RB2's skinshader: the zigzag leggings) shows skin where
                # its diffuse's alpha is 0 (the laced strip): that keeps its own (painted) colours;
                # otherwise everything outside RB2's mask does
                src = by_name[diffuse][2] if skin else by_name[mask][2]
                img = patchbake.decode(src)
                keep = img.copy()
                keep[:, :, :3] = 255.0
                keep[:, :, 3] = 255.0 - (img[:, :, 3] if skin else img[:, :, :3].mean(2))
                rb3mask, output = f"{stem}_mask_gw.tex", f"{stem}_output.tex"
                objs.append(["Tex", rb3mask, patchbake.encode_into(patchbake.as_dxt5(src), keep)])
                objs.append(["Tex", output, rb3_object(
                    ext, os.path.join("char", "main", "torso", "female", "gen", "raincoat_rubber.milo_xbox"),
                    "raincoat_rubber_output")])
                mo[2] = mo[2].replace(bstr(diffuse), bstr(output))
                row = [mat, "", diffuse, "", rb3mask, pal2, opt2, "", 0]
                report[("second colour only, masked", mat)] += 1
            else:
                row = [mat, mat, "", "", "", pal2, opt2, "", 0]
                report[("second colour only", mat)] += 1
        elif pal1 and pal2 and not mask and not pal1.startswith("hair"):
            # a second palette RB2 drew with its fleck shader (glitter, the helmet's flecks), which
            # has no counterpart: one colour, so no detail colour is offered that changes nothing
            row = [mat, mat, "", "", "", pal1, opt1, "", 0]
            report[("one colour (fleck)", mat)] += 1
        elif pal1 and pal2 and diffuse:
            stem = diffuse[:-4]
            output = f"{stem}_output.tex"
            if mask:
                # RB2's mask (second colour's parts in RGB) as RB3's interp (in alpha)
                interp, rb3mask = f"{stem}_interp_gw.tex", ""
                objs.append(["Tex", interp, patchbake.rb3_mask(by_name[mask][2])])
            else:
                interp, rb3mask = "hair_shared_interp_gw.tex", ""
                if interp not in by_name:
                    objs.append(["Tex", interp, rb3_object(
                        ext, os.path.join("char", "main", "shared", "gen", "colorpalettes.milo_xbox"), interp)])
                    by_name[interp] = objs[-1]
            objs.append(["Tex", output, rb3_object(
                ext, os.path.join("char", "main", "torso", "female", "gen", "raincoat_rubber.milo_xbox"),
                "raincoat_rubber_output")])
            mo[2] = mo[2].replace(bstr(diffuse), bstr(output))
            row = [mat, "", diffuse, interp, rb3mask, pal1, opt1, pal2, opt2]
            report[("two-colour", mat)] += 1
        rows.append(row)
    cfg[2] = config_bytes([idx for idx, _ in options], rows)


def item_props(dir_data):
    """[(material, diffuse texture)] the item's props set (target / diffuse_tex pairs)."""
    s = [m.decode() for m in re.findall(rb"[A-Za-z0-9_./]{3,80}", dir_data)]
    out = []
    for i, w in enumerate(s):
        if w.startswith("target") and i + 1 < len(s) and s[i + 1].endswith(".mat"):
            for j in range(i + 2, min(i + 8, len(s))):
                if s[j].startswith(("diffuse_tex", "custom_diffuse_tex")) and j + 1 < len(s) and s[j + 1].endswith(".tex"):
                    out.append((s[i + 1], s[j + 1]))
                    break
    return out


def build(ext, out, gender, cat, item, skeleton=None, rest=None):
    base = item.split("_")[0]
    src_item = os.path.join(ext, "x_rb2", "char", gender, "outfits", cat, "gen", item + ".milo_xbox")
    src_res = os.path.join(ext, "x_rb2", "char", gender, "outfits", cat, base, "gen", f"{base}_resource.milo_xbox")
    im, ihead, icount, item_dir, item_objs = objects(src_item)
    if not os.path.exists(src_res):
        # hair, hats, gloves: the item holds its own model (and names ../../../colorpalettes.milo,
        # RB2's char/gen/colorpalettes, which build_all ships)
        m, head, count_off, dir_data, objs = im, ihead, icount, item_dir, [list(o) for o in item_objs]
        item_objs = []
    else:
        m, head, count_off, dir_data, objs = objects(src_res)
    have = {nm for _, nm, _ in objs}
    # the item's own textures, any patch it adds (gothtrench, studdedjacket: a patch mesh with its
    # deform and material), and its OutfitConfig: which material takes which of the player's
    # colours, from which palette (RB2's char/gen/colorpalettes, which build_all ships)
    objs += [[t, nm, b] for t, nm, b in item_objs
             if t in ("Tex", "Mat", "Mesh", "MeshDeform", "OutfitConfig") and nm not in have]
    skeleton = skeleton if skeleton is not None else rb3_skeleton(ext, gender)
    rest = rest if rest is not None else rest_matrices(ext, gender)
    report = collections.Counter()
    before = dict(report)
    respell(objs, skeleton, report)
    for (old, new), _ in set(report.items()) - set(before.items()):
        dir_data = dir_data.replace(bstr(old), bstr(new))
    for o in objs:
        if o[0] == "Mesh":
            o[2] = retarget(o[2], skeleton, rest, cat, report)
    with_palettes(ext, objs, report)
    texs = []
    props = item_props(item_dir)
    for mat, tex in props:
        for o in objs:
            if o[0] != "Mat" or o[1] != mat:
                continue
            dummy = [d for d in re.findall(rb"dummy_[a-z]+\.tex", o[2])]
            if dummy and bstr(tex) not in o[2]:
                o[2] = o[2].replace(bstr(dummy[0].decode()), bstr(tex))
                report[(mat, tex)] += 1
    if not any(t == "OutfitConfig" for t, _, _ in objs):
        objs.append(["OutfitConfig", f"{cat}.cfg", empty_config()])
        report[("config added", f"{cat}.cfg")] += 1
    recolor(ext, objs, item_dir, report)
    objs = objs + texs
    # header: rev, class, name, two name-table sizes, count, (class, name)*
    r = 4
    r += 4 + struct.unpack_from(">I", head, r)[0]
    n = struct.unpack_from(">I", head, r)[0]
    prefix = bytearray(head[:r] + bstr(item) + head[r + 4 + n:count_off - 8])
    table = prefix + struct.pack(">II", 2 * (len(objs) + 1), sum(len(nm) + 1 for _, nm, _ in objs) + len(item) + 1) \
        + struct.pack(">I", len(objs)) + b"".join(bstr(t) + bstr(nm) for t, nm, _ in objs)
    # RB2's dirs name their palettes relative to RB2's deeper folders (char/<g>/outfits/<cat>/...),
    # which from char/main/<cat>/<g> points above the game folder: nothing loads, the OutfitConfig's
    # palettes stay null and the creator offers no colours. RB3's palettes have the same names.
    for old in (b"../../../../colorpalettes.milo", b"../../../colorpalettes.milo"):
        dir_data = dir_data.replace(struct.pack(">I", len(old)) + old, bstr(PALETTES))
    parts = [bytes(table), dir_data] + [b for _, _, b in objs]
    blocks, cur = [], parts[0] + parts[1]
    for i, obj in enumerate(parts[2:]):
        cur += obj
        if len(cur) >= 0x20000 or i == len(parts) - 3:
            blocks.append(cur)
            cur = b""
    m.blocks = []
    for b in blocks:
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        raw = c.compress(b) + c.flush()
        if m.magic == 0xCDBEDEAF:
            raw = struct.pack("<I", len(b)) + raw
        m.blocks.append([raw, 0, b])
    m.maxsz = max(len(b) for b in blocks)
    dst = os.path.join(out, "char", "main", cat, gender, "gen", item + ".milo_xbox")
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    m.save(dst)
    return dst, report, props


# the RB2 items RB3 and Deluxe have nothing like (nontorso_survey.py, clothes.py): item ->
# (gender, char/<g>/outfits folder, catalogue type, boutique or "-")
ITEMS = {
    "gothtrench_cotton": ("male", "torso", "torso", "boutique_romantic"),
    "glossytrench_pvc": ("female", "torso", "torso", "boutique_romantic"),
    "studdedjacket_leather": ("male", "torso", "torso", "boutique_scrapper"),
    "zigzagleggings_nylon": ("female", "legs", "legs", "boutique_scrapper"),
    "60spony_resource": ("female", "hair", "hair", "-"),
    "chunli_resource": ("female", "hair", "hair", "-"),
    "chunli_gothveilhat": ("female", "hair", "hat", "-"),
    "jewfro_resource": ("male", "hair", "hair", "-"),
    "fedora_youngozzy_resource": ("male", "hair", "hat", "-"),
    "militarycap_short_resource": ("male", "hair", "hat", "-"),
    "paperboy_short_resource": ("male", "hair", "hat", "-"),
    "cophat_fluffyhair": ("male", "hair", "hat", "-"),
    "billyidol_cowboyhat": ("male", "hair", "hat", "-"),
    "rockhelmet_nogoggles_egyptian": ("male", "hair", "hat", "-"),
    "femalegloves_materialgirl": ("female", "hands", "hands", "-"),
    "femalegloves_patentleather": ("female", "hands", "hands", "-"),
    "femalegloves_satin": ("female", "hands", "hands", "-"),
    "malegloves_tattoo": ("male", "hands", "hands", "-"),
    # RB2 hair RB3 seemed to have under other names, and doesn't: RB3 remade its hair (strand-card
    # textures), and these RB2 models' textures match none of their look-alikes'
    # (hair_texcompare.py, 2026-11-19); the tam is RB3's own, the dreads under it RB2's
    "ladydreads_resource": ("female", "hair", "hair", "-"),
    "tam_ladydreads_resource": ("female", "hair", "hat", "-"),
    "ladyfeathered_resource": ("female", "hair", "hair", "-"),
    "femalebillyidol_resource": ("female", "hair", "hair", "-"),
    "maledreads_resource": ("male", "hair", "hair", "-"),
    "tam_maledreads_resource": ("male", "hair", "hat", "-"),
    "short_resource": ("male", "hair", "hair", "-"),
    "maleladyfrosmall_resource": ("male", "hair", "hair", "-"),
    # modelled lace gloves with ruffles (RB3's fishnet gloves are a texture on the bare hand)
    "femalegloves_lacefishnet": ("female", "hands", "hands", "-"),
    "malegloves_lacefishnet": ("male", "hands", "hands", "-"),
}


# items RB2's locale has no name for (RB2's cop hats are its "Biker Cap"), and RB2 names RB3 gave
# its own remakes of (RB3's female Feathered and its tam-and-dreads hats): " (Classic)" tells them
# apart in the creator's lists. These win over RB2's locale.
NAMES = {"cophat_fluffyhair": "Biker Cap, Fluffy", "malegloves_tattoo": "Tattoo Gloves",
         "ladyfeathered_resource": "Feathered (Classic)",
         "tam_ladydreads_resource": "Knock 'Em Dreads (Classic)",
         "tam_maledreads_resource": "Jamaican Me Crazy (Classic)"}
# items named by another item's RB2 text (the women's Billy Idol hair: RB2's men's "Short Punk")
TEXT_AS = {"femalebillyidol_resource": "billyidol_resource"}


def build_all(ext, out, text, clean, want=()):
    """Every ITEMS item into out -> clothes.txt lines (classic_clothes_model.h). The palettes
    they use are in each item (with_palettes), so no colorpalettes file ships."""
    lines = []
    cache = {}
    for item, (g, cat, ctype, shop) in ITEMS.items():
        if want and item not in want:
            continue
        if g not in cache:
            cache[g] = (rb3_skeleton(ext, g), rest_matrices(ext, g))
        _, report, props = build(ext, out, g, cat, item, *cache[g])
        # RB2 names gloves without the gender (gloves_materialgirl); two have no RB2 name at all
        key = next((k for k in (TEXT_AS.get(item, item), re.sub(r"^(fe)?malegloves_", "gloves_", item))
                    if k in text), None)
        name = clean(NAMES.get(item) or (text[key] if key else item.replace("_", " ").title()))
        desc = clean(text.get(key + "_desc", "")) if key else ""
        lines.append("\t".join([item, g, ctype, shop, name] + ([desc] if desc else [])))
        print(f"  {item}: {name}; textures {len(props)}; bones " +
              ", ".join(f"{a}->{b}" for (a, b), _ in report.items() if not a.endswith(".mat")))
    return lines


def main():
    ext, out, gender, cat = sys.argv[1:5]
    for item in sys.argv[5:]:
        dst, report, props = build(ext, out, gender, cat, item)
        print(dst)
        print("   textures:", props)
        for (a, b), n in sorted(report.items()):
            print(f"   {a} -> {b} x{n}")


if __name__ == "__main__":
    main()

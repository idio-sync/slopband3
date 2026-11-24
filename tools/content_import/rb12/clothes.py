"""Rock Band 2 clothes Rock Band 3 lacks, as RB3 items: RB3's own garment with RB2's design.

usage: clothes.py <extract root> <listings dir> plan [--json out.json]
       clothes.py <extract root> <listings dir> build <out game dir> [item ...]

Many RB2 items are a design on a garment both games have (baseballtee_chicagonight = the
baseball tee with a Chicago print). For each, a TEMPLATE is an item both games have, on the
same garment, whose RB2 copy shares every non-design object with the new item (same
textures by pixels, same meshes) and has the same design textures by role (_patch, _diff,
logo ...). The new item is RB3's template with the template's design textures' data replaced
by the new item's (RB2 Tex rev 10 -> 11, outfitmilo.tex10_to_11), saved under the new name at
char/main/<category>/<gender>/gen/<item>.milo_xbox -- a path no RB3 or Deluxe file uses.
"""
import collections
import hashlib
import json
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import charoverlap  # noqa: E402
import clothes_survey  # noqa: E402
import dropobjs  # noqa: E402
import miloinfo  # noqa: E402
import outfitmilo  # noqa: E402
import patchbake  # noqa: E402
from miloedit import bstr  # noqa: E402

CATS = ("torso", "legs", "feet", "hands", "hair", "wrist")
# items that build but look wrong in RB3, checked in game
# designs on RB3 items outside the tops, by hand: new item -> (gender, folder, catalogue type,
# RB3 template, {template texture: (RB2 item, RB2 texture)}, RB2 locale key)
SWAPS = {
    f"{g}_bandana_flag_glam": (g, "facehair", "bandana", f"{g}_bandana_flag_london",
                               {"bandana_flag_diffuse_london.tex": ("head_10_bandana_flag_glam", "bandana_flag_diffuse_glam.tex"),
                                "bandana_flag_spec.tex": ("head_10_bandana_flag_glam", "bandana_flag_spec_glam.tex")},
                               "bandana_flag_glam")
    for g in ("male", "female")
}
EXCLUDE = {
    "baseballtee_tokyostranger": "its body print is in a mask laid out unlike its design texture "
                                 "(512x512 vs 512x256); RB3 shows a plain shirt",
}


def rb2_path(ext, g, cat, item):
    return os.path.join(ext, "x_rb2", "char", g, "outfits", cat, "gen", item + ".milo_xbox")


def rb3_path(ext, g, cat, item):
    return os.path.join(ext, "x_rb3", "char", "main", cat, g, "gen", item + ".milo_xbox")


def design_of(item):
    return item.split("_", 1)[1] if "_" in item else ""


ROLE_NAMES = {"_diffuse.tex": "_diff.tex", "_dif.tex": "_diff.tex", "_difuse.tex": "_diff.tex",
              "_normal.tex": "_norm.tex", ".tex": "_diff.tex",
              "_torso_diffuse.tex": "_torso_diff.tex", "_patch_difuse.tex": "_patch_diffuse.tex"}
# the role suffixes a design texture's name ends in, longest first (for misspelt stems)
SUFFIXES = sorted({"_diff.tex", "_diffuse.tex", "_difuse.tex", "_dif.tex", "_mask.tex", "_spec.tex",
                   "_norm.tex", "_normal.tex", "_patch.tex", "_patch_diffuse.tex", "_patch_difuse.tex",
                   "_torso_diff.tex", "_torso_spec.tex"}, key=len, reverse=True)


def fuzzy_role(nm, stem):
    """A texture named after a misspelling of the item ("stockhomfish", "wornshirt_blood"): its
    role, or None. Only when normalizing; exact stems are matched first."""
    import difflib
    for suf in SUFFIXES:
        if nm.endswith(suf):
            s = nm[:-len(suf)]
            if s != stem and difflib.SequenceMatcher(None, s, stem).ratio() >= 0.85:
                return suf
    return None


def split(o, item, normalize=False):
    """(design textures by role, shared objects' digests) of an RB2 item. normalize: _diffuse and
    _normal as _diff and _norm (RB2 names a design's textures either way), and textures named
    after a misspelling of the item count as its own."""
    base, des = item.split("_")[0], design_of(item)
    stem = f"{base}_{des}"
    design, shared = {}, {}
    for t, nm, b in o.objs:
        fuzzy = fuzzy_role(nm, stem) if normalize and t == "Tex" and not nm.startswith(stem) else None
        if t == "Tex" and des and (nm.startswith(stem) or fuzzy):
            role = fuzzy or nm[len(stem):]
            design[ROLE_NAMES.get(role, role) if normalize else role] = b
        elif t == "Tex":
            shared[nm] = hashlib.md5(outfitmilo.tex_pixels(b)).hexdigest()
        elif t in ("Mesh", "MeshDeform"):
            shared[nm] = hashlib.md5(b).hexdigest()
    return design, shared


def plan(ext, lst):
    rb2 = clothes_survey.old_items_g(charoverlap.paths(os.path.join(lst, "rb2_ark.txt")))
    rb3 = clothes_survey.rb3_items_g(charoverlap.paths(os.path.join(lst, "rb3_ark.txt")))
    dx = clothes_survey.rb3_items_g(charoverlap.paths(os.path.join(lst, "dx_ark.txt")))
    have_norm = {charoverlap.norm(n) for src in (rb3, dx) for v in src.values() for n in v}
    cache = {}

    def rb2_split(g, cat, item):
        k = (g, cat, item)
        if k not in cache:
            cache[k] = split(outfitmilo.load(rb2_path(ext, g, cat, item)), item)
        return cache[k]

    rows = []
    for (g, cat), names in sorted(rb2.items()):
        if cat not in CATS:
            continue
        both = sorted(n for n in names if n in rb3[(g, cat)])
        for item in sorted(names):
            if charoverlap.norm(item) in have_norm:
                continue
            base = item.split("_")[0]
            if item in EXCLUDE:
                rows.append(dict(gender=g, cat=cat, item=item, template=None, mode="exact", roles=[],
                                 why="left out: " + EXCLUDE[item]))
                continue
            row = dict(gender=g, cat=cat, item=item, template=None, mode="exact", roles=[], why="")
            try:
                design, shared = rb2_split(g, cat, item)
            except Exception as e:  # noqa: BLE001
                row["why"] = f"rb2 load: {e}"
                rows.append(row)
                continue
            row["roles"] = sorted(design)
            if not design:
                row["why"] = "no design textures (new garment)"
            for t in both:
                if t.split("_")[0] != base or t == item:
                    continue
                try:
                    td, ts = rb2_split(g, cat, t)
                except Exception:  # noqa: BLE001
                    continue
                if design and sorted(td) == sorted(design) and ts == shared:
                    row["template"] = t
                    break
            if design and not row["template"]:
                # the same design textures and meshes, but some shared texture differs (another
                # base colour): RB2's copy of each differing one goes in too
                for t in both:
                    if t.split("_")[0] != base or t == item:
                        continue
                    try:
                        td, ts = rb2_split(g, cat, t)
                    except Exception:  # noqa: BLE001
                        continue
                    meshes = {k for k in shared if not k.endswith(".tex")}
                    if (sorted(td) == sorted(design) and meshes == {k for k in ts if not k.endswith(".tex")}
                            and all(ts[k] == shared[k] for k in meshes)
                            and set(shared) <= set(ts)):
                        row["template"], row["mode"] = t, "shared"
                        break
            o2 = outfitmilo.load(rb2_path(ext, g, cat, item))
            design_n, _ = split(o2, item, normalize=True)
            if design_n and not row["template"] and cat == "torso":
                row["why"] = ""
                # a patch is a mesh drawn with its own material (one without is a leftover)
                patched = patch_texture(o2) is not None
                if patched:
                    # a patch on a garment RB3 has no patch for: baked into the garment's texture
                    try:
                        roles = set(baked_design(ext, g, cat, item, roles_only=True))
                        full = full_print_template(ext, g, cat, item, rb3[(g, cat)], rb3_roles, roles)
                        if full:
                            row["template"], row["mode"] = full[0], "baked"
                    except Exception as e:  # noqa: BLE001
                        row["why"] = f"patch bake: {e}"
                else:
                    full = full_print_template(ext, g, cat, item, rb3[(g, cat)], rb3_roles,
                                               {r for r in design_n if not r.startswith("_patch")})
                    if full:
                        row["template"], row["mode"] = full
                if not row["template"] and not row["why"]:
                    row["why"] = "no template with the same textures and meshes"
            rows.append(row)
    return rows


def patch_texture(o2):
    """The name of the texture an RB2 item's patch is drawn with: what its patch material (the
    item's one Mat, with a Mesh to draw) names, bump maps aside; None for no patch."""
    texs = {nm for t, nm, _ in o2.objs if t == "Tex"}
    mats = [b for t, _, b in o2.objs if t == "Mat"]
    if not mats or not any(t == "Mesh" for t, _, _ in o2.objs):
        return None
    used = [nm for nm in texs if bstr(nm) in mats[0] and "norm" not in nm]
    return used[0] if len(used) == 1 else None


def rb2_objects(path):
    """{name: (class, bytes)} of any RB2 milo whose objects split cleanly at markers."""
    _, d = miloinfo.decompress(open(path, "rb").read())
    p, co, ents, te = next(h for h in dropobjs.headers(d) if h[0] == 0)
    segs = dropobjs.segments(d, te, len(ents))
    return {nm: (t, d[s:e]) for (t, nm, _, _), (s, e) in zip(ents, segs)}


def baked_design(ext, g, cat, item, roles_only=False):
    """An RB2 patch item's design as an all-over print: {role: Tex}, the patch baked into the
    garment's diffuse (the item's own all-over design when it has one, else the plain garment's)
    over RB2's <base>_resource.mesh (patchbake). Its mask (where colours go) comes along."""
    o2 = outfitmilo.load(rb2_path(ext, g, cat, item))
    base = item.split("_")[0]
    design, _ = split(o2, item, normalize=True)
    texs = {nm: b for t, nm, b in o2.objs if t == "Tex"}
    meshes = [b for t, nm, b in o2.objs if t == "Mesh"]
    if len(meshes) != 1:
        raise ValueError(f"{len(meshes)} meshes")
    pname = patch_texture(o2)
    if not pname:
        raise ValueError("no patch material")
    patch = [texs[pname]]
    if "_diff.tex" in design:
        diff = design["_diff.tex"]
    else:
        plain = [b for nm, b in texs.items() if ("diff" in nm or "difuse" in nm) and "patch" not in nm
                 and "output" not in nm and nm != pname]
        if len(plain) != 1:
            raise ValueError(f"{len(plain)} garment diffuse textures")
        diff = plain[0]
    roles = {"_diff.tex": None}
    if "_mask.tex" in design:
        roles["_mask.tex"] = design["_mask.tex"]
    res = os.path.join(ext, "x_rb2", "char", g, "outfits", cat, base, "gen", f"{base}_resource.milo_xbox")
    if not os.path.exists(res):
        raise ValueError(f"no {base}_resource")
    if roles_only:
        return roles
    gm = rb2_objects(res)
    garment = gm.get(f"{base}_resource.mesh")
    if not garment:
        raise ValueError(f"no {base}_resource.mesh")
    roles["_diff.tex"], rep, _ = patchbake.bake(diff, patch[0], meshes[0], garment[1])
    if rep["skipped"] > rep["faces"] // 4 or rep["covered_px"] < 200 or rep["max_dist"] > 1.0:
        raise ValueError(f"bake looks wrong: {rep}")
    return roles


# RB3's own textures for its colour system, made per design, that RB2 items never had
RB3_ONLY = {"_interp.tex", "_diff_output.tex"}


def rb3_roles(ext, g, cat, item, cache={}):
    """(design roles, has meshes) of an RB3 item, roles as split(normalize=True) names them."""
    k = (g, cat, item)
    if k not in cache:
        o = outfitmilo.load(rb3_path(ext, g, cat, item))
        stem = f"{item.split('_')[0]}_{design_of(item)}"
        # the dir may be named after another item (longsleeveshirt_dwdrums holds _promark)
        roles = {}
        for t, nm, _ in o.objs:
            if t == "Tex" and nm.startswith(stem):
                role = nm[len(stem):]
                roles[ROLE_NAMES.get(role, role)] = nm
        cache[k] = (roles, any(t == "Mesh" for t, _, _ in o.objs))
    return cache[k]


def full_print_template(ext, g, cat, item, rb3_names, roles_of, design):
    """A design printed over the whole garment (no patch mesh): an RB3 item on the same garment,
    also without a patch, whose design textures are the new item's (by role, _diffuse as _diff)
    plus RB3's own colour-system ones (_interp, _diff_output), which keep the template's: they
    mark the garment's parts (collar, sleeves), not the print. The new item's bump and shine
    maps go where the template has them and are dropped where it hasn't.
    design: the new item's roles. -> (template, "full") or None."""
    if not any(r.endswith("_diff.tex") for r in design):
        return None
    need = set(design) - DROPPABLE
    base = item.split("_")[0]
    best = None
    for t in sorted(rb3_names):
        if t.split("_")[0] != base:
            continue
        try:
            roles, meshes = roles_of(ext, g, cat, t)
        except Exception:  # noqa: BLE001
            continue
        if meshes or not need <= set(roles):
            continue
        use = need | (set(design) & set(roles))
        # the template's own textures the new item has none of stay the template's: its
        # colour-system ones, bump and shine maps, separate sleeves; a mask (where colours go)
        # only as a last resort
        extra = set(roles) - use
        if not all(e.endswith(KEEP_SUFFIXES) or e.startswith("_arms_") or e == "_mask.tex" for e in extra):
            continue
        rank = (len(set(design) - use), "_mask.tex" in extra, len(extra - RB3_ONLY), t)
        if best is None or rank < best[0]:
            best = (rank, t)
    return (best[1], "full") if best else None


KEEPABLE = {"_norm.tex", "_spec.tex", "_diffuse_output.tex", "_patch_norm.tex"}
# template textures (of any part: _torso_interp, _arms_interp_gw) that stay the template's
KEEP_SUFFIXES = ("_interp.tex", "_interp_gw.tex", "_diff_output.tex", "_diffuse_output.tex",
                 "_norm.tex", "_spec.tex")
# an all-over print's own textures that can go when the template has no slot for them: bump,
# shine, and the mask (RB2: which of the player's colours goes where; without it, one colour)
DROPPABLE = {"_norm.tex", "_spec.tex", "_mask.tex", "_torso_spec.tex", "_torso_norm.tex"}


def build_item(ext, g, cat, item, template, new_name=None, mode="exact"):
    new_name = new_name or item
    o3 = outfitmilo.load(rb3_path(ext, g, cat, template))
    o2 = outfitmilo.load(rb2_path(ext, g, cat, item))
    full = mode in ("full", "baked")
    if mode == "baked":
        design = baked_design(ext, g, cat, item)
    else:
        design, _ = split(o2, item, normalize=full)
    base = template.split("_")[0]
    tstem = f"{base}_{design_of(template)}"
    if full:
        # bump and shine maps the template has no slot for are dropped (full_print_template)
        troles, _ = rb3_roles(ext, g, cat, template)
        design = {r: b for r, b in design.items()
                  if (r in troles or r not in DROPPABLE) and not r.startswith("_patch")}
        # RB2 masks mark the second colour's parts in their colour channels, RB3's in alpha
        # (patchbake.rb3_mask); with RB2's layout RB3 took the whole garment as second colour
        # and dropped the print (hoodedsweatshirt_pearlscript came out plain)
        if "_mask.tex" in design:
            design["_mask.tex"] = patchbake.rb3_mask(design["_mask.tex"])
        if "_mask.tex" in troles and "_mask.tex" not in design:
            # the template's mask is its own print's pattern: the item's garment mask instead
            # (RB2's hoodedsweatshirt_plain_mask), else none (one colour)
            own = [b for t, nm, b in o2.objs if t == "Tex" and nm.endswith("_mask.tex")]
            if own:
                design["_mask.tex"] = patchbake.rb3_mask(own[0])
            else:
                tmask = next(b for t, nm, b in o3.objs if t == "Tex" and nm == troles["_mask.tex"])
                design["_mask.tex"] = outfitmilo.plain_mask(tmask)
    swapped = []
    for obj in o3.objs:
        t, nm, b = obj
        if t != "Tex" or not nm.startswith(tstem):
            continue
        role = nm[len(tstem):]
        role = ROLE_NAMES.get(role, role) if full else role
        if role in design:
            obj[2] = outfitmilo.tex10_to_11(design[role])
            swapped.append(role)
    if sorted(swapped) != sorted(design):
        raise ValueError(f"{item}: template {template} lacks some of {sorted(design)}")
    if full:
        # the template's interp marks where ITS print keeps its colours; the new item's is where
        # RB2's design texture's alpha says (outfitmilo.white_keep_alpha)
        # (one per diffuse: _diff -> _interp, _torso_diff -> _torso_interp)
        for role, tex in list(design.items()):
            if not role.endswith("_diff.tex"):
                continue
            part = role[:-len("_diff.tex")]
            interp = outfitmilo.white_keep_alpha(tex)
            for obj in o3.objs:
                if obj[0] == "Tex" and obj[1] in (f"{tstem}{part}_interp.tex", f"{tstem}{part}_interp_gw.tex") \
                        and interp:
                    obj[2] = interp
                    swapped.append(f"{part}_interp")
    if mode == "shared":
        # shared textures the new item has its own of (by pixels, against the template's RB2 copy)
        mine = {nm: b for t, nm, b in o2.objs if t == "Tex"}
        theirs = {nm: b for t, nm, b in outfitmilo.load(rb2_path(ext, g, cat, template)).objs if t == "Tex"}
        for obj in o3.objs:
            t, nm, b = obj
            if (t == "Tex" and nm in mine and nm in theirs and not nm.startswith(tstem)
                    and outfitmilo.tex_pixels(mine[nm]) != outfitmilo.tex_pixels(theirs[nm])):
                obj[2] = outfitmilo.tex10_to_11(mine[nm])
                swapped.append(nm)
    return o3, renamed(o3, new_name), swapped


def renamed(o3, new_name):
    """An outfit's parts (header + table, dir data, objects) with the dir named new_name: the
    header is rev, class, name ...; the two name-table sizes before the count follow it."""
    head = o3.head
    r = 4
    n = struct.unpack_from(">I", head, r)[0]
    r += 4 + n
    n = struct.unpack_from(">I", head, r)[0]
    # (RB3's files aren't always named as their dir: longsleeveshirt_dwdrums holds _promark)
    head = head[:r] + bstr(new_name) + head[r + 4 + n:]
    count_off = o3.count_off + len(new_name) - n
    ents = [(t, nm) for t, nm, _ in o3.objs]
    head = bytearray(head)
    struct.pack_into(">II", head, count_off - 8, 2 * (len(ents) + 1),
                     sum(len(nm) + 1 for _, nm in ents) + len(new_name) + 1)
    return [bytes(head), o3.dir_data] + [b for _, _, b in o3.objs]


def save(o, parts, path, target=0x20000):
    """Blocks end only after objects; the first holds table + dir data + the first object."""
    blocks, cur = [], parts[0] + parts[1]
    for i, obj in enumerate(parts[2:]):
        cur += obj
        if len(cur) >= target or i == len(parts) - 3:
            blocks.append(cur)
            cur = b""
    m = o.milo
    m.blocks = []
    for b in blocks:
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        raw = c.compress(b) + c.flush()
        if m.magic == 0xCDBEDEAF:
            raw = struct.pack("<I", len(b)) + raw
        m.blocks.append([raw, 0, b])
    m.maxsz = max(len(b) for b in blocks)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    m.save(path)


LIST = "char/main/classic/clothes.txt"
TEXT = re.compile(r'\(\s*([a-z0-9_]+)\s+"((?:[^"\\]|\\.)*)"\s*\)', re.S)


def rb2_text(ext):
    """RB2's English names and descriptions: item -> text, item_desc -> text."""
    out = {}
    d = os.path.join(ext, "x_rb2", "ui", "eng", "gen")
    for f in sorted(os.listdir(d)):
        if f.endswith(".dta"):
            for k, v in TEXT.findall(open(os.path.join(d, f), encoding="utf-8").read()):
                out.setdefault(k, " ".join(v.split()))
    return out


def boutiques(lst):
    """item -> boutique, from RB3's catalogue (listings/rb3_assets.dta)."""
    text = open(os.path.join(lst, "rb3_assets.dta"), encoding="utf-8").read()
    return dict(re.findall(r"\(([a-z0-9_]+)\s*\(gender \w+\)\s*\(type \w+\)\s*\(boutique (\w+)\)\)", text))


def clean(s):
    # RB2's locale escapes quotes (\" or \q); clothes.txt keeps them as plain '
    s = s.replace('\\"', '"').replace("\\q", '"').replace("\\'", "'").replace("\\n", " ")
    s = s.replace('"', "'").replace("{", "(").replace("}", ")")
    return "".join(c for c in s if ord(c) >= 0x20)[:200]


def main():
    ext, lst, cmd = sys.argv[1:4]
    rows = plan(ext, lst)
    if cmd == "plan":
        c = collections.Counter((r["cat"], "template " + r["mode"] if r["template"] else r["why"]) for r in rows)
        for k, v in sorted(c.items()):
            print(f"  {k[0]:8s} {v:4d}  {k[1]}")
        tc = collections.Counter(r["template"] for r in rows if r["template"])
        print("templates used:", len(tc), tc.most_common(8))
        if "--json" in sys.argv:
            json.dump(rows, open(sys.argv[sys.argv.index("--json") + 1], "w"), indent=1)
        return
    out = sys.argv[4]
    want = {a for a in sys.argv[5:] if not a.startswith("--")}
    text, shop = rb2_text(ext), boutiques(lst)
    names = collections.Counter(r["item"] for r in rows if r["template"])
    lines = ["# Rock Band 1/2 clothes as Rock Band 3 items (out/rb12_probe/tools/clothes.py)",
             "# item\tgender\ttype\tboutique\tname\tdescription"]
    done = 0
    for r in rows:
        if not r["template"] or (want and r["item"] not in want):
            continue
        # the catalogue is keyed by name alone: an item both genders have gets the gender's prefix
        new = r["item"] if names[r["item"]] == 1 else f"{r['gender']}_{r['item']}"
        o, parts, swapped = build_item(ext, r["gender"], r["cat"], r["item"], r["template"], new, r.get("mode", "exact"))
        dst = os.path.join(out, "char", "main", r["cat"], r["gender"], "gen", new + ".milo_xbox")
        save(o, parts, dst)
        name = clean(text.get(r["item"], r["item"].replace("_", " ").title()))
        desc = clean(text.get(r["item"] + "_desc", ""))
        lines.append("\t".join([new, r["gender"], r["cat"], shop.get(r["template"], "boutique_tshirts"), name]
                               + ([desc] if desc else [])))
        done += 1
        if want:
            print(f"{dst}: {r['template']} with {', '.join(swapped)} from RB2 -- {name}")
    for new, (g, folder, ctype, template, texs, key) in SWAPS.items():
        if want and new not in want:
            continue
        o3 = outfitmilo.load(os.path.join(ext, "x_rb3", "char", "main", folder, g, "gen", template + ".milo_xbox"))
        for obj in o3.objs:
            if obj[0] == "Tex" and obj[1] in texs:
                rb2_item, rb2_tex = texs[obj[1]]
                o2 = outfitmilo.load(os.path.join(ext, "x_rb2", "char", g, "outfits", folder, "gen", rb2_item + ".milo_xbox"))
                obj[2] = outfitmilo.tex10_to_11(next(b for t, nm, b in o2.objs if nm == rb2_tex))
        parts = renamed(o3, new)
        save(o3, parts, os.path.join(out, "char", "main", folder, g, "gen", new + ".milo_xbox"))
        name = clean(text.get(key, new))
        desc = clean(text.get(key + "_desc", ""))
        lines.append("\t".join([new, g, ctype, "-", name] + ([desc] if desc else [])))
        done += 1
    # garments, hair, hats and gloves RB3 has nothing like: RB2's own models (garment.py)
    # (off unless --garments until each is seen right in game)
    if "--garments" in sys.argv:
        import garment
        new = garment.build_all(ext, out, text, clean, want)
        lines += new
        done += len(new)
    lst_path = os.path.join(out, *LIST.split("/"))
    os.makedirs(os.path.dirname(lst_path), exist_ok=True)
    with open(lst_path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"built {done}; listed in {lst_path}")


if __name__ == "__main__":
    main()

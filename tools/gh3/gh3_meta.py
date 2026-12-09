"""Portraits, character descriptions and names for Guitar Hero III characters in band3.

usage: python -I gh3_meta.py <game dir> --char <prefab> <pak> <name> [--char ...]
                             [--extract <dir>] [--crop-x N] [--female]

e.g.   python -I gh3_meta.py out/gh3_probe_user_data/game
              --char prefab_gh3_axel_1 axel_1 "[GH3] Axel Steel"
              --char prefab_gh3_axel_1rt axel_1 "[GH3] Axel RT"

The GH3 counterpart of tools/gh2/gh2_meta.py, whose BandCharDesc and RndBitmap writers it
uses. Per --char it writes, under <game dir> (band3's game folder or a drop-in for it):

  char/main/custom/characters/gen/<prefab>.bmp_xbox   portrait (band3's custom characters)
  char/prefab/images/gen/<prefab>_keep.bmp_xbox      the same, for Rock Band 3 Deluxe's list
  char/main/custom/characters/gen/<prefab>           BandCharDesc: gender, head hidden,
                                                     Rock Band 3's stock instruments
  char/main/custom/characters/names_gh3.txt          the names shown; lines for other prefabs
                                                     kept (band3 reads names.txt and every
                                                     names_*.txt, so GH2's names_gh2.txt
                                                     sits beside it)

<pak> is the character's pak (`axel_1`, `Axel_1_color2`, ... under <extract>/DATA/COMPRESSED/PAK,
or a path). Nothing it writes belongs in the repo: it's all from the disc.

- Names: `table()` gives the batch's roster (ROSTER, one entry per outfit in its default
  colour) its names from GH3's own character profiles in qb.pak (`profiles()`: each
  character's full name and outfit list, e.g. "Lars Umlaut", "God Of Rock", Lou's outfits
  "Lou" and "Thick Izzy"): "[GH3] <name>" for outfit 1, "[GH3] <name> 2" for outfit 2
  (`display_name()`, `NAMES` overrides per pak).

- Portrait: the pak's `.img` is the character's magazine photo, 512x512 DXT5 (tiled), a posed
  shot with the guitar on a stage background. RB3's prefab portraits are 256x512; Deluxe's
  Characters list shows roughly the 27%-88% band of that plane. So a full-resolution 256-wide
  column of the photo is cut out around the character (`--crop-x`, its left edge; per pak in
  CROP_X, else the middle), moved down PHOTO_TOP rows (the head clear of the frame's top, the
  legs below the knee cut off), with transparent rows above. The column's DXT5 blocks are copied
  as they are (no re-encoding), so the top level is the photo's own pixels; the game's 4 mips
  are made from it.
- Gender isn't in the pak: FEMALE lists GH3's female characters by the pak name's first word.
"""
import argparse
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "gh2"))
import pak as gh3pak  # noqa: E402
import tex as gh3tex  # noqa: E402
import xtex  # noqa: E402
import gh2_meta as gm  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_EXTRACT = rb_imports.path(r"extract\x_gh3")
FEMALE = {"casey", "judy", "midori", "singer_female"}
# pak (lower case) -> the 256-wide column's left edge in the 512 photo: the face about in the
# middle (picked by eye from the photos, 2026-11-19)
CROP_X = {"axel_1": 200, "axel_2": 180, "casey_1": 196, "casey_2": 192, "izzy_1": 200,
          "izzy_2": 188, "johnny_1": 196, "johnny_2": 216, "judy_1": 220, "judy_2": 200,
          "lars_1": 192, "lars_2": 212, "midori_1": 200, "midori_2": 200, "xavier_1": 216,
          "xavier_2": 192, "slash_1": 212, "morello_1": 212, "ripper_1": 172, "rockgod_1": 216,
          "satan": 200, "satan_2": 192}
PHOTO_TOP = 32            # rows of transparency above the photo in the 256x512 canvas
PHOTO_SIZE = 512
PREFAB = "prefab_gh3_{}"  # .format(pak in lower case)
NAMES_FILE = "names_gh3.txt"  # band3 reads names.txt and every names_*.txt beside it

# ---- the roster and the names shown ------------------------------------------------------------
# One entry per outfit, in its default colour (the base pak, not *_color2..4): pak -> (GH3
# character profile `name`, the outfit's id in that profile's outfit list, None for the
# characters with one look). The full name and the outfit's place in the list (outfit 1 is
# the default) come from GH3's own character profiles (profiles()).
ROSTER = {
    "axel_1": ("Axel", "axel_01"), "axel_2": ("Axel", "axel_02"),
    "Casey_1": ("Casey", "casey_01"), "Casey_2": ("Casey", "casey_02"),
    "Izzy_1": ("Izzy", "izzy_01"), "Izzy_2": ("Izzy", "izzy_02"),
    "Johnny_1": ("Johnny", "johnny_01"), "Johnny_2": ("Johnny", "johnny_02"),
    "Judy_1": ("Judy", "judy_01"), "Judy_2": ("Judy", "judy_02"),
    "Lars_1": ("Lars", "lars_01"), "Lars_2": ("Lars", "lars_02"),
    "Midori_1": ("Midori", "midori_01"), "Midori_2": ("Midori", "midori_02"),
    "Xavier_1": ("Xavier", "xavier_01"), "Xavier_2": ("Xavier", "xavier_02"),
    "Slash_1": ("Slash", None), "Morello_1": ("Morello", None), "Ripper_1": ("Ripper", None),
    "RockGod_1": ("RockGod", None),
    "Satan": ("Satan", "satan"), "Satan_2": ("Satan", "satan_puppet"),   # Lou; "Thick Izzy"
    "Skeleton_1": (None, None),
}
# Paks with no character profile: the name shown's base
NO_PROFILE = {"Skeleton_1": "Skeleton"}
# Paks whose skeleton isn't found by name: Skeleton_1's mesh fits Judy's guitarist skeleton
# best (its joints a median 0.6 in from the mesh's weighted parts; gh3_guitar, the fallback,
# 2.5 in and its hands 20 in off)
SKELETON = {"skeleton_1": "gh3_guitarist_judy"}
# Paks whose magazine photo shows someone else (Skeleton_1's is Xavier's): their portrait is
# the model itself, rendered from the front on RB3's rest skeleton (dropin.py)
RENDER_PORTRAIT = {"skeleton_1"}
NAME_FIT = gm.NAME_FIT
# pak (lower case) -> name shown, overriding display_name(). The user's choices (2026-11-21):
# our Grim Ripper apart from Deluxe's own "[GH3] Grim Ripper" (prefab_grim); Lars spelt as
# GH2 spells him, so both games' entries match; "God of Rock" in title case (GH3: "God Of Rock").
NAMES = {
    "ripper_1": "[GH3] Grim Ripper 2",
    "lars_1": "[GH3] Lars Ümlaüt",
    "lars_2": "[GH3] Lars Ümlaüt 2",
    "rockgod_1": "[GH3] God of Rock",
}


TAG = "GH3"              # "[GH3] Name"

# ---- Guitar Hero: Aerosmith ---------------------------------------------------------------------
# The same engine and formats (GH3_FORMAT_NOTES.md, "Guitar Hero: Aerosmith"). Its disc carries
# GH3's rockers again (repacked, colours 5-7 added; already in the GH3 set) and six new
# characters, one model each: the band's "colour" and era paks (JoeP_1_color2..6, BradW_1_*,
# TomH_1_*, Aero_Singer_JPPlay / _MaxKC / _Nine_Lives / _Nipmuc / _Orpheum, Aero_Drummer_*) are
# the same mesh with other textures, JoeP_2 is JoeP_1 with guitars as extra skins, Singer_DMC
# and Bassist_TomH are DMC_1's and TomH's meshes. Each in its default look.
GHA = {
    "tag": "GHA",
    "prefab": "prefab_gha_{}",
    "names_file": "names_gha.txt",
    "extract": rb_imports.path(r"extract\x_gha"),
    "god": rb_imports.path(r"Guitar Hero Aerosmith\41560819\00007000"
                           r"\164E316F5E60920CBAF1.data"),
    "work": rb_imports.path(r"gha-work"),
    # character paks for extract.py (lower case, full disc path), besides the QB and zone paks
    "paks": ["joep_*", "bradw*", "tomh*", "aero_singer*", "aero_drummer*", "dmc_*", "singer_dmc*",
             "bassist_tomh*"],
    "roster": {
        "JoeP_1": ("JoeP", "joep_01"), "BradW": ("BradW", "bradw_01"), "TomH": ("TomH", "tomh_01"),
        "Aero_Singer": ("Aero_Singer", None), "Aero_Drummer": ("Aero_Drummer", None),
        "DMC_1": ("DMC", None),
    },
    "no_profile": {},
    # GHA's skeletons, found by hashing names: none is named after its pak
    "skeleton": {"joep_1": "gh3_guitarist_joep", "bradw": "gh3_guitarist_bradw",
                 "tomh": "gh3_bassist_tomh", "aero_singer": "gh3_singer_steventyler",
                 "aero_drummer": "gh3_drummer_joeyk", "dmc_1": "gh3_guitarist_dmc"},
    # the band's singer and drummer paks have no magazine photo
    "render_portrait": {"aero_singer", "aero_drummer"},
    # GHA's profiles call these two by their pak names
    "names": {"aero_singer": "[GHA] Steven Tyler", "aero_drummer": "[GHA] Joey Kramer"},
    "female": set(),
    "crop_x": {},
}
GH3 = {
    "tag": TAG, "prefab": PREFAB, "names_file": NAMES_FILE, "extract": DEFAULT_EXTRACT,
    "god": None, "work": rb_imports.path(r"gh3-work"), "paks": None,
    "roster": ROSTER, "no_profile": NO_PROFILE, "skeleton": SKELETON,
    "render_portrait": RENDER_PORTRAIT, "names": NAMES, "female": FEMALE, "crop_x": CROP_X,
}
GAMES = {"gh3": GH3, "gha": GHA}
GAME = "gh3"


def use(game):
    """Switch this module's tables (ROSTER, NAMES, PREFAB, ...) to another game's: "gh3" (the
    default) or "gha". tools/gh3/dropin.py --game calls it, in each worker process too."""
    global GAME, TAG, PREFAB, NAMES_FILE, DEFAULT_EXTRACT, ROSTER, NO_PROFILE, SKELETON
    global RENDER_PORTRAIT, NAMES, FEMALE, CROP_X
    g = GAMES[game]
    GAME = game
    TAG, PREFAB, NAMES_FILE, DEFAULT_EXTRACT = g["tag"], g["prefab"], g["names_file"], g["extract"]
    ROSTER, NO_PROFILE, SKELETON = g["roster"], g["no_profile"], g["skeleton"]
    RENDER_PORTRAIT, NAMES, FEMALE, CROP_X = g["render_portrait"], g["names"], g["female"], g["crop_x"]
    return g


def display_name(r):
    """"[GH3] <full name>" for the default outfit, "[GH3] <full name> 2" for the second (the
    user's choice, 2026-11-19, the GH2 rule); "[GHA] ..." for Guitar Hero: Aerosmith."""
    if r["pak"].lower() in NAMES:
        return NAMES[r["pak"].lower()]
    return f"[{TAG}] {r['character']}" + (f" {r['outfit_index'] + 1}" if r["outfit_index"] else "")


QB_STRING, QB_WSTRING = 0x83, 0x84


def _qb_items(data):
    """(offset, type, key, value) for every string item of a QB file's structures. An item
    is 00 <type> 00 00, u32 key, u32 value offset, u32 next; strings sit at the offset."""
    out = []
    i = 0
    while True:
        i = data.find(b"\x00", i)
        if i < 0 or i + 16 > len(data):
            return out
        t = data[i + 1]
        if t in (QB_STRING, QB_WSTRING) and data[i + 2:i + 4] == b"\0\0":
            key, ptr = struct.unpack_from(">II", data, i + 4)
            if ptr == i + 16:   # the value right after the item: a string item
                if t == QB_STRING:
                    end = data.index(b"\0", ptr)
                    out.append((i, t, key, data[ptr:end].decode("latin-1")))
                else:
                    end = ptr
                    while data[end:end + 2] != b"\0\0":
                        end += 2
                    out.append((i, t, key, data[ptr:end].decode("utf-16-be")))
                i = ptr
                continue
        i += 1


def profiles(extract=DEFAULT_EXTRACT):
    """GH3's character profiles from qb.pak: {name: {"fullname": ..., "outfits": [(outfit
    name, outfit id), ...]}} in the profiles' order. A profile is a `name` string followed by
    a `fullname` wide string; each outfit a wide `name` followed by its `id` string."""
    k_name, k_full, k_id = gh3pak.qbkey("name"), gh3pak.qbkey("fullname"), gh3pak.qbkey("id")
    qb = gh3pak.Pak(os.path.join(extract, "DATA", "COMPRESSED", "PAK", "qb.pak.xen"))
    want = b"\x00\x84\x00\x00" + struct.pack(">I", k_full)
    for e in qb.by_ext(".qb"):
        if want not in e.data:
            continue
        items = _qb_items(e.data)
        out, cur = {}, None
        for (_, t, k, v), nxt in zip(items, items[1:] + [(0, 0, 0, "")]):
            if t == QB_STRING and k == k_name and nxt[1] == QB_WSTRING and nxt[2] == k_full:
                cur = out.setdefault(v, {"fullname": nxt[3], "outfits": []})
            elif cur is not None and t == QB_WSTRING and k == k_name and nxt[1] == QB_STRING \
                    and nxt[2] == k_id:
                cur["outfits"].append((v, nxt[3]))
        if out:
            return out
    raise ValueError("no character profiles (name + fullname) in qb.pak.xen")


def table(extract=DEFAULT_EXTRACT, paks=None):
    """Rows (pak, prefab, character, outfit, outfit_index, outfit_count, gender, name) for the
    roster (or the paks named), from GH3's profiles."""
    prof = profiles(extract)
    rows = []
    for pak_name, (who, outfit_id) in ROSTER.items():
        if paks is not None and pak_name.lower() not in {p.lower() for p in paks}:
            continue
        p = {"fullname": NO_PROFILE[pak_name], "outfits": []} if who is None else             prof.get(who) or sys.exit(f"GH3 has no character profile {who!r}")
        ids = [i for _, i in p["outfits"]]
        if outfit_id is None:
            index, outfit = 0, ""
        elif outfit_id in ids:
            index, outfit = ids.index(outfit_id), p["outfits"][ids.index(outfit_id)][0]
        else:
            sys.exit(f"{who}'s profile has no outfit {outfit_id!r} (has {ids})")
        r = {"pak": pak_name, "dir": pak_name.lower(), "prefab": PREFAB.format(pak_name.lower()),
             "character": p["fullname"], "profile": who, "outfit": outfit,
             "outfit_index": index, "outfit_count": max(1, len(ids)),
             "default_outfit": index == 0, "gender": gender(pak_name)}
        r["name"] = display_name(r)
        rows.append(r)
    return rows


def find_pak(arg, extract):
    if os.path.isfile(arg):
        return arg
    d = os.path.join(extract, "DATA", "COMPRESSED", "PAK")
    want = arg.lower() + ".pak.xen"
    for n in os.listdir(d):
        if n.lower() == want:
            return os.path.join(d, n)
    raise FileNotFoundError(f"{want} not in {d}")


def pak_stem(path):
    b = os.path.basename(path)
    return b[:-8] if b.lower().endswith(".pak.xen") else os.path.splitext(b)[0]


def gender(pak_name):
    return "female" if pak_name.lower().split("_")[0] in FEMALE else "male"


def photo(pak_path):
    """The magazine photo as DXT5 blocks (hb, wb, 16) in PC byte order, and RGBA (h, w, 4).
    Most photos are DXT5; a DXT1 one (Judy, Lars, ...) gets DXT5 blocks with an opaque alpha
    half and its own colour half where that is four-colour (DXT5's colour half always is),
    else the block's pixels encoded again."""
    imgs = gh3pak.Pak(pak_path).by_ext(".img")
    if len(imgs) != 1:
        raise ValueError(f"{pak_path}: {len(imgs)} .img entries, expected one")
    t = gh3tex.read_img(imgs[0].data)
    if t.gpu_format not in (gh3tex.GPU_DXT5, gh3tex.GPU_DXT1) or             (t.width, t.height) != (PHOTO_SIZE, PHOTO_SIZE) or t.endian != 1:
        raise ValueError(f"{pak_path}: expected a {PHOTO_SIZE}x{PHOTO_SIZE} DXT1/DXT5 photo, got {t}")
    rgba = t.decode()
    if t.gpu_format == gh3tex.GPU_DXT5:
        return xtex.untile_blocks(t.data, t.width, t.height, xtex.ENC_DXT5, t.tiled), rgba
    b1 = xtex.untile_blocks(t.data, t.width, t.height, xtex.ENC_DXT1, t.tiled)
    hb, wb = b1.shape[:2]
    blocks = np.zeros((hb, wb, 16), np.uint8)
    blocks[..., :2] = 255                             # alpha: both endpoints 255, indices 0
    blocks[..., 8:] = b1
    c0 = b1[..., 0].astype(np.int32) | b1[..., 1].astype(np.int32) << 8
    c1 = b1[..., 2].astype(np.int32) | b1[..., 3].astype(np.int32) << 8
    for by, bx in zip(*np.nonzero(c0 <= c1)):          # three-colour blocks: encode again
        px = rgba[by * 4:by * 4 + 4, bx * 4:bx * 4 + 4].reshape(16, 4)
        blocks[by, bx, 8:] = np.frombuffer(gm.encode_colors([tuple(q[:3]) + (255,) for q in px.tolist()]),
                                           np.uint8)
    return blocks, rgba


def portrait(pak_path, crop_x=None):
    """(the game's portrait with 4 mips, Deluxe's with none) from the pak's photo."""
    name = pak_stem(pak_path).lower()
    x0 = CROP_X.get(name, (PHOTO_SIZE - gm.CANVAS_W) // 2) if crop_x is None else crop_x
    if x0 % 4 or not 0 <= x0 <= PHOTO_SIZE - gm.CANVAS_W:
        raise ValueError(f"crop x {x0}: a multiple of 4 from 0 to {PHOTO_SIZE - gm.CANVAS_W}")
    blocks, rgba = photo(pak_path)
    rows = gm.CANVAS_H - PHOTO_TOP                     # photo rows that fit below the gap
    bx0, by0, nbx, nby = x0 // 4, PHOTO_TOP // 4, gm.CANVAS_W // 4, rows // 4
    top = np.zeros((gm.CANVAS_H // 4, nbx, 16), np.uint8)   # all-zero DXT5: transparent black
    top[by0:by0 + nby] = blocks[:nby, bx0:bx0 + nbx]
    canvas = np.zeros((gm.CANVAS_H, gm.CANVAS_W, 4), np.uint8)
    canvas[PHOTO_TOP:] = rgba[:rows, x0:x0 + gm.CANVAS_W]
    canvas[PHOTO_TOP:, :, 3] = 255                    # the photo's alpha is 254-255
    top[by0:by0 + nby, :, :2] = 255                   # alpha 255 everywhere: both endpoints
    top[by0:by0 + nby, :, 2:8] = 0                    # 255 and every index 0 (a0 <= a1 mode)
    top_bytes = gm.swap16(top.tobytes())
    level, data = [tuple(map(tuple, r)) for r in canvas.tolist()], [top_bytes]
    for _ in range(gm.GAME_MIPS):
        level = gm.downsample(level)
        data.append(gm.encode_dxt5(level))
    game = gm.header(gm.DXT5, 8, gm.GAME_MIPS, gm.CANVAS_W, gm.CANVAS_H) + b"".join(data)
    deluxe = gm.header(gm.DXT5, 8, gm.DELUXE_MIPS, gm.CANVAS_W, gm.CANVAS_H) + top_bytes
    return game, deluxe


def portrait_from_rgba(rgba):
    """(the game's portrait, Deluxe's) from a 256x512 RGBA picture, encoded as DXT5."""
    if rgba.shape[:2] != (gm.CANVAS_H, gm.CANVAS_W):
        raise ValueError(f"a portrait is {gm.CANVAS_W}x{gm.CANVAS_H}, not {rgba.shape[1]}x{rgba.shape[0]}")
    level = [tuple(map(tuple, r)) for r in rgba.tolist()]
    top = gm.encode_dxt5(level)
    data = [top]
    for _ in range(gm.GAME_MIPS):
        level = gm.downsample(level)
        data.append(gm.encode_dxt5(level))
    game = gm.header(gm.DXT5, 8, gm.GAME_MIPS, gm.CANVAS_W, gm.CANVAS_H) + b"".join(data)
    deluxe = gm.header(gm.DXT5, 8, gm.DELUXE_MIPS, gm.CANVAS_W, gm.CANVAS_H) + top
    return game, deluxe


def write_names(path, rows):
    """A names file with rows' prefabs (re)written and other prefabs' lines kept."""
    mine = {r["prefab"] for r in rows}
    keep = []
    if os.path.isfile(path):
        for line in open(path, encoding="utf-8").read().splitlines():
            if line.startswith("#") or not line.strip():
                continue
            if line.split("\t", 1)[0] not in mine:
                keep.append(line + "\n")
    text = "# prefab<TAB>name shown (band3: docs/integrations.md, Custom characters)\n"
    text += "".join(keep) + "".join(f"{r['prefab']}\t{r['name']}\n" for r in rows)
    gm.write(path, text.encode("utf-8"))


def write_game(rows, game, extract=DEFAULT_EXTRACT, crop_x=None):
    """rows: dicts with prefab, pak, name and optional gender."""
    custom = os.path.join(game, "char", "main", "custom", "characters")
    deluxe = os.path.join(game, "char", "prefab", "images", "gen")
    for r in rows:
        pak_path = find_pak(r["pak"], extract)
        g = r.get("gender") or gender(pak_stem(pak_path))
        if pak_stem(pak_path).lower() in RENDER_PORTRAIT and not gh3pak.Pak(pak_path).by_ext(".img"):
            pass    # no photo: dropin.py renders the portrait from the model
        else:
            mine, dx = portrait(pak_path, crop_x)
            gm.write(os.path.join(custom, "gen", r["prefab"] + ".bmp_xbox"), mine)
            gm.write(os.path.join(deluxe, r["prefab"] + "_keep.bmp_xbox"), dx)
        gm.write(os.path.join(custom, "gen", r["prefab"]), gm.chardesc(r["prefab"], g))
        long = f"  (over {gm.NAME_FIT} characters)" if len(r["name"]) > gm.NAME_FIT else ""
        print(f"{r['prefab']:<24} {pak_stem(pak_path):<16} {g:<7} {r['name']}{long}")
    write_names(os.path.join(custom, NAMES_FILE), rows)


def preview(bmp_path, png_path):
    """The top level of a portrait .bmp_xbox as a PNG, to check the layout."""
    from PIL import Image
    data = open(bmp_path, "rb").read()
    enc = struct.unpack_from("<I", data, 2)[0]
    w, h = struct.unpack_from("<HH", data, 7)
    rgba = xtex.decode(data[32:32 + w * h], w, h, xtex.ENC_DXT5 if enc == gm.DXT5 else xtex.ENC_DXT1,
                       tiled=False)
    Image.fromarray(rgba[:h, :w]).save(png_path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game")
    ap.add_argument("--char", nargs=3, action="append", required=True, metavar=("PREFAB", "PAK", "NAME"))
    ap.add_argument("--extract", default=DEFAULT_EXTRACT)
    ap.add_argument("--crop-x", type=int, help="the portrait column's left edge (default per pak)")
    ap.add_argument("--female", action="store_true", help="all --char entries female")
    ap.add_argument("--preview", metavar="DIR", help="also write each Deluxe portrait as a PNG there")
    a = ap.parse_args()
    rows = [{"prefab": p, "pak": k, "name": n, "gender": "female" if a.female else None} for p, k, n in a.char]
    write_game(rows, a.game, a.extract, a.crop_x)
    if a.preview:
        os.makedirs(a.preview, exist_ok=True)
        for r in rows:
            preview(os.path.join(a.game, "char", "prefab", "images", "gen", r["prefab"] + "_keep.bmp_xbox"),
                    os.path.join(a.preview, r["prefab"] + "_portrait.png"))


if __name__ == "__main__":
    main()

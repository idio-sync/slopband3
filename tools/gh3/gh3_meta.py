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
  char/main/custom/characters/names.txt              the names shown; lines for other prefabs kept

<pak> is the character's pak (`axel_1`, `Axel_1_color2`, ... under <extract>/DATA/COMPRESSED/PAK,
or a path). Nothing it writes belongs in the repo: it's all from the disc.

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

DEFAULT_EXTRACT = r"C:\Users\Virtual\Desktop\rb-imports\extract\x_gh3"
FEMALE = {"casey", "judy", "midori", "singer_female"}
CROP_X = {"axel_1": 200}  # pak (lower case) -> the 256-wide column's left edge in the 512 photo
PHOTO_TOP = 32            # rows of transparency above the photo in the 256x512 canvas
PHOTO_SIZE = 512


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
    """The magazine photo: (DXT5 blocks (hb, wb, 16) in PC byte order, RGBA (h, w, 4))."""
    imgs = gh3pak.Pak(pak_path).by_ext(".img")
    if len(imgs) != 1:
        raise ValueError(f"{pak_path}: {len(imgs)} .img entries, expected one")
    t = gh3tex.read_img(imgs[0].data)
    if t.gpu_format != gh3tex.GPU_DXT5 or (t.width, t.height) != (PHOTO_SIZE, PHOTO_SIZE) or t.endian != 1:
        raise ValueError(f"{pak_path}: expected a {PHOTO_SIZE}x{PHOTO_SIZE} DXT5 photo, got {t}")
    blocks = xtex.untile_blocks(t.data, t.width, t.height, xtex.ENC_DXT5, t.tiled)
    return blocks, t.decode()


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


def write_names(path, rows):
    """names.txt with rows' prefabs (re)written and other prefabs' lines kept."""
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
        mine, dx = portrait(pak_path, crop_x)
        gm.write(os.path.join(custom, "gen", r["prefab"] + ".bmp_xbox"), mine)
        gm.write(os.path.join(deluxe, r["prefab"] + "_keep.bmp_xbox"), dx)
        gm.write(os.path.join(custom, "gen", r["prefab"]), gm.chardesc(r["prefab"], g))
        long = f"  (over {gm.NAME_FIT} characters)" if len(r["name"]) > gm.NAME_FIT else ""
        print(f"{r['prefab']:<24} {pak_stem(pak_path):<16} {g:<7} {r['name']}{long}")
    write_names(os.path.join(custom, "names.txt"), rows)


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

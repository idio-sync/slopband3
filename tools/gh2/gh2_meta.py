"""Names, portraits and character descriptions for Guitar Hero II's outfits as band3 custom characters.

usage: python -I gh2_meta.py [--god <GoD .data dir>] [--extract <dir>] [--out <dir>] [--no-extract]

One entry per GH2 outfit model (19), in its default colour, as prefab_gh2_<dir>. Reads the
user's own GH2 disc (a GoD copy) and writes, under <out>/game (a drop-in for band3's game folder):

  char/main/custom/characters/gen/prefab_gh2_<dir>.bmp_xbox   portrait (band3's custom characters)
  char/prefab/images/gen/prefab_gh2_<dir>_keep.bmp_xbox      the same, for Rock Band 3 Deluxe's list
  char/main/custom/characters/gen/prefab_gh2_<dir>           BandCharDesc: gender, head hidden,
                                                             Rock Band 3's stock instruments
  char/main/custom/characters/names_gh2.txt                  the names shown (band3 reads
                                                             names.txt and every names_*.txt,
                                                             so GH3's names_gh3.txt sits beside it)

and <out>/gh2_meta.json, the table (dir, prefab, character, outfit, gender, name) for the rest
of the pipeline. Nothing it writes belongs in the repo: it's all from the disc.

- Names: GH2's ui/eng locale names each character (its symbol from config/gh2.dtb's
  `characters`) and each outfit (`<dir>_outfit`). `display_name()` decides the name shown
  ("[GH2] <Character>" for GH2's default outfit, "[GH2] <Character> 2" for the other); `NAMES`
  overrides it per outfit dir. Deluxe's Characters list cuts names off at about
  `NAME_FIT` characters; longer ones are flagged.
- Portraits: GH2's select-screen photo `photo_<dir>0` (the first of the outfit's four colours;
  metal1 is photo_metal10) is a 256x256 DXT1 with 4 mips. Rock Band 3's prefab portraits are
  256x512 DXT5 full-body cutouts on a transparent background (the game's own with 4 mips,
  174624 bytes; Deluxe's with none, 131104 bytes), so the photo goes in the middle of a
  transparent 256x512 canvas, its DXT1 blocks kept as they are where DXT5 can hold them.
  Both are RndBitmap files: a 32-byte little-endian header, then the levels' blocks in rows
  (not tiled), each 16-bit word byte-swapped, as the Xbox 360 keeps them.
- Gender isn't in GH2's data: the alterna, goth and rock characters are female (rock's is the
  one Deluxe has as prefab_gh_casey, female there too); the rest are male.
"""
import argparse
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))
import extract as gh2_extract  # noqa: E402
import read_game_config as rgc  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_EXTRACT = rb_imports.path(r"extract\x_gh2_meta")
DEFAULT_OUT = rb_imports.path(r"gh2-work\meta")
PATTERNS = ["ui/eng/gen/locale.dtb", "config/gen/gh2.dtb", "ui/image/ng/gen/photo_*"]

OUTFITS = gh2_extract.OUTFITS
FEMALE = {"alterna", "goth", "rock"}  # GH2 character symbols
PREFAB = "prefab_gh2_{}"
NAMES_FILE = "names_gh2.txt"  # band3 reads names.txt and every names_*.txt beside it

# ---- the name shown: change the style here ---------------------------------------------------
NAME_FIT = 25  # about what Rock Band 3 Deluxe's Characters list shows before cutting a name off
NAMES = {}     # outfit dir -> name shown, overriding display_name() (e.g. "metal1": "Axel (GH2)")


def display_name(r):
    """The name shown for one outfit. r: a table() row without "name": dir, character (GH2's
    name, e.g. "Axel Steel"), outfit (GH2's outfit name, title-cased, "" when the character
    has one outfit), outfit_index (0-based), outfit_count."""
    if r["dir"] in NAMES:
        return NAMES[r["dir"]]
    # "[GH2] Axel Steel" for GH2's default outfit, "[GH2] Axel Steel 2" for the other (user's
    # choice, 2026-11-19): fits Deluxe's list and groups like its other "[Source] Name" customs.
    return f"[GH2] {r['character']}" + (f" {r['outfit_index'] + 1}" if r["outfit_index"] else "")

# Rock Band 3's stock instruments, as Deluxe's whole-body characters (prefab_gh_casey) have them
INSTRUMENTS = (("guitar", "51squier_paint"), ("bass", "precision01_paint"),
               ("drum", "ludclassic_ludwigburst"), ("mic", "beta57_resource"),
               ("keyboard", "m50_resource"))
OUTFIT_PIECES = ("eyebrows", "earrings", "facehair", "glasses", "hair", "piercings", "feet", "hands",
                 "legs", "rings", "torso", "wrist")

# RndBitmap
DXT1, DXT5 = 8, 24
CANVAS_W, CANVAS_H = 256, 512
PHOTO_Y = 128  # a multiple of 64, so the photo stays block-aligned in each mip
GAME_MIPS, DELUXE_MIPS = 4, 0


# ---- GH2 data -------------------------------------------------------------------------------

def read_dtb(path):
    return rgc.parse_dtb(rgc.decrypt(open(path, "rb").read()))


def text(s):
    """A locale string: GH2 keeps UTF-8 bytes, which parse_dtb reads as Latin-1."""
    try:
        return s.encode("latin-1").decode("utf-8")
    except UnicodeError:
        return s


def characters(gh2):
    """{dir: (character symbol, outfit index, outfit count)} from config/gh2.dtb's characters."""
    for node in gh2:
        if isinstance(node, list) and node and node[0] == "characters":
            out = {}
            for ch in node[1:]:
                dirs = [o[0] for o in ch[1:] if isinstance(o, list) and o]
                for i, d in enumerate(dirs):
                    out[d] = (ch[0], i, len(dirs))
            return out
    sys.exit("config/gh2.dtb has no characters list")


def locale(tree):
    return {n[0]: text(n[1]) for n in tree
            if isinstance(n, list) and len(n) >= 2 and isinstance(n[0], str) and isinstance(n[1], str)}


def table(root):
    chars = characters(read_dtb(os.path.join(root, "config", "gen", "gh2.dtb")))
    loc = locale(read_dtb(os.path.join(root, "ui", "eng", "gen", "locale.dtb")))
    rows = []
    for d in OUTFITS:
        if d not in chars:
            sys.exit(f"{d} isn't in GH2's characters list")
        sym, index, count = chars[d]
        name = loc.get(sym) or sys.exit(f"the locale has no name for {sym}")
        outfit = loc.get(f"{d}_outfit", "").strip()
        outfit = " ".join(w.capitalize() for w in outfit.split()) if outfit else f"Outfit {index + 1}"
        r = {"dir": d, "prefab": PREFAB.format(d), "character": name, "symbol": sym,
             "outfit": outfit if count > 1 else "", "outfit_index": index, "outfit_count": count,
             "default_outfit": index == 0, "gender": "female" if sym in FEMALE else "male",
             "photo": f"photo_{d}0_keep.bmp_xbox"}
        r["name"] = display_name(r)
        rows.append(r)
    return rows


# ---- RndBitmap and DXT ----------------------------------------------------------------------

def swap16(b):
    out = bytearray(len(b))
    out[0::2], out[1::2] = b[1::2], b[0::2]
    return bytes(out)


def rgb565(c):
    return (((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31)


def to565(p):
    return ((p[0] * 31 + 127) // 255) << 11 | ((p[1] * 63 + 127) // 255) << 5 | ((p[2] * 31 + 127) // 255)


def read_bitmap(data):
    """(encoding, mips, width, height, levels' raw block bytes, as the Xbox keeps them)."""
    enc = struct.unpack_from("<I", data, 2)[0]
    mips = data[6]
    w, h = struct.unpack_from("<HH", data, 7)
    bs = 8 if enc == DXT1 else 16
    levels, at, lw, lh = [], 32, w, h
    for _ in range(mips + 1):
        n = max(lw // 4, 1) * max(lh // 4, 1) * bs
        levels.append(data[at:at + n])
        at += n
        lw, lh = max(lw // 2, 4), max(lh // 2, 4)
    if at != len(data):
        raise ValueError(f"bitmap is {len(data)} bytes, its header says {at}")
    return enc, mips, w, h, levels


def dxt1_palette(c0, c1):
    a, b = rgb565(c0), rgb565(c1)
    if c0 > c1:
        return [a + (255,), b + (255,), tuple((2 * x + y) // 3 for x, y in zip(a, b)) + (255,),
                tuple((x + 2 * y) // 3 for x, y in zip(a, b)) + (255,)]
    return [a + (255,), b + (255,), tuple((x + y) // 2 for x, y in zip(a, b)) + (255,), (0, 0, 0, 0)]


def decode_dxt1(level, w, h):
    """RGBA rows, and the blocks (PC byte order) for re-use."""
    px = [[(0, 0, 0, 0)] * w for _ in range(h)]
    blocks = {}
    at = 0
    for by in range(h // 4):
        for bx in range(w // 4):
            blk = swap16(level[at:at + 8])
            at += 8
            blocks[(bx, by)] = blk
            c0, c1, idx = struct.unpack("<HHI", blk)
            pal = dxt1_palette(c0, c1)
            for i in range(16):
                px[by * 4 + i // 4][bx * 4 + i % 4] = pal[(idx >> (2 * i)) & 3]
    return px, blocks


def encode_colors(pixels):
    """A four-colour DXT colour block (8 bytes, PC order) for 16 RGB(A) pixels."""
    pts = [p[:3] for p in pixels]
    mean = [sum(p[k] for p in pts) / 16 for k in range(3)]
    cov = [[sum((p[i] - mean[i]) * (p[j] - mean[j]) for p in pts) for j in range(3)] for i in range(3)]
    axis = [1.0, 1.0, 1.0]
    for _ in range(4):
        axis = [sum(cov[i][j] * axis[j] for j in range(3)) for i in range(3)]
        n = max(abs(x) for x in axis) or 1.0
        axis = [x / n for x in axis]
    proj = [sum((p[k] - mean[k]) * axis[k] for k in range(3)) for p in pts]
    hi, lo = pts[proj.index(max(proj))], pts[proj.index(min(proj))]
    c0, c1 = to565(hi), to565(lo)
    if c0 < c1:
        c0, c1 = c1, c0
    if c0 == c1:
        return struct.pack("<HHI", c0, c1, 0)
    pal = dxt1_palette(c0, c1)
    idx = 0
    for i, p in enumerate(pts):
        best = min(range(4), key=lambda k: sum((p[c] - pal[k][c]) ** 2 for c in range(3)))
        idx |= best << (2 * i)
    return struct.pack("<HHI", c0, c1, idx)


def encode_alpha(alphas):
    a0, a1 = max(alphas), min(alphas)
    if a0 == a1:
        return bytes([a0, a1, 0, 0, 0, 0, 0, 0])
    pal = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
    idx = 0
    for i, a in enumerate(alphas):
        idx |= min(range(8), key=lambda k: abs(a - pal[k])) << (3 * i)
    return bytes([a0, a1]) + idx.to_bytes(6, "little")


def downsample(px):
    h, w = len(px), len(px[0])
    out = []
    for y in range(0, h, 2):
        row = []
        for x in range(0, w, 2):
            q = (px[y][x], px[y][x + 1], px[y + 1][x], px[y + 1][x + 1])
            row.append(tuple((sum(p[c] for p in q) + 2) // 4 for c in range(4)))
        out.append(row)
    return out


def encode_dxt5(px, keep=None):
    """DXT5 blocks (Xbox order) for RGBA rows. keep: {(bx, by): DXT1 block} copied where the
    block is four-colour (DXT5's colour half always is) and wholly opaque."""
    h, w = len(px), len(px[0])
    out = bytearray()
    for by in range(h // 4):
        for bx in range(w // 4):
            pixels = [px[by * 4 + i // 4][bx * 4 + i % 4] for i in range(16)]
            alphas = [p[3] for p in pixels]
            src = keep.get((bx, by)) if keep else None
            c0, c1 = struct.unpack_from("<HH", src) if src is not None else (0, 0)
            if c0 > c1 and min(alphas) == 255:
                color = src
            elif max(alphas) == 0:
                color = bytes(8)
            else:
                color = encode_colors(pixels)
            out += swap16(encode_alpha(alphas) + color)
    return bytes(out)


def header(encoding, bpp, mips, w, h):
    return struct.pack("<BBIBHHH", 1, bpp, encoding, mips, w, h, w * bpp // 8) + bytes(19)


def portrait(photo):
    """(the game's portrait with 4 mips, Deluxe's with none) from a GH2 photo bitmap."""
    enc, _, w, h, levels = read_bitmap(photo)
    if enc != DXT1 or (w, h) != (256, 256):
        raise ValueError(f"expected a 256x256 DXT1 photo, got encoding {enc} {w}x{h}")
    rgba, blocks = decode_dxt1(levels[0], w, h)
    x0 = (CANVAS_W - w) // 2
    canvas = [[(0, 0, 0, 0)] * CANVAS_W for _ in range(CANVAS_H)]
    for y in range(h):
        canvas[PHOTO_Y + y][x0:x0 + w] = rgba[y]
    keep = {(bx + x0 // 4, by + PHOTO_Y // 4): b for (bx, by), b in blocks.items()}
    top = encode_dxt5(canvas, keep)
    data = [top]
    level = canvas
    for _ in range(GAME_MIPS):
        level = downsample(level)
        data.append(encode_dxt5(level))
    game = header(DXT5, 8, GAME_MIPS, CANVAS_W, CANVAS_H) + b"".join(data)
    deluxe = header(DXT5, 8, DELUXE_MIPS, CANVAS_W, CANVAS_H) + top
    return game, deluxe


# ---- BandCharDesc (rev 0x11, big-endian; see src/Game/classic_characters_model.h) -----------

def bstr(s):
    b = s.encode("latin-1")
    return struct.pack(">I", len(b)) + b


def chardesc(prefab, gender):
    """A saved BandCharDesc as Deluxe's whole-body characters have them: the head hidden (the
    model has its own), no outfit pieces (band3 sets the character's scene as one), Rock Band
    3's stock instruments, average build."""
    out = struct.pack(">II", 0x11, 2) + bstr("") + b"\0" + bstr("")   # rev; Hmx::Object, no note
    out += bstr(prefab) + bstr(gender) + struct.pack(">i", 1)          # skin color
    # head: hidden; eye colour, shape, chin, chin w/h, jaw w/h, nose, nose w/h, eye, eye
    # separation/height/rotation, mouth, mouth w/h, brow separation/height. The sliders at
    # 0.5, BandHeadShaper's neutral (0 is each one's far end: eyes 0.24 in low and 0.2 in
    # closer together, should the game shape a head on it)
    out += b"\1" + struct.pack(">iiiffffiffifffiffff", 0, 0, 0, 0.5, 0.5, 0.5, 0.5, 0, 0.5, 0.5,
                                0, 0.5, 0.5, 0.5, 0, 0.5, 0.5, 0.5, 0.5)
    for _ in OUTFIT_PIECES:
        out += bstr("") + bytes(3)
    out += struct.pack(">fff", 0.5, 0.5, 0.5)                          # height, weight, muscle
    for _, item in INSTRUMENTS:
        out += bstr(item) + bytes(3)
    return out + struct.pack(">I", 0)                                  # no patches


# ---- main -----------------------------------------------------------------------------------

def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def write_game(rows, extract_root, game):
    """Portraits (both), BandCharDescs and names_gh2.txt for rows, under a game folder."""
    custom = os.path.join(game, "char", "main", "custom", "characters")
    deluxe = os.path.join(game, "char", "prefab", "images", "gen")
    for r in rows:
        photo = open(os.path.join(extract_root, "ui", "image", "ng", "gen", r["photo"]), "rb").read()
        mine, dx = portrait(photo)
        write(os.path.join(custom, "gen", r["prefab"] + ".bmp_xbox"), mine)
        write(os.path.join(deluxe, r["prefab"] + "_keep.bmp_xbox"), dx)
        write(os.path.join(custom, "gen", r["prefab"]), chardesc(r["prefab"], r["gender"]))
        long = f"  (over {NAME_FIT} characters: {len(r['name'])})" if len(r["name"]) > NAME_FIT else ""
        print(f"{r['dir']:<12} {r['prefab']:<24} {r['gender']:<7} {r['name']}{long}")
    names = "# prefab<TAB>name shown (band3: docs/integrations.md, Custom characters)\n"
    names += "".join(f"{r['prefab']}\t{r['name']}\n" for r in rows)
    write(os.path.join(custom, NAMES_FILE), names.encode("utf-8"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--god", default=gh2_extract.DEFAULT_GOD)
    ap.add_argument("--extract", default=DEFAULT_EXTRACT)
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--no-extract", action="store_true", help="use what's in --extract already")
    a = ap.parse_args()
    if not a.no_extract:
        gh2_extract.extract(a.god, a.extract, PATTERNS)
    rows = table(a.extract)
    game = os.path.join(a.out, "game")
    write_game(rows, a.extract, game)
    write(os.path.join(a.out, "gh2_meta.json"), json.dumps(rows, indent=1, ensure_ascii=False).encode("utf-8"))
    print(f"{len(rows)} characters under {game}")


if __name__ == "__main__":
    main()

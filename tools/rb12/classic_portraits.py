"""Portraits for the classic (Rock Band 1/2) characters, taken by Rock Band 3's own closet camera.

usage:
  classic_portraits.py take <game dir with char/main/classic/characters/gen> [--http PORT] [--only a,b]
  classic_portraits.py convert <user data game dir> <out game dir> [--only a,b] [--sheet out.png]

RB1/RB2 ship no pictures of their stock characters, so each is posed and drawn the way Harmonix
made Rock Band 3's prefab portraits: the closet's portrait (world/meta/closet/portrait.milo, a
TexRenderer drawing the character in the user's slot into a 256x512 target). Their cheat saved
a prefab's portrait to char/prefab/images/<name>_keep.bmp; retail has that switched off, so
band3's src/Hooks/portrait_save.cpp saves the closet's next portrait to the path in the script
variable $band3_portrait_save.

take: band3 running with http_enabled + http_allow_scripts (band3 built with portrait_save.cpp),
  a profile signed in, on the main menu. Opens Create Character for pad 0, then for each classic
  character gives the closet character its look ({$c set test_prefab P} {$c copy_prefab}
  {$c start_load FALSE}), waits for it to load, and asks for a portrait. The .bmp files land in
  the user data's game folder, portraits/classic/<prefab>.bmp. Leaves the game in the creator
  (back out without creating: nothing is saved to the profile). The portraits/classic folder
  must exist in the user data's game folder BEFORE band3 starts (game:\ writes only see folders
  there at launch). Framing and poses are the closet's own (portrait.shot; portrait_clips.milo's
  four poses per gender, picked at random), as RB3 draws players' characters: full body, a
  little smaller than Harmonix's own prefab pictures (knee-up).
convert: those 32-bit .bmp files -> <out>/char/prefab/images/gen/<prefab>_keep.bmp_xbox, the
  256x512 DXT5 RndBitmap (no mips, as Rock Band 3 Deluxe's prefab portraits) that the
  Characters list loads for a prefab, in Deluxe and in plain RB3 (band_keep.dta's prefab_mgr
  portrait path prefix/suffix).
"""
import os
import struct
import sys
import time
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "gh2"))

SAVE_DIR = "portraits/classic"


def prefabs(game):
    gen = os.path.join(game, "char", "main", "classic", "characters", "gen")
    return sorted(f for f in os.listdir(gen) if f.startswith("prefab_classic_") and "." not in f)


def execute(port, script):
    url = f"http://127.0.0.1:{port}/execute?script=" + urllib.parse.quote(script)
    return urllib.request.urlopen(url, timeout=30).read().decode("utf-8", "replace")


def take(game, port, only, out_game):
    names = [n for n in prefabs(game) if not only or n in only]
    execute(port, "{do {set $u {user_mgr get_user_from_pad_num 0}} {critical_user_listener set_critical_user $u}"
                  " {closet_mgr set_user $u} {closet_mgr set_return_screen main_hub_screen} {net_sync disable}"
                  " {ui goto_screen charactercreator_screen}}")
    time.sleep(20)  # the barbershop's door camera
    for i, name in enumerate(names):
        path = f"{SAVE_DIR}/{name}.bmp"
        target = os.path.join(out_game, *path.split("/"))
        if os.path.exists(target):
            os.remove(target)
        execute(port, "{do {set $c {$bandwardrobe get_character {closet_mgr get_user_slot}}}"
                      f" {{set $p {{find_obj {{bandchardesc_prefabs}} {name}}}}}"
                      " {if $p {do {$c set test_prefab $p} {$c copy_prefab} {$c start_load FALSE}}}}")
        time.sleep(float(os.environ.get("CP_WAIT", "7")))  # loading the outfit; the pose settles
        execute(port, f'{{set $band3_portrait_save "{path}"}}')
        for _ in range(40):
            time.sleep(0.25)
            if os.path.exists(target) and os.path.getsize(target) > 0:
                break
        print(f"{i + 1}/{len(names)} {name}: {'ok' if os.path.exists(target) else 'MISSING'}", flush=True)


# ---- convert -----------------------------------------------------------------------------------

def read_bmp(path):
    """RGBA rows (top first) of a 32-bit (or 24-bit) BI_RGB / BI_BITFIELDS .bmp."""
    d = open(path, "rb").read()
    if d[:2] != b"BM":
        raise ValueError(f"{path} isn't a .bmp")
    off = struct.unpack_from("<I", d, 10)[0]
    w, h = struct.unpack_from("<ii", d, 18)
    bpp = struct.unpack_from("<H", d, 28)[0]
    if bpp not in (24, 32):
        raise ValueError(f"{path}: {bpp} bits per pixel")
    stride = (w * bpp // 8 + 3) & ~3
    rows = []
    for y in range(abs(h)):
        at = off + y * stride
        row = []
        for x in range(w):
            p = d[at + x * bpp // 8: at + (x + 1) * bpp // 8]
            # RndBitmap::SaveBmp writes the Xbox's ARGB pixels as they are: A, R, G, B bytes
            row.append((p[1], p[2], p[3], p[0]) if bpp == 32 else (p[2], p[1], p[0], 255))
        rows.append(row)
    if h > 0:
        rows.reverse()
    return rows


def convert(src_game, out_game, only, sheet):
    import gh2_meta as gm
    src = os.path.join(src_game, *SAVE_DIR.split("/"))
    dst = os.path.join(out_game, "char", "prefab", "images", "gen")
    os.makedirs(dst, exist_ok=True)
    done = []
    for f in sorted(os.listdir(src)):
        name = f[:-4]
        if not f.endswith(".bmp") or (only and name not in only):
            continue
        px = read_bmp(os.path.join(src, f))
        if (len(px[0]), len(px)) != (gm.CANVAS_W, gm.CANVAS_H):
            print(f"{name}: {len(px[0])}x{len(px)}, not {gm.CANVAS_W}x{gm.CANVAS_H}; skipped")
            continue
        data = gm.header(gm.DXT5, 8, 0, gm.CANVAS_W, gm.CANVAS_H) + gm.encode_dxt5(px)
        with open(os.path.join(dst, name + "_keep.bmp_xbox"), "wb") as o:
            o.write(data)
        done.append((name, px))
        print(name, len(data))
    if sheet and done:
        from PIL import Image
        cols = 13
        rows = (len(done) + cols - 1) // cols
        im = Image.new("RGBA", (cols * 128, rows * 256), (40, 40, 48, 255))
        for i, (name, px) in enumerate(done):
            one = Image.new("RGBA", (256, 512))
            one.putdata([p for row in px for p in row])
            one = one.resize((128, 256))
            im.alpha_composite(one, ((i % cols) * 128, (i // cols) * 256))
        im.save(sheet)
    print(f"{len(done)} portraits in {dst}")


def main():
    if len(sys.argv) < 4 and not (len(sys.argv) == 3 and sys.argv[1] == "take"):
        sys.exit(__doc__)
    only = set(sys.argv[sys.argv.index("--only") + 1].split(",")) if "--only" in sys.argv else None
    if sys.argv[1] == "take":
        port = int(sys.argv[sys.argv.index("--http") + 1]) if "--http" in sys.argv else 21262
        out_game = sys.argv[sys.argv.index("--out") + 1] if "--out" in sys.argv else sys.argv[2]
        take(sys.argv[2], port, only, out_game)
    elif sys.argv[1] == "convert":
        sheet = sys.argv[sys.argv.index("--sheet") + 1] if "--sheet" in sys.argv else None
        convert(sys.argv[2], sys.argv[3], only, sheet)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()

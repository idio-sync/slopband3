"""Portraits for the Brütal Legend roster, taken by Rock Band 3's own closet camera.

    python -B tools/bl/portraits.py take <user data game dir> [--http PORT] [--only a,b]
    python -B tools/bl/portraits.py convert <user data game dir> [<out game dir>] [--only a,b] [--sheet out.png]

Brütal Legend ships no select-screen pictures, so each character is drawn the way the classic
(RB1/RB2) characters were (tools/rb12/classic_portraits.py): band3 running with http_enabled +
http_allow_scripts, a profile signed in, on the main menu; `take` opens Create Character, gives
the closet character each prefab's look and has src/Hooks/portrait_save.cpp save the closet's
portrait to portraits/bl/<prefab>.bmp in the user data's game folder. That folder must exist
BEFORE band3 starts (game:\\ writes only see folders there at launch).

`convert` writes both pictures a custom character needs (default out: the roster's drop-in):
  char/main/custom/characters/gen/<prefab>.bmp_xbox      band3's custom characters (4 mips)
  char/prefab/images/gen/<prefab>_keep.bmp_xbox          Rock Band 3 Deluxe's list (no mips)
the same 256x512 DXT5 RndBitmaps tools/gh2/gh2_meta.py makes for the Guitar Hero characters.
"""
import os
import sys
import time

from bl_paths import REPO, WORK

sys.path.insert(0, str(REPO / "tools" / "gh2"))
sys.path.insert(0, str(REPO / "tools" / "rb12"))
import classic_portraits as cp  # noqa: E402
import gh2_meta as gm  # noqa: E402

SAVE_DIR = "portraits/bl"
DROPIN = WORK / "roster" / "dropin" / "game"


def roster():
    from build_roster import CAST
    return [c.prefab for c in CAST]


def take(game, port, only):
    names = [n for n in roster() if not only or n in only]
    os.makedirs(os.path.join(game, *SAVE_DIR.split("/")), exist_ok=True)
    cp.execute(port, "{do {set $u {user_mgr get_user_from_pad_num 0}} {critical_user_listener set_critical_user $u}"
                     " {closet_mgr set_user $u} {closet_mgr set_return_screen main_hub_screen} {net_sync disable}"
                     " {ui goto_screen charactercreator_screen}}")
    time.sleep(20)  # the barbershop's door camera
    missing = []
    for i, name in enumerate(names):
        path = f"{SAVE_DIR}/{name}.bmp"
        target = os.path.join(game, *path.split("/"))
        if os.path.exists(target):
            os.remove(target)
        cp.execute(port, "{do {set $c {$bandwardrobe get_character {closet_mgr get_user_slot}}}"
                         f" {{set $p {{find_obj {{bandchardesc_prefabs}} {name}}}}}"
                         " {if $p {do {$c set test_prefab $p} {$c copy_prefab} {$c start_load FALSE}}}}")
        time.sleep(float(os.environ.get("CP_WAIT", "9")))  # loading the outfit; the pose settles
        cp.execute(port, f'{{set $band3_portrait_save "{path}"}}')
        for _ in range(40):
            time.sleep(0.25)
            if os.path.exists(target) and os.path.getsize(target) > 0:
                break
        ok = os.path.exists(target)
        if not ok:
            missing.append(name)
        print(f"{i + 1}/{len(names)} {name}: {'ok' if ok else 'MISSING'}", flush=True)
    if missing:
        raise SystemExit(f"{len(missing)} portrait(s) missing: {', '.join(missing)}")


def encode(px):
    """(band3's with 4 mips, Deluxe's with none) from RGBA rows."""
    top = gm.encode_dxt5(px)
    data, level = [top], px
    for _ in range(gm.GAME_MIPS):
        level = gm.downsample(level)
        data.append(gm.encode_dxt5(level))
    game = gm.header(gm.DXT5, 8, gm.GAME_MIPS, gm.CANVAS_W, gm.CANVAS_H) + b"".join(data)
    deluxe = gm.header(gm.DXT5, 8, gm.DELUXE_MIPS, gm.CANVAS_W, gm.CANVAS_H) + top
    return game, deluxe


def convert(src_game, out_game, only, sheet):
    src = os.path.join(src_game, *SAVE_DIR.split("/"))
    gen = os.path.join(out_game, "char", "main", "custom", "characters", "gen")
    keep = os.path.join(out_game, "char", "prefab", "images", "gen")
    os.makedirs(gen, exist_ok=True)
    os.makedirs(keep, exist_ok=True)
    done = []
    for name in roster():
        f = os.path.join(src, name + ".bmp")
        if (only and name not in only) or not os.path.exists(f):
            continue
        px = cp.read_bmp(f)
        if (len(px[0]), len(px)) != (gm.CANVAS_W, gm.CANVAS_H):
            print(f"{name}: {len(px[0])}x{len(px)}, not {gm.CANVAS_W}x{gm.CANVAS_H}; skipped")
            continue
        game, deluxe = encode(px)
        with open(os.path.join(gen, name + ".bmp_xbox"), "wb") as o:
            o.write(game)
        with open(os.path.join(keep, name + "_keep.bmp_xbox"), "wb") as o:
            o.write(deluxe)
        done.append((name, px))
        print(name, len(game), len(deluxe))
    if sheet and done:
        from PIL import Image
        im = Image.new("RGBA", (len(done) * 128, 256), (40, 40, 48, 255))
        for i, (_, px) in enumerate(done):
            one = Image.new("RGBA", (256, 512))
            one.putdata([p for row in px for p in row])
            im.alpha_composite(one.resize((128, 256)), (i * 128, 0))
        im.save(sheet)
    print(f"{len(done)} portraits in {out_game}")


def main():
    args = sys.argv[1:]
    only = set(args[args.index("--only") + 1].split(",")) if "--only" in args else None
    if len(args) >= 2 and args[0] == "take":
        port = int(args[args.index("--http") + 1]) if "--http" in args else 21272
        take(args[1], port, only)
    elif len(args) >= 2 and args[0] == "convert":
        out = args[2] if len(args) > 2 and not args[2].startswith("--") else str(DROPIN)
        sheet = args[args.index("--sheet") + 1] if "--sheet" in args else None
        convert(args[1], out, only, sheet)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()

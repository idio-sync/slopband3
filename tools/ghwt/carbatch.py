"""Export the GHWT story characters (Create-A-Rocker presets) to glbs with render sheets.

usage: carbatch.py [slug ...] [--work DIR] [--jobs N]     (default: ghwt_meta.STORY_ROSTER)

Per character, in <work>/<slug>/: prefab_ghwt_<slug>.glb (+ .report.txt), bind.png, bends.png,
face.png (jaw bent 20 deg), rb3rest.png (batch.py's sheets). Then <work>/contact_sheet.png:
each character's bind front beside GHWT's own preset photo (cas_ui.pak's photo_<name>, when
there is one), and <work>/carbatch_report.txt.
"""
import argparse
import concurrent.futures
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import batch  # noqa: E402
import ghwt_meta  # noqa: E402

WORK = os.path.join(ghwt_meta.WORK, "story")
PHOTO = {"axel": "axel", "casey": "casey", "izzy": "izzy", "judy": "judy", "johnny": "johnny", "lars": "lars",
         "midori": "midori", "clive": "clive", "pandora": "pandora", "eddie": "eddie", "matty": "drummer",
         "shirley": "bassist", "marcus": "guitarist", "riki": "singer", "nick": "bestbuykid", "rina": "rina",
         "viper": "gh4_car_winner"}


def one(slug, work, extract):
    import carbuild
    r = ghwt_meta.row(slug)
    d = os.path.join(work, slug)
    os.makedirs(d, exist_ok=True)
    glb = os.path.join(d, r["prefab"] + ".glb")
    ex = carbuild.export(r["preset"], glb, extract, face=ghwt_meta.STORY_FACE.get(slug, "nomouth"),
                         reweight="hair")
    batch.render(glb, os.path.join(d, "bind.png"), "--views", "front,side,back")
    bends = []
    for b in batch.BENDS:
        bends += ["--bend", b]
    batch.render(glb, os.path.join(d, "bends.png"), "--views", "front,side", *bends)
    batch.render(glb, os.path.join(d, "face.png"), "--views", "front,side", "--focus", "bone_head.mesh:10",
                 "--bend", "bone_jaw.mesh:-20", "--size", "800")
    batch.render(glb, os.path.join(d, "rb3rest.png"), "--views", "front,side", "--rb3-rest", batch.RB3_REST,
                 "--rest-only")
    keep = ("face mode", "left out", "colour", "tattoo", "swap", "removal", "physique: bones", "not found",
            "NOT applied", "every triangle")
    return slug, [s for s in ex.log if any(w in s for w in keep)]


def photos(extract):
    """preset photo name -> RGB image, from cas_ui.pak."""
    import wtpak
    import wttex
    from PIL import Image
    want = {wtpak.qbkey(f"photo_{n}"): n for n in set(PHOTO.values())}
    out = {}
    for e in wtpak.Pak(os.path.join(extract, "DATA", "COMPRESSED", "PAK", "cas_ui.pak.xen")).entries:
        n = want.get(e.name) or want.get(e.full)
        if n and e.ext() == ".img" and n not in out:
            out[n] = Image.fromarray(wttex.gh3tex.read_img(e.data).decode()).convert("RGB")
    return out


def contact_sheet(work, slugs, extract):
    from PIL import Image, ImageDraw
    ph = photos(extract)
    tiles = []
    for s in slugs:
        im = Image.open(os.path.join(work, s, "bind.png")).convert("RGB")
        w, h = im.size
        im = im.crop((0, 0, w // 3 + 20, h))
        p = ph.get(PHOTO.get(s, ""))
        tiles.append((s, im, p))
    cw = max(t[1].size[0] for t in tiles) + 130
    ch = max(t[1].size[1] for t in tiles)
    cols = 6
    rows = (len(tiles) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * cw, rows * (ch + 20)), (236, 236, 236))
    dr = ImageDraw.Draw(sheet)
    for i, (s, im, p) in enumerate(tiles):
        x, y = (i % cols) * cw, (i // cols) * (ch + 20)
        sheet.paste(im, (x, y + 20))
        if p is not None:
            sheet.paste(p.resize((128, 128)), (x + im.size[0], y + 20))
        dr.text((x + 6, y + 4), ghwt_meta.STORY[s][1], fill=(0, 0, 0))
    out = os.path.join(work, "contact_sheet.png")
    sheet.save(out)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("slugs", nargs="*")
    ap.add_argument("--work", default=WORK)
    ap.add_argument("--extract", default=ghwt_meta.EXTRACT)
    ap.add_argument("--jobs", type=int, default=4)
    a = ap.parse_args()
    slugs = a.slugs or ghwt_meta.STORY_ROSTER
    lines = []
    with concurrent.futures.ProcessPoolExecutor(max_workers=a.jobs) as pool:
        futs = {pool.submit(one, s, a.work, a.extract): s for s in slugs}
        for f in concurrent.futures.as_completed(futs):
            s = futs[f]
            try:
                _, notes = f.result()
                lines += [f"== {s}"] + notes
                print("ok", s, flush=True)
            except Exception as e:  # noqa: BLE001
                import traceback
                lines += [f"== {s} FAILED {e}", traceback.format_exc()]
                print("FAILED", s, e, flush=True)
    with open(os.path.join(a.work, "carbatch_report.txt"), "w", encoding="utf-8") as fh:
        fh.write("\n".join(lines) + "\n")
    ok = [s for s in slugs if os.path.isfile(os.path.join(a.work, s, "bind.png"))]
    print(contact_sheet(a.work, ok, a.extract))


if __name__ == "__main__":
    main()

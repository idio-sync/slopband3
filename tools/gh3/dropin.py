"""Build the Guitar Hero III characters' drop-in game folder from the GoD in one run.

usage: python -I dropin.py [pak ...] [--work DIR] [--out DIR] [--no-extract] [--jobs N]
                           [--no-sheet] [--lip-damp X] [--reweight auto|none|PRESET]
                           [--hair rigid|physics] [--cloth auto|rigid|physics]
                           [--gltfmilo EXE] [--validator validate.js]

The GH3 twin of tools/gh2/dropin.py (whose conversion, milo check, rest render, report and
contact sheet it uses). Per outfit (default: gh3_meta.ROSTER, 23 outfits, each in its default
colour, i.e. the base pak): gh3gltf.py's export with its defaults (gh3 bind, --face-fit eyes,
--eye-weight 0.5, the hand fit, --lip-damp 0.5), reweight.py's "auto" weights (hair rigid on
the head, Grim Ripper's wing bases on spine3), --hair physics (hanging hair simulated; --hair
rigid for none) and --cloth auto (Grim Ripper's wings and feather layer simulated from spine3,
gh3gltf.CLOTH_DEFAULT; GH3_FORMAT_NOTES.md, "Wings") to prefab_gh3_<pak>.glb, then glTFMilo
(MiloGLTFUtils.exe --type character --platform xbox --ignore_tex_size_limits --report true,
run in the outfit's own scratch folder) to prefab_gh3_<pak>.milo_xbox. A conversion counts only
if the milo exists and the log ends in [SUCCESS] (glTFMilo exits 0 on errors), hairphys.py
patches its CharHair and matlight.py its Mats' lighting (the GH3 materials' specular colour and
power, diffuse colour, rim, hair sheen), and tools/gh2/ao.py bakes the ambient occlusion into
the vertex colours (--no-ao: glTFMilo's white). Then gh3_meta.py's portraits (the pak's magazine
photo), head-hidden BandCharDescs and names.

<out>/game/ is laid out as it goes into band3's game folder:
  char/main/custom/characters/gen/prefab_gh3_<pak>.milo_xbox   the scene (glTFMilo)
  char/main/custom/characters/gen/prefab_gh3_<pak>.bmp_xbox    portrait (band3)
  char/main/custom/characters/gen/prefab_gh3_<pak>             BandCharDesc, head hidden
  char/main/custom/characters/gen/prefab_gh3_<pak>.lengths     its own bone lengths
                                                               (tools/gh2/lengths.py)
  char/main/custom/characters/names_gh3.txt                    names shown (band3 reads it
                                                               beside names.txt and GH2's
                                                               names_gh2.txt)
  char/prefab/images/gen/prefab_gh3_<pak>_keep.bmp_xbox        portrait (Rock Band 3 Deluxe)
<out>/build/<pak>/ holds the glb, its PNGs and report, glTFMilo's log, the RB3-rest render and
the portrait as a PNG; <out>/report.md the static checks (as GH2's, plus the face fit's head
shift and the face joints' distance from GH3's bones); <work>/dropin_contact_sheet.png every
outfit on RB3's rest skeleton, front and side; <work>/dropin_portraits.png the portraits.

A full run (no pak named) empties <out>/game first. Nothing here is copied anywhere else.
Everything it writes comes from the disc: none of it belongs in the repo.
"""
import argparse
import concurrent.futures
import importlib.util
import json
import os
import shutil
import sys
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
GH2 = os.path.join(os.path.dirname(HERE), "gh2")
REPO = os.path.dirname(os.path.dirname(HERE))


def _load(name, path):
    """A module by path: tools/gh2 and tools/gh3 both have an extract.py and a dropin.py."""
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


gh3_extract = _load("gh3_extract", os.path.join(HERE, "extract.py"))
gh2d = _load("gh2_dropin", os.path.join(GH2, "dropin.py"))
sys.path.insert(0, HERE)
import gh3_meta  # noqa: E402
import gh3gltf  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_WORK = rb_imports.path(r"gh3-work")
CUSTOM = gh2d.CUSTOM
DELUXE_IMAGES = gh2d.DELUXE_IMAGES


# ---- one outfit (runs in a worker process) ----------------------------------------------------

_RB3 = {}


def rb3_skeleton(path, gender=None):
    """RB3's rest as the game gives a character of this gender (gh2gltf.Skeleton)."""
    if (path, gender) not in _RB3:
        _RB3[path, gender] = gh3gltf.Skeleton(path, gender)
    return _RB3[path, gender]


def cloth_for(dn, mode):
    """--cloth auto: physics for gh3gltf.CLOTH_DEFAULT's outfits (Grim Ripper's wings), else rigid."""
    if mode == "auto":
        return "physics" if dn in gh3gltf.CLOTH_DEFAULT else "rigid"
    return mode


def build_outfit(pak_name, cfg):
    gh3_meta.use(cfg["game"])       # a worker process starts on GH3's tables
    t0 = time.time()
    dn = pak_name.lower()
    res = {"dir": dn, "pak": pak_name, "prefab": gh3_meta.PREFAB.format(dn), "ok": False, "problems": []}
    build = os.path.join(cfg["out"], "build", dn)
    os.makedirs(build, exist_ok=True)
    try:
        gpak = os.path.join(cfg["extract"], "DATA", "COMPRESSED", "ZONES", "global.pak.xen")
        res["gender"] = gh3_meta.gender(pak_name)
        ex = gh3gltf.Exporter(gh3gltf.find_pak(pak_name, cfg["extract"]),
                              rb3_skeleton(cfg["skeleton"], res["gender"]),
                              gpak, bind="gh3", skel_name=gh3_meta.SKELETON.get(dn), face_fit="eyes",
                              eye_weight=0.5, hand_fit=True, lip_damp=cfg["lip_damp"],
                              reweight=gh2d.reweight_for(res["prefab"], cfg["reweight"]),
                              hair=cfg["hair"], cloth=cloth_for(dn, cfg["cloth"]))
        res["hair"] = ex.hair
        res["cloth"] = ex.cloth
        res["reweight"] = ex.reweight
        glb = ex.export(os.path.join(build, res["prefab"] + ".glb"))
        with open(os.path.splitext(glb)[0] + ".report.txt", "w", encoding="utf-8") as f:
            f.write("\n".join(ex.log) + "\n")
        res["glb"] = glb
        res["glb_bytes"] = os.path.getsize(glb)
        res["export_notes"] = [s for s in ex.log if "WARNING" in s or "not known" in s or "no diffuse" in s
                               or "not a DXN" in s or "no mapped ancestor" in s]
        res["glb_meshes"] = sum(1 for s in ex.log if s.startswith("node "))
        if ex.head_shift is not None:
            d = np.asarray(ex.head_shift, float)
            res["head_shift"] = [round(float(x), 2) for x in d]
            res["head_drop"] = round(float(np.linalg.norm(d)), 2)
        fo = ex.face_offsets
        lips = {j: d for j, d in fo.items() if "lip" in j}
        lids = {j: d for j, d in fo.items() if "lid" in j}
        res["lip_off_max"] = round(max(lips.values()), 2) if lips else None
        res["lid_off_max"] = round(max(lids.values()), 2) if lids else None
        res["jaw_off"] = round(fo["bone_jaw.mesh"], 2) if "bone_jaw.mesh" in fo else None

        milo_out = os.path.join(build, res["prefab"] + ".milo_xbox")
        ok, log = gh2d.convert(cfg["gltfmilo"], glb, milo_out, build)
        with open(os.path.join(build, res["prefab"] + ".convert.log"), "w", encoding="utf-8") as f:
            f.write(log)
        lines = log.splitlines()
        res["gltfmilo_warnings"] = [s for s in lines if s.startswith(("[WARNING]", "[WARN]"))]
        res["gltfmilo_errors"] = [s for s in lines if s.startswith(("[ERROR]", "[FATAL]")) or "Exception" in s]
        import re
        for key in ("Meshes", "Textures", "Materials"):
            m = re.search(rf"{key} created: (\d+)", log)
            res[key.lower()] = int(m.group(1)) if m else None
        if not ok:
            res["problems"].append("glTFMilo: no output or no [SUCCESS] line")
            return res
        res["milo_bytes"] = os.path.getsize(milo_out)
        try:
            mc = gh2d.milo_contents(milo_out)
            res["milo"] = mc
            for cls, n in (("Mesh", res["meshes"]), ("Tex", res["textures"]), ("Mat", res["materials"])):
                if mc["counts"].get(cls, 0) != n:
                    res["problems"].append(f"milo.py reads {mc['counts'].get(cls, 0)} {cls}, the log says {n}")
            if mc["version"] != 28 or not mc["root"].startswith("Character " + res["prefab"]):
                res["problems"].append(f"milo is v{mc['version']} {mc['root']}")
        except Exception as e:  # report and carry on
            res["problems"].append(f"milo.py can't read it: {e}")
        if ex.hair_spec:
            # glTFMilo's CharHair gets RB3's long-hair physics, hookups and collides
            import hairphys
            with open(ex.hair_spec, encoding="utf-8") as f:
                spec = json.load(f)
            plog = []
            hairphys.patch(milo_out, spec, note=plog.append)
            res["hair_patch"] = plog
            res["hair_rest_overlaps"] = spec.get("rest_overlaps", [])
            res["milo_bytes"] = os.path.getsize(milo_out)
        gh2d.light_patch(ex, milo_out, res)
        if cfg.get("ao", True):
            gh2d.ao_bake(milo_out, glb, res)
        dst = os.path.join(cfg["out"], "game", *CUSTOM, "gen", res["prefab"] + ".milo_xbox")
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(milo_out, dst)
        res["lengths"] = gh2d.write_lengths(glb, res["prefab"], res["gender"], cfg["skeleton"], cfg["lengths"],
                                            cfg["out"])
        res["ok"] = True
        if cfg["sheet"]:
            res["rest_png"] = os.path.join(build, f"rest_{dn}.png")
            res["rest_bbox"] = gh2d.rest_render(glb, cfg["skeleton"], res["rest_png"])
    except Exception as e:  # one outfit failing doesn't stop the rest
        import traceback
        res["problems"].append(f"{type(e).__name__}: {e}")
        res["traceback"] = traceback.format_exc()
    finally:
        res["seconds"] = round(time.time() - t0, 1)
    return res


# ---- the whole run ------------------------------------------------------------------------------

def render_portrait(r, out, skel_path):
    """A portrait from the model (gh3_meta.RENDER_PORTRAIT): the glb from the front on RB3's
    rest skeleton, on a transparent background, written over the photo's."""
    from PIL import Image
    render = gh2d.gh2_render()
    js, binc = render.load_glb(r["glb"])
    tris = render.gather(js, binc, worlds=render.rest_worlds(js, skel_path))
    img = render.render(tris, "front", 520, ((-20.0, 20.0), (-2.0, 78.0)))
    rgba = np.dstack([img, np.where((img == 235).all(-1), 0, 255).astype(np.uint8)])
    pic = Image.fromarray(rgba, "RGBA").resize((256, 480), Image.LANCZOS)
    canvas = np.zeros((512, 256, 4), np.uint8)
    canvas[gh3_meta.PHOTO_TOP:] = np.asarray(pic)
    mine, dx = gh3_meta.portrait_from_rgba(canvas)
    game = os.path.join(out, "game")
    gh2d.gh2_meta.write(os.path.join(game, *CUSTOM, "gen", r["prefab"] + ".bmp_xbox"), mine)
    gh2d.gh2_meta.write(os.path.join(game, *DELUXE_IMAGES, r["prefab"] + "_keep.bmp_xbox"), dx)


def portraits_sheet(rows, game, out, path):
    """Every Deluxe portrait (the top level, as the list draws it) side by side, named."""
    from PIL import Image, ImageDraw, ImageFont
    try:
        font = ImageFont.truetype("arial.ttf", 13)
    except OSError:
        font = ImageFont.load_default()
    tiles = []
    for r in rows:
        src = os.path.join(game, *DELUXE_IMAGES, r["prefab"] + "_keep.bmp_xbox")
        png = os.path.join(out, "build", r["dir"], f"portrait_{r['dir']}.png")
        if os.path.isfile(src):
            os.makedirs(os.path.dirname(png), exist_ok=True)
            gh3_meta.preview(src, png)
            tiles.append((r, png))
    if not tiles:
        return None
    w, h, label, per_row = 192, 384, 18, 11
    rows_n = (len(tiles) + per_row - 1) // per_row
    sheet = Image.new("RGB", (per_row * w, rows_n * (h + label)), (60, 60, 60))
    draw = ImageDraw.Draw(sheet)
    for i, (r, png) in enumerate(tiles):
        x, y = (i % per_row) * w, (i // per_row) * (h + label)
        im = Image.open(png).convert("RGBA").resize((w, h))
        bg = Image.new("RGBA", im.size, (60, 60, 60, 255))
        sheet.paste(Image.alpha_composite(bg, im).convert("RGB"), (x, y + label))
        draw.text((x + 3, y + 2), r["name"], fill=(255, 255, 255), font=font)
    sheet.save(path)
    return path


def face_section(results):
    L = ["", "## Face fit and face joints", "",
         "The head joint is bound where RB3's eye offsets put the eye joints on GH3's eyeball "
         "centres, so the head sits that much lower/back on the neck in game (`head drop`). The "
         "lip, lid and jaw joints then sit at RB3's offsets from it: their distance from GH3's own "
         "bones is how far off the pivots the game turns them about are (`--lip-damp` halves "
         "the lips' share).", "",
         "| outfit | head drop (in) | shift x, y, z | jaw off | lips off (max) | lids off (max) |",
         "|---|---:|---|---:|---:|---:|"]
    for r in results:
        L.append(f"| {r['dir']} | {r.get('head_drop', '')} | {r.get('head_shift', '')} | "
                 f"{r.get('jaw_off', '')} | {r.get('lip_off_max', '')} | {r.get('lid_off_max', '')} |")
    return L


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("paks", nargs="*", help="paks from gh3_meta.ROSTER (any case); default all")
    ap.add_argument("--game", choices=sorted(gh3_meta.GAMES), default="gh3",
                    help="gh3 (default) or gha: Guitar Hero: Aerosmith's six new characters "
                         "(gh3_meta.GHA: prefab_gha_*, names_gha.txt, \"[GHA] Name\", its own GoD, "
                         "extract and work folders)")
    ap.add_argument("--work", help=f"default {DEFAULT_WORK} (gh3), gh3_meta.GHA's work (gha)")
    ap.add_argument("--out", help="default <work>/dropin")
    ap.add_argument("--god", help="default the game's GoD")
    ap.add_argument("--extract", help="default the game's extract folder")
    ap.add_argument("--no-extract", action="store_true", help="use what's in --extract")
    ap.add_argument("--skeleton", default=gh3gltf.DEFAULT_SKELETON, help="RB3's skeleton.milo_xbox")
    ap.add_argument("--gltfmilo", default=gh2d.DEFAULT_GLTFMILO)
    ap.add_argument("--validator", default=gh2d.DEFAULT_VALIDATOR)
    ap.add_argument("--lip-damp", type=float, default=0.5, help="gh3gltf.py's --lip-damp")
    ap.add_argument("--no-sheet", action="store_true", help="skip the RB3-rest renders and contact sheet")
    ap.add_argument("--reweight", default="auto",
                    help="auto (hair onto the head, Grim Ripper's wings onto spine3; tools/gh2/reweight.AUTO), "
                         "none, or a reweight.py preset/rules file")
    ap.add_argument("--lengths", choices=("full", "partial", "none"), default="full",
                    help="write tools/gh2/lengths.py's <prefab>.lengths sidecar (band3 poses the character on "
                         "its own bone lengths): the full or partial joint set, or none")
    ap.add_argument("--hair", choices=("rigid", "physics"), default="physics",
                    help="physics (default): GH3's hanging hair simulated (gh3gltf.py --hair physics: "
                         "strands re-rooted below the crown as RB3's hang, then tools/gh2/hairphys.py's "
                         "patch: RB3's long-hair physics and collides fitted to the body); outfits without "
                         "hanging hair chains stay rigid. rigid: every hair bone folded into the head")
    ap.add_argument("--cloth", choices=("auto", "rigid", "physics"), default="auto",
                    help="auto (default): accessory chains on the body (Grim Ripper's wings) simulated for "
                         "gh3gltf.CLOTH_DEFAULT's outfits, rigid for the rest; rigid: all folded (the build "
                         "before); physics: every outfit that has such chains (gh3gltf.py --cloth)")
    ap.add_argument("--no-ao", action="store_true", help="leave glTFMilo's white vertex colours (tools/gh2/ao.py)")
    ap.add_argument("--jobs", type=int, default=4)
    a = ap.parse_args()
    g = gh3_meta.use(a.game)
    a.work = a.work or g["work"]
    a.god = a.god or g["god"] or gh3_extract.DEFAULT_GOD
    a.extract = a.extract or g["extract"]
    out = os.path.abspath(a.out or os.path.join(a.work, "dropin"))
    roster = {p.lower(): p for p in gh3_meta.ROSTER}
    bad = [p for p in a.paks if p.lower() not in roster]
    if bad:
        sys.exit(f"not in gh3_meta.ROSTER: {bad}")
    paks = [roster[p.lower()] for p in a.paks] or list(gh3_meta.ROSTER)
    if not os.path.isfile(a.gltfmilo):
        sys.exit(f"glTFMilo not found: {a.gltfmilo}")
    game = os.path.join(out, "game")
    if not a.paks and os.path.isdir(game):
        shutil.rmtree(game)

    if not a.no_extract:
        pats = gh3_extract.patterns()
        if g["paks"] is not None:   # the game's own character paks, then the QB and zone paks
            pats = [f"data/compressed/pak/{p}.pak.xen" for p in g["paks"]] + \
                   [p for p in pats if not p.startswith("data/compressed/pak/") or "/qb" in p or "/dbg" in p]
        gh3_extract.extract(a.god, a.extract, pats)
    rows = gh3_meta.table(a.extract, paks)
    gh3_meta.write_game(rows, game, a.extract)
    if not a.paks:
        gh2d.gh2_meta.write(os.path.join(out, f"{a.game}_meta.json"),
                            json.dumps(rows, indent=1, ensure_ascii=False).encode("utf-8"))

    cfg = {"game": a.game, "out": out, "extract": a.extract, "skeleton": a.skeleton, "gltfmilo": a.gltfmilo,
           "sheet": not a.no_sheet, "lip_damp": a.lip_damp, "reweight": a.reweight,
           "lengths": a.lengths, "hair": a.hair, "cloth": a.cloth, "ao": not a.no_ao}
    results = {}
    with concurrent.futures.ProcessPoolExecutor(max_workers=max(1, a.jobs)) as pool:
        futs = {pool.submit(build_outfit, p, cfg): p for p in paks}
        for f in concurrent.futures.as_completed(futs):
            r = f.result()
            results[r["pak"]] = r
            state = "ok" if r["ok"] and not r["problems"] else "PROBLEM " + "; ".join(r["problems"])
            print(f"{r['dir']:<12} {gh2d.mb(r.get('milo_bytes', 0)):>5} MB  "
                  f"{len(r.get('gltfmilo_warnings', []))} glTFMilo warnings  {r['seconds']:>5} s  {state}",
                  flush=True)
    results = [results[p] for p in paks]
    for r in results:
        if r["dir"] in gh3_meta.RENDER_PORTRAIT and r["ok"]:
            render_portrait(r, out, a.skeleton)
            print(f"{r['dir']:<12} portrait rendered from the model (its photo is someone else's, or it "
                  f"has none)")
    val = gh2d.validate(a.validator, [r["glb"] for r in results if r.get("glb")])
    total = gh2d.report(results, val, rows, out, title=f"{gh3_meta.TAG} drop-in build")
    with open(os.path.join(out, "report.md"), "a", encoding="utf-8") as f:
        f.write("\n".join(face_section(results)) + "\n")
    if not a.no_sheet:
        sheet = gh2d.contact_sheet(results, {r["dir"]: r["name"] for r in rows},
                                   os.path.join(a.work, "dropin_contact_sheet.png"))
        print("contact sheet:", sheet)
    print("portraits:", portraits_sheet(rows, game, out, os.path.join(a.work, "dropin_portraits.png")))
    with open(os.path.join(out, "results.json"), "w", encoding="utf-8") as f:
        json.dump(results, f, indent=1, default=str)
    failed = [r["dir"] for r in results if not r["ok"] or r["problems"]]
    print(f"milos {gh2d.mb(total)} MB; game folder {gh2d.mb(gh2d.dir_bytes(game))} MB at {game}")
    print("report:", os.path.join(out, "report.md"))
    print("problems:", failed or "none")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

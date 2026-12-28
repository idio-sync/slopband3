"""Build Guitar Hero World Tour talents as a band3 drop-in game folder.

usage: python -I dropin.py [talent ...] [--work DIR] [--out DIR] [--no-extract] [--jobs N]
                           [--no-sheet] [--no-ao] [--lengths full|partial|none]
                           [--brows outer3|outer2] [--gltfmilo EXE] [--validator validate.js]

The GHWT twin of tools/gh3/dropin.py (tools/gh2/dropin.py's conversion, checks, report and
sheets). Per talent (default: Ozzy only for now; `all` = ghwt_meta.ROSTER): ghwtgltf.py's export
with its defaults (gh bind, face fit to the eyes, eye weight 0.5, hand fit, lip damp 0.5),
reweight.py's "hair" rule (hair meshes rigid on the head), hair and cloth rigid, to
prefab_ghwt_<talent>.glb; glTFMilo (the main checkout's out/thirdparty/gltfmilo) to the milo
(a conversion counts only with the milo and a final [SUCCESS] line); matlight.py's lighting;
ao.py's ambient occlusion; the .lengths sidecar (its own bone lengths, floor and drum seat
checks); a portrait rendered from the model; a head-hidden BandCharDesc; names_ghwt.txt.

<out>/game/ is laid out as band3's game folder (char/main/custom/characters/gen/..., Deluxe's
char/prefab/images/gen/..._keep.bmp_xbox). <out>/build/<talent>/ holds the glb, logs and renders;
<out>/report.md the static checks. Everything it writes comes from the disc: not for the repo.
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
TOOLS = os.path.dirname(HERE)
GH2 = os.path.join(TOOLS, "gh2")


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


gh2d = _load("gh2_dropin", os.path.join(GH2, "dropin.py"))
sys.path.insert(0, HERE)
import games  # noqa: E402
import ghwt_meta  # noqa: E402
import ghwtgltf  # noqa: E402


def main_checkout():
    """The main checkout (a worktree lives in <main>/.claude/worktrees/<name>): glTFMilo and the
    glTF validator are built into its out/ only."""
    repo = os.path.dirname(TOOLS)
    parts = os.path.normpath(repo).split(os.sep)
    if ".claude" in parts and "worktrees" in parts:
        return os.sep.join(parts[:parts.index(".claude")])
    return repo


MAIN = main_checkout()
DEFAULT_GLTFMILO = os.path.join(MAIN, "out", "thirdparty", "gltfmilo", "release", "MiloGLTFUtils.exe")
DEFAULT_VALIDATOR = os.path.join(MAIN, "out", "gltfval", "validate.js")
PORTRAIT_TOP = 96
CUSTOM = gh2d.CUSTOM
DELUXE_IMAGES = gh2d.DELUXE_IMAGES


# --hair/--cloth auto: the talents whose chains simulate (GHWT_FORMAT_NOTES.md, "Hair and cloth
# physics"); everyone else stays rigid
HAIR_AUTO = {"ozzy", "hayleywilliams", "tednugent"}
CLOTH_AUTO = {"tednugent"}
# ghwtgltf --leg-smooth passes per talent (--leg-smooth -1, the default, uses this)
LEG_SMOOTH = {"billy": 2, "ozzy": 7, "travisbarker": 12, "zakkwylde": 7}
# ghwtgltf's --panels / --panel-field / --crotch / simulated chains per talent (--panels auto,
# the default; GHWT_FORMAT_NOTES.md, "Per-thigh cloth"): talent -> ghwtgltf.Exporter keywords.
# Talents not listed keep milestone 4's (smooth, LEG_SMOOTH). Chosen 2026-11-24 with
# tools/ghcheck/legcloth.py over guitar, seated drum and walk/kick clips (the notes have the
# table): per-thigh strands (sim, hybrid) scored as the rigid build or worse for both; Ozzy's
# coat keeps the smoothed GHWT blend (the RB3 coat field let his thighs through the coat when
# seated) and gets the crotch; Zakk's kilt is weighted as RB3's kilt.
PANELS = {
    "ozzy": {"panels": "smooth", "leg_smooth": 7, "crotch": {}},
    "zakkwylde": {"panels": "thigh", "leg_smooth": 0,
                  "panel_field": {"W": 4.5, "p_front": 0.2, "p_back": 0.6, "knee": 0.0}},
}


def physics_for(talent, what, mode, game="ghwt"):
    if mode == "auto":
        g = games.GAMES.get(game)
        if g:
            if what == "hair":
                return "physics" if talent in g.hair_auto else "rigid"
            return "rigid"
        return "physics" if talent in (HAIR_AUTO if what == "hair" else CLOTH_AUTO) else "rigid"
    return mode


def panels_for(talent, cfg):
    """ghwtgltf keywords for the talent's coat/kilt panels: PANELS[talent] (--panels auto), or
    the command line's --panels/--panel-field/--crotch/--cloth-bones/--cloth-physics."""
    if cfg["panels"] == "auto":
        g = games.GAMES.get(cfg.get("game", "ghwt"))
        if g:
            return dict(g.panels.get(talent, g.panels_default))
        return dict(PANELS.get(talent, {}))
    out = {"panels": cfg["panels"]}
    for k in ("panel_field", "crotch", "cloth_bones", "cloth_physics"):
        if cfg.get(k) is not None:
            out[k] = cfg[k]
    return out


def build_talent(talent, cfg):
    t0 = time.time()
    r0 = ghwt_meta.row(talent, cfg["game"])
    res = dict(r0, ok=False, problems=[])
    build = os.path.join(cfg["out"], "build", r0["dir"])
    os.makedirs(build, exist_ok=True)
    try:
        glb = os.path.join(build, r0["prefab"] + ".glb")
        if r0.get("story"):
            import carbuild
            ex = carbuild.export(r0["preset"], glb, cfg["extract"], cfg["skeleton"],
                                 face=ghwt_meta.STORY_FACE.get(talent, "nomouth"), reweight="hair",
                                 lip_damp=cfg["lip_damp"], brows=cfg["brows"],
                                 hair=("physics" if talent in ghwt_meta.STORY_HAIR else "rigid")
                                 if cfg["hair"] == "auto" else cfg["hair"])
        else:
            pk = panels_for(talent, cfg)
            ex = ghwtgltf.export(talent, glb, cfg["extract"], "gh3", cfg["skeleton"], r0["gender"],
                                 names_path=r0.get("names_cache"), skel_name=r0.get("skeleton"),
                                 reweight="hair", lip_damp=cfg["lip_damp"], brows=cfg["brows"],
                                 coat_pelvis=cfg["coat_pelvis"],
                                 hair=physics_for(talent, "hair", cfg["hair"], cfg["game"]),
                                 cloth=physics_for(talent, "cloth", cfg["cloth"], cfg["game"]),
                                 leg_smooth=(cfg["leg_smooth"] if cfg["leg_smooth"] >= 0
                                             else pk.pop("leg_smooth", LEG_SMOOTH.get(talent, 0))),
                                 **{k: v for k, v in pk.items() if k != "leg_smooth"})
        res["hair"], res["cloth"] = ex.hair, ex.cloth
        res["glb"] = glb
        res["glb_bytes"] = os.path.getsize(glb)
        res["export_notes"] = [s for s in ex.log if "not known" in s or "no diffuse" in s or "not a DXN" in s
                               or "no mapped ancestor" in s]
        res["glb_meshes"] = sum(1 for s in ex.log if s.startswith("node "))
        if ex.head_shift is not None:
            d = np.asarray(ex.head_shift, float)
            res["head_shift"] = [round(float(x), 2) for x in d]
            res["head_drop"] = round(float(np.linalg.norm(d)), 2)
        fo = ex.face_offsets
        lips = [d for j, d in fo.items() if "lip" in j]
        lids = [d for j, d in fo.items() if "lid" in j]
        res["lip_off_max"] = round(max(lips), 2) if lips else None
        res["lid_off_max"] = round(max(lids), 2) if lids else None
        res["jaw_off"] = round(fo["bone_jaw.mesh"], 2) if "bone_jaw.mesh" in fo else None

        milo_out = os.path.join(build, r0["prefab"] + ".milo_xbox")
        ok, log = gh2d.convert(cfg["gltfmilo"], glb, milo_out, build)
        with open(os.path.join(build, r0["prefab"] + ".convert.log"), "w", encoding="utf-8") as f:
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
            if mc["version"] != 28 or not mc["root"].startswith("Character " + r0["prefab"]):
                res["problems"].append(f"milo is v{mc['version']} {mc['root']}")
        except Exception as e:  # noqa: BLE001
            res["problems"].append(f"milo.py can't read it: {e}")
        if ex.hair_spec:
            # glTFMilo's CharHair gets RB3's physics, hookups and the collides fitted to the body
            import hairphys
            with open(ex.hair_spec, encoding="utf-8") as f:
                spec = json.load(f)
            plog = []
            hairphys.patch(milo_out, spec, note=plog.append)
            res["hair_patch"] = plog
            res["milo_bytes"] = os.path.getsize(milo_out)
        gh2d.light_patch(ex, milo_out, res)
        if cfg["ao"]:
            gh2d.ao_bake(milo_out, glb, res)
        dst = os.path.join(cfg["out"], "game", *CUSTOM, "gen", r0["prefab"] + ".milo_xbox")
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(milo_out, dst)
        res["lengths"] = gh2d.write_lengths(glb, r0["prefab"], r0["gender"], cfg["skeleton"], cfg["lengths"],
                                            cfg["out"])
        res["ok"] = True
        if cfg["sheet"]:
            res["rest_png"] = os.path.join(build, f"rest_{r0['dir']}.png")
            res["rest_bbox"] = gh2d.rest_render(glb, cfg["skeleton"], res["rest_png"])
    except Exception as e:  # noqa: BLE001 - one talent failing doesn't stop the rest
        import traceback
        res["problems"].append(f"{type(e).__name__}: {e}")
        res["traceback"] = traceback.format_exc()
    finally:
        res["seconds"] = round(time.time() - t0, 1)
    return res


def render_portrait(r, out, skel_path):
    """The glb from the front on RB3's rest skeleton, head and shoulders, transparent behind."""
    from PIL import Image
    render = gh2d.gh2_render()
    js, binc = render.load_glb(r["glb"])
    tris = render.gather(js, binc, worlds=render.rest_worlds(js, skel_path))
    img = render.render(tris, "front", 520, ((-20.0, 20.0), (-2.0, 78.0)))
    rgba = np.dstack([img, np.where((img == 235).all(-1), 0, 255).astype(np.uint8)])
    pic = Image.fromarray(rgba, "RGBA").resize((256, 480), Image.LANCZOS)
    canvas = np.zeros((512, 256, 4), np.uint8)
    # the top of the head at about row 130: Deluxe's Characters list shows roughly rows 140-450
    # of the 512 and draws above its frame, so at gh3_meta's 32 rows the head stood out over the
    # frame's top edge (seen in game, 2026-11-23)
    canvas[PORTRAIT_TOP:] = np.asarray(pic)[:512 - PORTRAIT_TOP]
    ghwt_meta.write_portrait(r, os.path.join(out, "game"), canvas)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("talents", nargs="*", help="talents (ghwt_meta.ROSTER / games.py), `all`; default the first")
    ap.add_argument("--game", choices=("ghwt",) + tuple(games.GAMES), default="ghwt",
                    help="ghwt (World Tour), ghm (Metallica), ghvh (Van Halen), gh5 (Guitar Hero 5), "
                         "ghwor (Warriors of Rock), bh (Band Hero); games.py")
    ap.add_argument("--work", help="default the game's work folder (rb-imports\\<game>-work)")
    ap.add_argument("--out", help="default <work>/dropin")
    ap.add_argument("--extract", help="default rb-imports\\extract\\x_<game>")
    ap.add_argument("--no-extract", action="store_true", help="use what's in --extract")
    ap.add_argument("--skeleton", default=ghwtgltf.DEFAULT_SKELETON, help="RB3's skeleton.milo_xbox")
    ap.add_argument("--gltfmilo", default=DEFAULT_GLTFMILO)
    ap.add_argument("--validator", default=DEFAULT_VALIDATOR)
    ap.add_argument("--lip-damp", type=float, default=0.5)
    ap.add_argument("--brows", choices=sorted(ghwtgltf.BROWS), default=ghwtgltf.DEFAULT_BROWS)
    ap.add_argument("--coat-pelvis", type=float, default=ghwtgltf.DEFAULT_COAT_PELVIS,
                    help="ghwtgltf.py --coat-pelvis: share of the coat tails' thigh weight on the pelvis")
    ap.add_argument("--leg-smooth", type=int, default=-1,
                    help="ghwtgltf's leg weight smoothing passes round the coat/skirt panels (-1: per talent)")
    ap.add_argument("--panels", choices=("auto",) + ghwtgltf.PANEL_MODES, default="auto",
                    help="coat/kilt panels: auto = PANELS per talent; else ghwtgltf's mode for every talent built")
    ap.add_argument("--panel-field", type=json.loads, help="JSON: ghwtgltf.PANEL_FIELD overrides (not with auto)")
    ap.add_argument("--crotch", type=json.loads, help="JSON: ghwtgltf.CROTCH overrides, {} for its defaults (not with auto)")
    ap.add_argument("--cloth-bones", help="comma list of accessory `what`s to simulate (not with auto)")
    ap.add_argument("--cloth-physics", type=json.loads, help="JSON: per-thigh strand physics overrides (not with auto)")
    ap.add_argument("--hair", choices=("auto", "rigid", "physics"), default="auto")
    ap.add_argument("--cloth", choices=("auto", "rigid", "physics"), default="auto")
    ap.add_argument("--lengths", choices=("full", "partial", "none"), default="full")
    ap.add_argument("--no-ao", action="store_true")
    ap.add_argument("--no-sheet", action="store_true")
    ap.add_argument("--jobs", type=int, default=4)
    a = ap.parse_args()
    g = games.GAMES.get(a.game)
    a.work = a.work or (g.work if g else ghwt_meta.WORK)
    a.extract = a.extract or (g.extract_dir if g else ghwt_meta.EXTRACT)
    out = os.path.abspath(a.out or os.path.join(a.work, "dropin"))
    if g:
        roster = list(g.talents)
        groups = {"all": roster, "everyone": roster, "curated": list(g.curated or roster)}
    else:
        roster = ghwt_meta.ROSTER + ghwt_meta.STORY_ROSTER
        groups = {"all": ghwt_meta.ROSTER, "story": ghwt_meta.STORY_ROSTER, "everyone": roster}
    talents = []
    for t in [t.lower() for t in a.talents] or [roster[0]]:
        talents += groups.get(t, [t])
    if not os.path.isfile(a.gltfmilo):
        sys.exit(f"glTFMilo not found: {a.gltfmilo}")
    if not a.no_extract:
        sys.path.insert(0, HERE)
        if g:
            games.extract(g)
        else:
            import extract as wtextract  # tools/ghwt/extract.py (HERE is first on the path)
            wtextract.gh3extract.extract(wtextract.DEFAULT_GOD, a.extract, wtextract.PATTERNS)
    game = os.path.join(out, "game")
    rows = [ghwt_meta.row(t, a.game) for t in talents]
    for r in rows:
        ghwt_meta.write_desc(r, game)
    # every talent's name, whichever were built: the file replaces an installed names_<game>.txt,
    # and a one-talent rebuild must not leave the others showing their prefab names
    # (World Tour: the ten talents and the 18 story characters, all 28 in one names_ghwt.txt)
    if g:
        ghwt_meta.write_names([ghwt_meta.row(t, a.game) for t in roster], game, g.names_file)
    else:
        ghwt_meta.write_names([ghwt_meta.row(t) for t in roster], game)
    cfg = {"game": a.game, "out": out, "extract": a.extract, "skeleton": a.skeleton, "gltfmilo": a.gltfmilo,
           "sheet": not a.no_sheet, "lip_damp": a.lip_damp, "lengths": a.lengths, "ao": not a.no_ao,
           "brows": a.brows, "coat_pelvis": a.coat_pelvis, "hair": a.hair, "cloth": a.cloth,
           "leg_smooth": a.leg_smooth, "panels": a.panels, "panel_field": a.panel_field, "crotch": a.crotch,
           "cloth_bones": a.cloth_bones.split(",") if a.cloth_bones else None, "cloth_physics": a.cloth_physics}
    results = {}
    with concurrent.futures.ProcessPoolExecutor(max_workers=max(1, min(a.jobs, len(talents)))) as pool:
        futs = {pool.submit(build_talent, t, cfg): t for t in talents}
        for f in concurrent.futures.as_completed(futs):
            r = f.result()
            results[r["talent"]] = r
            state = "ok" if r["ok"] and not r["problems"] else "PROBLEM " + "; ".join(r["problems"])
            print(f"{r['dir']:<15} {gh2d.mb(r.get('milo_bytes', 0)):>5} MB  "
                  f"{len(r.get('gltfmilo_warnings', []))} glTFMilo warnings  {r['seconds']:>5} s  {state}",
                  flush=True)
            if r.get("traceback"):
                print(r["traceback"])
    results = [results[t] for t in talents]
    for r in results:
        if r["ok"]:
            render_portrait(r, out, a.skeleton)
    val = gh2d.validate(a.validator, [r["glb"] for r in results if r.get("glb")])
    gh2d.report(results, val, rows, out, title=f"{g.tag if g else 'GHWT'} drop-in build")
    with open(os.path.join(out, "results.json"), "w", encoding="utf-8") as f:
        json.dump(results, f, indent=1, default=str)
    failed = [r["dir"] for r in results if not r["ok"] or r["problems"]]
    print(f"game folder {gh2d.mb(gh2d.dir_bytes(game))} MB at {game}")
    print("report:", os.path.join(out, "report.md"))
    print("problems:", failed or "none")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

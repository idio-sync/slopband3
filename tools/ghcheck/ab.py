"""A/B of the bind for a few converted characters: the current bind, the retarget bind and the
current bind with targeted reweighting (tools/gh2/reweight.py), each converted with glTFMilo
into a scratch folder (never the drop-ins), checked with check.py, and drawn side by side.

usage: python -I tools/ghcheck/ab.py [prefab ...] [--out DIR] [--jobs N] [--no-check | --sheets]

Per character, <out>/<prefab>/<variant>/ holds the glb, the milo, glTFMilo's log and
ghcheck's results; <out>/<prefab>/ab_sheet.png has one row per variant: front and side of
the whole body at the game's rest (flagged triangles red), then the same close-ups in the
current bind's worst poses (its top regions, the camera fixed by the current bind's pose so
the rows line up), with each variant's scores. <out>/ab.md sums them up.
"""
import argparse
import concurrent.futures as cf
import json
import os
import shutil
import subprocess
import sys

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "tools", "gh3"))
sys.path.insert(0, os.path.join(ROOT, "tools", "gh2"))
sys.path.insert(0, HERE)

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_OUT = rb_imports.path(r"ab")
PY = sys.executable
# prefab: (game, source, reweight preset)
CHARACTERS = {
    "prefab_gh3_judy_1": ("gh3", "Judy_1", "sleeves"),
    "prefab_gh3_axel_1": ("gh3", "axel_1", "sleeves+hair"),
    "prefab_gh2_deathmetal1": ("gh2", "deathmetal1", "sleeves+hair"),
    "prefab_gh3_ripper_1": ("gh3", "Ripper_1", "wings"),
}
VARIANTS = ("current", "retarget", "reweight")
LABEL = {"current": "(a) current bind", "retarget": "(b) retarget bind", "reweight": "(c) current + reweight"}


def build(prefab, variant, out):
    """Export the variant's glb and convert it; returns the milo path."""
    import importlib.util
    import gh2gltf
    spec = importlib.util.spec_from_file_location("gh2_dropin", os.path.join(ROOT, "tools", "gh2", "dropin.py"))
    gh2d = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(gh2d)
    game, src, preset = CHARACTERS[prefab]
    d = os.path.join(out, prefab, variant)
    os.makedirs(d, exist_ok=True)
    glb = os.path.join(d, prefab + ".glb")
    log = []
    rw = preset if variant == "reweight" else None
    if game == "gh2":
        g = gh2d.gender(src)
        skel = gh2gltf.Skeleton(gh2gltf.DEFAULT_SKELETON, g)
        ex = gh2gltf.Exporter(gh2gltf.find_milo(src, gh2gltf.DEFAULT_EXTRACT), skel,
                              "retarget" if variant == "retarget" else "gh2", log=log, reweight=rw)
    else:
        import gh3_meta
        import gh3gltf
        g = gh3_meta.gender(src)
        skel = gh3gltf.Skeleton(gh3gltf.DEFAULT_SKELETON, g)
        gpak = os.path.join(gh3gltf.DEFAULT_EXTRACT, "DATA", "COMPRESSED", "ZONES", "global.pak.xen")
        ex = gh3gltf.Exporter(gh3gltf.find_pak(src, gh3gltf.DEFAULT_EXTRACT), skel, gpak,
                              bind="retarget" if variant == "retarget" else "gh3",
                              skel_name=gh3_meta.SKELETON.get(src.lower()), log=log, face_fit="eyes",
                              eye_weight=0.5, hand_fit=True, lip_damp=0.5, reweight=rw)
    ex.export(glb)
    with open(os.path.join(d, "export.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(log) + "\n")
    milo = os.path.join(d, prefab + ".milo_xbox")
    work = os.path.join(d, "gltfmilo")
    os.makedirs(work, exist_ok=True)
    ok, text = gh2d.convert(gh2d.DEFAULT_GLTFMILO, glb, milo, work)
    with open(os.path.join(d, "gltfmilo.log"), "w", encoding="utf-8") as f:
        f.write(text)
    shutil.rmtree(work, ignore_errors=True)
    if not ok:
        raise RuntimeError(f"{prefab} {variant}: glTFMilo failed (see gltfmilo.log)")
    return milo, g


def check(prefab, variant, out, gender):
    d = os.path.join(out, prefab, variant)
    milo = os.path.join(d, prefab + ".milo_xbox")
    subprocess.run([PY, "-I", os.path.join(HERE, "check.py"), prefab, "--milo", milo, "--gender", gender,
                    "--out", os.path.join(d, "ghcheck"), "--write-poses", "0"], check=True,
                   capture_output=True, text=True)
    with open(os.path.join(d, "ghcheck", prefab, "result.json"), encoding="utf-8") as f:
        return json.load(f)


def sheet(prefab, out, results, gender):
    import character
    import metrics
    import importlib.util
    import poses as poses_mod
    import rig as rig_mod
    # ghcheck's render.py by path: rb3clip puts tools/gh2 (its own render.py) first on the path
    spec = importlib.util.spec_from_file_location("ghcheck_render", os.path.join(HERE, "render.py"))
    render = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(render)
    rig = rig_mod.Rig()
    pl = poses_mod.all_poses(gender, rig, poses_mod.ClipCache())
    chars = {v: character.Character(os.path.join(out, prefab, v, prefab + ".milo_xbox"), prefab=prefab)
             for v in VARIANTS}
    for ch in chars.values():
        ch.gender = gender
    rests = {v: [metrics.MeshRest(m) for m in ch.meshes] for v, ch in chars.items()}
    rest_w = rig.worlds(rig.game_rest(gender))
    # the current bind's top regions: one per body part, at most four
    picks, seen = [], set()
    for reg in results["current"]["regions"]:
        if reg["category"] in seen:
            continue
        seen.add(reg["category"])
        picks.append(reg)
        if len(picks) == 4:
            break
    cams = []
    ref = chars["current"]
    for reg in picks:
        pose = pl[reg["worst_pose"]["index"]]
        worlds, masks = render.flag_masks_for(ref, rig, pose, rests["current"])
        mi = next(i for i, m in enumerate(ref.meshes) if m.name == reg["mesh"])
        m, r = ref.meshes[mi], rests["current"][mi]
        p, _ = m.skin(worlds)
        sel = masks[mi]
        pts = p[r.f[sel]].reshape(-1, 3) if sel.any() else p
        cen = pts.mean(0)
        ext = float(np.percentile(np.linalg.norm(pts - cen, axis=1), 90))
        dist = max(10.0, 3.2 * ext)
        d = render.forward_axis(rest_w, "bone_spine3.mesh", (0.35, 1, 0.25)) @ worlds["bone_spine3.mesh"][:3, :3]
        cams.append((pose, render.look_at(cen + d / np.linalg.norm(d) * dist, cen), (cen, max(8.0, 2.2 * ext)),
                     f"{reg['category']}: {reg['mesh'].replace('gltf_', '')} {'/'.join(reg['bones'][:2])}\n"
                     f"{pose[1]} f{pose[2]}"))
    size = 360
    rows = []
    for v in VARIANTS:
        ch = chars[v]
        s = results[v]["score"]
        cells = []
        worlds, masks = render.flag_masks_for(ch, rig, pl[0], rests[v])
        for name, eye in (("front", (0, 150, 38)), ("side", (150, 0, 38))):
            cam = render.look_at(np.array(eye, float), np.array([0, 0, 36.0]))
            cells.append(render.render(render.pose_items(ch, worlds, masks), cam, size,
                                       title=f"{LABEL[v]}: game rest, {name}"))
        for pose, cam, focus, label in cams:
            worlds, masks = render.flag_masks_for(ch, rig, pose, rests[v])
            cells.append(render.render(render.pose_items(ch, worlds, masks, focus=focus), cam, size,
                                       title=label.split("\n")[0]))
        row = np.concatenate([np.concatenate([c, np.full((size, 3, 3), 255, np.uint8)], 1) for c in cells], 1)
        bar = Image.new("RGB", (row.shape[1], 22), (30, 30, 30))
        bp = s.get("by_part", {})
        ImageDraw.Draw(bar).text(
            (6, 5), f"{LABEL[v]}   score {s['score']:.0f}   rest flagged {s['rest_flagged_area']:.0f} in2   "
                    + "   ".join(f"{k} {bp.get(k, 0):.0f}" for k in ("shoulders", "torso", "arms", "legs", "face", "hands")),
            fill=(255, 220, 0))
        rows.append(np.concatenate([np.asarray(bar), row], 0))
    head = Image.new("RGB", (rows[0].shape[1], 40), (0, 0, 0))
    dr = ImageDraw.Draw(head)
    dr.text((6, 4), f"{prefab}: close-ups in the current bind's worst poses (left to right): "
                    + "; ".join(c[3].replace("\n", " ") for c in cams), fill=(255, 255, 255))
    dr.text((6, 22), "flagged triangles red (stretch, compress, area, flip, drift, poke); same pose and camera per column",
            fill=(200, 200, 200))
    img = np.concatenate([np.asarray(head)] + rows, 0)
    path = os.path.join(out, prefab, "ab_sheet.png")
    Image.fromarray(img).save(path)
    return path


def one(prefab, out, do_check):
    res, gender = {}, None
    for v in VARIANTS:
        _, gender = build(prefab, v, out)
    if do_check:
        with cf.ThreadPoolExecutor(3) as ex:
            futs = {v: ex.submit(check, prefab, v, out, gender) for v in VARIANTS}
            res = {v: f.result() for v, f in futs.items()}
    return prefab, gender, res


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("prefab", nargs="*")
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--no-check", action="store_true")
    ap.add_argument("--sheets", action="store_true", help="only redraw the sheets from the results there")
    a = ap.parse_args()
    todo = a.prefab or list(CHARACTERS)
    allres = {}
    if a.sheets:
        for prefab in todo:
            res = {}
            for v in VARIANTS:
                with open(os.path.join(a.out, prefab, v, "ghcheck", prefab, "result.json"), encoding="utf-8") as f:
                    res[v] = json.load(f)
            allres[prefab] = (res["current"]["gender"], res)
    else:
        with cf.ProcessPoolExecutor(a.jobs) as ex:
            for prefab, gender, res in ex.map(one, todo, [a.out] * len(todo), [not a.no_check] * len(todo)):
                allres[prefab] = (gender, res)
                print(prefab, {v: round(r["score"]["score"]) for v, r in res.items()}, flush=True)
    if a.no_check:
        return
    L = ["# Bind A/B", "", "| character | variant | score | rest in2 | shoulders | torso | arms | legs | face | hands |",
         "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|"]
    for prefab, (gender, res) in allres.items():
        path = sheet(prefab, a.out, res, gender)
        print(path, flush=True)
        for v in VARIANTS:
            s = res[v]["score"]
            bp = s.get("by_part", {})
            L.append(f"| {prefab} | {LABEL[v]} | {s['score']:.0f} | {s['rest_flagged_area']:.0f} | "
                     + " | ".join(f"{bp.get(k, 0):.0f}" for k in ("shoulders", "torso", "arms", "legs", "face", "hands"))
                     + " |")
    with open(os.path.join(a.out, "ab.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")


if __name__ == "__main__":
    main()

"""Build the Guitar Hero II characters' drop-in game folder from the GoD in one run.

usage: python -I dropin.py [outfit dir ...] [--work DIR] [--out DIR] [--no-extract] [--jobs N]
                           [--no-sheet] [--reweight auto|none|PRESET] [--gltfmilo EXE]
                           [--validator validate.js]

Per outfit (default: all 19): gh2gltf.py's gh2-bind export (with reweight.py's "auto" weights:
hair rigid on the head; --hair physics, the default: GH2's own CharHair strands kept) to
prefab_gh2_<dir>.glb, then
glTFMilo (MiloGLTFUtils.exe --type character --platform xbox --ignore_tex_size_limits
--report true, run in the outfit's own scratch folder) to prefab_gh2_<dir>.milo_xbox. A
conversion counts only if the milo exists and the log ends in [SUCCESS] (glTFMilo exits 0 on
errors). hairphys.py's patch makes glTFMilo's CharHair one RB3 CharHair per GH2 object (with
GH2's physics, hookups and RB3's collides). matlight.py then writes the Mats' specular, rim and hair sheen from the exporter's
<prefab>.light.json and ao.py bakes the ambient occlusion into the vertex colours (--no-ao:
glTFMilo's white). Then gh2_meta.py's portraits, head-hidden BandCharDescs and names_gh2.txt.

<out>/game/ is laid out as it goes into band3's game folder:
  char/main/custom/characters/gen/prefab_gh2_<dir>.milo_xbox   the scene (glTFMilo)
  char/main/custom/characters/gen/prefab_gh2_<dir>.bmp_xbox    portrait (band3)
  char/main/custom/characters/gen/prefab_gh2_<dir>             BandCharDesc, head hidden
  char/main/custom/characters/gen/prefab_gh2_<dir>.lengths     its own bone lengths (lengths.py,
                                                               --lengths full|partial|none; its
                                                               pelvis height stood on the floor by
                                                               tools/ghcheck/ownlen.py's floor; a
                                                               drum_seat from its pedals), then
                                                               the eye-bases' offsets (--eye-pivot:
                                                               the lids turn about GH2's own pivot)
  char/main/custom/characters/names_gh2.txt                   names shown
  char/prefab/images/gen/prefab_gh2_<dir>_keep.bmp_xbox        portrait (Rock Band 3 Deluxe)
<out>/build/<dir>/ holds the glb, its PNGs and report, glTFMilo's log and the RB3-rest render;
<out>/report.md the static checks (glTFMilo warnings and counts, milo size and what's in it,
the glTF validator, the milo re-read with milo.py, the pose's extent on RB3's rest skeleton);
<work>/dropin_contact_sheet.png every outfit on RB3's rest skeleton, front and side.

A full run (no outfit named) empties <out>/game first. Nothing here is copied anywhere else.
Everything it writes comes from the disc: none of it belongs in the repo.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from collections import Counter

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import extract as gh2_extract  # noqa: E402
import gh2_meta  # noqa: E402
import gh2gltf  # noqa: E402
import milo  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_WORK = rb_imports.path(r"gh2-work")
DEFAULT_GLTFMILO = os.path.join(REPO, "out", "thirdparty", "gltfmilo", "release", "MiloGLTFUtils.exe")
DEFAULT_VALIDATOR = os.path.join(REPO, "out", "gltfval", "validate.js")
CUSTOM = ("char", "main", "custom", "characters")
DELUXE_IMAGES = ("char", "prefab", "images", "gen")
BIG_MILO = 8 * 1024 * 1024
TILE = 360
# Fixed render window (Milo units, ~inches) so every tile has the same scale: RB3's rest
# skeleton stands ~73 tall with the hands ~22 out from the middle; Grim's wings reach ~46.
FRONT_BOUNDS = ((-50.0, 50.0), (-4.0, 80.0))
SIDE_BOUNDS = ((-50.0, 50.0), (-4.0, 80.0))


# ---- one outfit (runs in a worker process) ----------------------------------------------------

_SKEL = {}


def skeleton(path, gender=None):
    """RB3's rest as the game gives a character of this gender (gh2gltf.Skeleton)."""
    if (path, gender) not in _SKEL:
        _SKEL[path, gender] = gh2gltf.Skeleton(path, gender)
    return _SKEL[path, gender]


def reweight_for(prefab, spec):
    """--reweight: "auto" (reweight.auto: hair onto the head; Grim Ripper's wings onto
    spine3), "none", or a reweight.py preset / rules file for every outfit."""
    if spec in (None, "", "none"):
        return None
    if spec == "auto":
        import reweight
        return reweight.auto(prefab)
    return spec


def write_lengths(glb, prefab, gender_, skel_path, how, out, extra=None, blink_scale=None):
    """lengths.py's sidecar for the outfit (--lengths full|partial), from the glb's bind, into
    <out>/game/.../gen/<prefab>.lengths; returns its path or None (--lengths none). extra:
    {joint: local translation} after the set's (the exporter's own_lengths: the eye pivots);
    blink_scale: its blink_scale line (the exporter's sidecar_blink_scale; None: none)."""
    if how in (None, "", "none"):
        return None
    import lengths
    skel = skeleton(skel_path, gender_)
    loc = lengths.local_translations(lengths.glb_worlds(glb), lengths.parent_fn(skel), lengths.SETS[how],
                                     skel.world)
    for j, t in (extra or {}).items():
        loc[j] = t
    dst = os.path.join(out, "game", *CUSTOM, "gen", prefab + lengths.EXT)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    lengths.write(dst, loc, f"{prefab}: {how} set, {gender_} rest", blink_scale=blink_scale)
    floor_pelvis(dst, prefab, gender_)
    drum_seat(dst, prefab, gender_)
    return dst


def _ownlen():
    import importlib.util
    spec = importlib.util.spec_from_file_location(
        "ghcheck_ownlen", os.path.join(os.path.dirname(HERE), "ghcheck", "ownlen.py"))
    ownlen = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ownlen)
    return ownlen


def drum_seat(sidecar, prefab, gender_):
    """tools/ghcheck/ownlen.py's pedals: if from RB3's seat (band3 keeps it on drums) the kick
    foot, which stays where the clips' FK leg puts it, lands off the pedal, the sidecar's
    drum_seat line (band3 moves the seated drummer that far forward and down). Needs RB3's clips;
    without them nothing is added."""
    try:
        r = _ownlen().pedals(sidecar, gender_, write=True)
    except Exception as e:  # noqa: BLE001 - optional step
        print(f"  {prefab}: pedal check skipped ({type(e).__name__}: {e})", flush=True)
        return None
    if r and r["seat"]:
        print(f"  {prefab}: RB3's FK kick toe - its own {r['offset']}; drum seat {r['seat'][0]:+.2f} in forward, "
              f"{r['seat'][1]:+.2f} in down", flush=True)
    return r


def floor_pelvis(sidecar, prefab, gender_):
    """tools/ghcheck/ownlen.py's floor: if RB3's standing clips would put the character's
    lowest vertex more than 1 in off the floor on the sidecar's pelvis height (Lou's hooves: 6 in
    under it), the bone_pelvis z that stands it on it. Needs RB3's clips (tools/ghcheck);
    without them the sidecar is left as it is, with a note."""
    milo_path = sidecar[:-len(".lengths")] + ".milo_xbox"
    try:
        import importlib.util
        spec = importlib.util.spec_from_file_location(
            "ghcheck_ownlen", os.path.join(os.path.dirname(HERE), "ghcheck", "ownlen.py"))
        ownlen = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(ownlen)
        r = ownlen.floor(sidecar, milo_path, prefab, gender_, write=True)
    except Exception as e:  # noqa: BLE001 - optional step
        print(f"  {prefab}: floor check skipped ({type(e).__name__}: {e})", flush=True)
        return None
    if r and r["new_z"] is not None:
        print(f"  {prefab}: standing {r['median']:+.2f} in off the floor; pelvis z {r['z']:.3f} -> "
              f"{r['new_z']:.3f}", flush=True)
    return r


def gender(dn):
    """gh2_meta's gender of a character dir (alterna1 -> alterna)."""
    return "female" if re.sub(r"\d+$", "", dn) in gh2_meta.FEMALE else "male"


def convert(exe, glb, out_milo, cwd, skeleton_path=None):
    """Run our pure-Python milo writer (when exe == 'python' or glTFMilo is absent) or glTFMilo."""
    if os.path.exists(out_milo):
        os.remove(out_milo)
    if exe == "python" or not exe or not os.path.isfile(exe):
        tools_root = os.path.dirname(HERE)
        if tools_root not in sys.path:
            sys.path.insert(0, tools_root)
        from content_import.gh.milo_writer import convert_glb_to_milo, load_rb3_bone_names
        skel = skeleton_path or gh2gltf.DEFAULT_SKELETON
        convert_glb_to_milo(glb, out_milo, load_rb3_bone_names(skel), ignore_tex_size_limits=True)
        return os.path.isfile(out_milo), f"[SUCCESS] Python milo_writer created {out_milo}\n"
    p = subprocess.run([exe, "--input_path", glb, "--output_path", out_milo, "--platform", "xbox",
                        "--type", "character", "--ignore_tex_size_limits", "--report", "true"],
                       cwd=cwd, capture_output=True, text=True, encoding="utf-8", errors="replace",
                       timeout=900)
    log = p.stdout + (("\n[stderr]\n" + p.stderr) if p.stderr.strip() else "")
    last = next((s for s in reversed(log.splitlines()) if s.strip()), "")
    return os.path.isfile(out_milo) and last.startswith("[SUCCESS]"), log


def light_patch(ex, milo_out, res):
    """matlight.patch with the exporter's <stem>.light.json: the Mats' specular colour and
    power, rim and hair sheen, environment cube (metal), which glTF can't carry to glTFMilo,
    and RB3's detail normal maps on skin and hair."""
    if not ex.light_spec:
        return
    import matlight
    with open(ex.light_spec, encoding="utf-8") as f:
        mats = json.load(f)
    plog = []
    matlight.patch(milo_out, mats, note=plog.append)
    res["light_patch"] = plog
    res["milo_bytes"] = os.path.getsize(milo_out)


def ao_bake(milo_out, glb, res):
    """ao.bake: the whole character's ambient occlusion in its meshes' vertex colours, as RB3's
    own carry it (the eyeballs left white), with the glb's alpha for the hair cards."""
    import ao
    alog = []
    res["ao"] = ao.bake(milo_out, glb, note=alog.append)
    res["ao_log"] = alog


def milo_contents(path):
    """What milo.py reads back: object counts per class, bytes per class, and texture bytes
    that are exact copies of another texture in the same milo (glTFMilo gives each material
    its own copy of a shared image)."""
    d = milo.MiloDir(path)
    counts, sizes, seen, dup = Counter(), Counter(), {}, []
    for t, n in d.entries:
        counts[t] += 1
        data = d.data[n]
        sizes[t] += len(data)
        if t == "Tex":
            stem = n.rsplit(".", 1)[0].encode("latin-1")  # its file name, "<stem>.png", is inside
            body = data[data.find(stem) + len(stem):] if stem in data else data
            key = hashlib.sha1(body[16:]).hexdigest()
            if key in seen and len(body) > 4096:
                dup.append((n, seen[key], len(data)))
            else:
                seen.setdefault(key, n)
    return {"version": d.version, "root": f"{d.dir_type} {d.dir_name}", "objects": len(d.entries),
            "counts": dict(counts), "bytes": dict(sizes), "dup_tex": dup}


def gh2_render():
    """tools/gh2/render.py by path: once gh2gltf.Skeleton has put tools/ghcheck on the path
    (for a gender's rest), `import render` can find ghcheck's own render.py."""
    if "gh2_render" not in sys.modules:
        import importlib.util
        spec = importlib.util.spec_from_file_location("gh2_render", os.path.join(HERE, "render.py"))
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        sys.modules["gh2_render"] = mod
    return sys.modules["gh2_render"]


def rest_render(glb, skel_path, png):
    """Front and side of the glb on RB3's rest skeleton (as the game poses it before any
    animation), at a fixed scale; returns the pose's bounding box."""
    import numpy as np
    from PIL import Image
    render = gh2_render()
    js, binc = render.load_glb(glb)
    tris = render.gather(js, binc, worlds=render.rest_worlds(js, skel_path))
    allp = np.concatenate([t[0] for t in tris])
    panels = []
    for view, bounds in (("front", FRONT_BOUNDS), ("side", SIDE_BOUNDS)):
        img = render.render(tris, view, TILE, bounds)
        cell = np.full((TILE, TILE, 3), 235, np.uint8)
        h, w = min(img.shape[0], TILE), min(img.shape[1], TILE)
        cell[:h, :w] = img[:h, :w]
        panels.append(cell)
    Image.fromarray(np.concatenate(panels, axis=1)).save(png)
    lo, hi = allp.min(0), allp.max(0)
    return {"min": [round(float(x), 1) for x in lo], "max": [round(float(x), 1) for x in hi]}


def build_outfit(dn, cfg):
    t0 = time.time()
    res = {"dir": dn, "prefab": gh2_meta.PREFAB.format(dn), "ok": False, "problems": []}
    build = os.path.join(cfg["out"], "build", dn)
    os.makedirs(build, exist_ok=True)
    try:
        res["gender"] = gender(dn)
        res["reweight"] = reweight_for(res["prefab"], cfg["reweight"])
        ex = gh2gltf.Exporter(gh2gltf.find_milo(dn, cfg["extract"]),
                              skeleton(cfg["skeleton"], res["gender"]), "gh2", reweight=res["reweight"],
                              hair=cfg.get("hair", "rigid"), eye_pivot=cfg.get("eye_pivot", "rb3"))
        ex.eye_back = cfg.get("eye_back")
        ex.blink_scale = cfg.get("blink_scale")
        glb = ex.export(os.path.join(build, res["prefab"] + ".glb"))
        res["hair"] = ex.hair
        res["strands"] = ex.strand_lines
        with open(os.path.splitext(glb)[0] + ".report.txt", "w", encoding="utf-8") as f:
            f.write("\n".join(ex.log) + "\n")
        res["glb"] = glb
        res["glb_bytes"] = os.path.getsize(glb)
        res["export_notes"] = [s for s in ex.log if "WARNING" in s or "missing" in s or "not found" in s
                               or "root dir transform" in s]
        res["glb_meshes"] = sum(1 for s in ex.log if s.startswith("node "))

        milo_out = os.path.join(build, res["prefab"] + ".milo_xbox")
        ok, log = convert(cfg["gltfmilo"], glb, milo_out, build)
        with open(os.path.join(build, res["prefab"] + ".convert.log"), "w", encoding="utf-8") as f:
            f.write(log)
        lines = log.splitlines()
        res["gltfmilo_warnings"] = [s for s in lines if s.startswith(("[WARNING]", "[WARN]"))]
        res["gltfmilo_errors"] = [s for s in lines if s.startswith(("[ERROR]", "[FATAL]")) or "Exception" in s]
        for key in ("Meshes", "Textures", "Materials"):
            m = re.search(rf"{key} created: (\d+)", log)
            res[key.lower()] = int(m.group(1)) if m else None
        if not ok:
            res["problems"].append("glTFMilo: no output or no [SUCCESS] line")
            return res
        res["milo_bytes"] = os.path.getsize(milo_out)
        try:
            mc = milo_contents(milo_out)
            res["milo"] = mc
            for cls, n in (("Mesh", res["meshes"]), ("Tex", res["textures"]), ("Mat", res["materials"])):
                if mc["counts"].get(cls, 0) != n:
                    res["problems"].append(f"milo.py reads {mc['counts'].get(cls, 0)} {cls}, the log says {n}")
            if mc["version"] != 28 or not mc["root"].startswith("Character " + res["prefab"]):
                res["problems"].append(f"milo is v{mc['version']} {mc['root']}")
        except Exception as e:  # report and carry on
            res["problems"].append(f"milo.py can't read it: {e}")
        if ex.hair_spec:
            # glTFMilo's CharHair becomes one RB3 CharHair per GH2 object, with GH2's physics,
            # hookups and RB3's collides fitted to the body
            import hairphys
            with open(ex.hair_spec, encoding="utf-8") as f:
                spec = json.load(f)
            plog = []
            hairphys.patch(milo_out, spec, note=plog.append)
            res["hair_patch"] = plog
            res["hair_rest_overlaps"] = spec.get("rest_overlaps", [])
            res["milo_bytes"] = os.path.getsize(milo_out)
        light_patch(ex, milo_out, res)
        if cfg.get("ao", True):
            ao_bake(milo_out, glb, res)
        dst = os.path.join(cfg["out"], "game", *CUSTOM, "gen", res["prefab"] + ".milo_xbox")
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(milo_out, dst)
        res["lengths"] = write_lengths(glb, res["prefab"], res["gender"], cfg["skeleton"], cfg["lengths"],
                                       cfg["out"], extra=ex.own_lengths, blink_scale=ex.sidecar_blink_scale)
        res["ok"] = True
        if cfg["sheet"]:
            res["rest_png"] = os.path.join(build, f"rest_{dn}.png")
            res["rest_bbox"] = rest_render(glb, cfg["skeleton"], res["rest_png"])
    except Exception as e:  # one outfit failing doesn't stop the rest
        import traceback
        res["problems"].append(f"{type(e).__name__}: {e}")
        res["traceback"] = traceback.format_exc()
    finally:
        res["seconds"] = round(time.time() - t0, 1)
    return res


# ---- the whole run ------------------------------------------------------------------------------

def validate(validator, glbs):
    """{glb: (errors, warnings, [messages])} from the Khronos validator (node)."""
    out = {}
    if not glbs:
        return out
    p = subprocess.run(["node", validator, *glbs], capture_output=True, text=True, timeout=1800,
                       cwd=os.path.dirname(validator))
    cur = None
    for line in p.stdout.splitlines():
        m = re.match(r"(.+\.glb) errors (\d+) warnings (\d+)", line)
        if m:
            cur = os.path.normcase(os.path.abspath(m.group(1)))
            out[cur] = [int(m.group(2)), int(m.group(3)), []]
        elif cur and line.strip():
            out[cur][2].append(line.strip())
    if p.returncode:
        print("validator:", p.stderr.strip()[-2000:])
    return out


def contact_sheet(results, names, path, per_row=4):
    from PIL import Image, ImageDraw, ImageFont
    done = [r for r in results if r.get("rest_png") and os.path.isfile(r["rest_png"])]
    if not done:
        return None
    try:  # PIL's built-in bitmap font has no Ü (Lars Ümlaüt)
        font = ImageFont.truetype("arial.ttf", 14)
    except OSError:
        font = ImageFont.load_default()
    label_h = 22
    rows = (len(done) + per_row - 1) // per_row
    sheet = Image.new("RGB", (per_row * 2 * TILE, rows * (TILE + label_h)), (255, 255, 255))
    draw = ImageDraw.Draw(sheet)
    for i, r in enumerate(done):
        x, y = (i % per_row) * 2 * TILE, (i // per_row) * (TILE + label_h)
        sheet.paste(Image.open(r["rest_png"]), (x, y + label_h))
        draw.text((x + 6, y + 5), f"{r['dir']}: {names.get(r['dir'], '')}  (front | side, RB3 rest)",
                  fill=(0, 0, 0), font=font)
        draw.line([(x, y), (x, y + TILE + label_h)], fill=(160, 160, 160))
    sheet.save(path)
    return path


def mb(n):
    return f"{n / 1048576:.1f}"


def why_big(r):
    mc = r.get("milo") or {}
    b = mc.get("bytes", {})
    parts = [f"Tex {mb(b.get('Tex', 0))} MB in {mc.get('counts', {}).get('Tex', 0)}",
             f"Mesh {mb(b.get('Mesh', 0))} MB"]
    dup = sum(n for _, _, n in mc.get("dup_tex", []))
    if dup:
        parts.append(f"{mb(dup)} MB of it copies of another material's texture "
                     f"({', '.join(f'{a} = {o}' for a, o, _ in mc['dup_tex'])})")
    return "; ".join(parts)


def report(results, val, rows, out, title="GH2 drop-in build"):
    names = {r["dir"]: r["name"] for r in rows}
    L = [f"# {title}", "",
         "| outfit | name | milo MB | glb MB | meshes | mats | texs | glTFMilo warnings | validator | "
         "RB3-rest bbox (min / max) | status |",
         "|---|---|---:|---:|---:|---:|---:|---|---|---|---|"]
    total = 0
    for r in results:
        v = val.get(os.path.normcase(os.path.abspath(r.get("glb", ""))))
        vs = f"{v[0]} err / {v[1]} warn" if v else "not run"
        if v and v[0]:
            r["problems"].append(f"glTF validator: {v[0]} errors")
        warn = "; ".join(w.replace("[WARNING] ", "") for w in r.get("gltfmilo_warnings", [])) or "none"
        bb = r.get("rest_bbox")
        bbs = f"{bb['min']} / {bb['max']}" if bb else ""
        status = "ok" if r["ok"] and not r["problems"] else "PROBLEM: " + "; ".join(r["problems"])
        total += r.get("milo_bytes", 0)
        L.append(f"| {r['dir']} | {names.get(r['dir'], '')} | {mb(r.get('milo_bytes', 0))} | "
                 f"{mb(r.get('glb_bytes', 0))} | {r.get('meshes')} | {r.get('materials')} | "
                 f"{r.get('textures')} | {warn} | {vs} | {bbs} | {status} |")
    L += ["", f"Milos total {mb(total)} MB."]
    big = [r for r in results if r.get("milo_bytes", 0) > BIG_MILO]
    if big:
        L += ["", f"## Over {mb(BIG_MILO)} MB", ""]
        L += [f"- {r['dir']}: {mb(r['milo_bytes'])} MB: {why_big(r)}" for r in big]
    L += ["", "## Per outfit", ""]
    for r in results:
        mc = r.get("milo") or {}
        L.append(f"### {r['dir']} ({r['seconds']} s)")
        L.append("")
        if mc:
            L.append(f"- milo.py: v{mc['version']} {mc['root']}, {mc['objects']} objects {mc['counts']}, "
                     f"bytes " + ", ".join(f"{k} {mb(v)} MB" for k, v in mc["bytes"].items()))
            if mc["dup_tex"]:
                L.append("- textures that copy another: " +
                         ", ".join(f"{a} = {o} ({mb(n)} MB)" for a, o, n in mc["dup_tex"]))
        for s in r.get("export_notes", []):
            L.append(f"- exporter: {s}")
        for s in r.get("strands", []):
            what = (f"rigid: {s['why']}" if s.get("why") else "one CharHair (they lead the same vertices)"
                    if s["kind"] == "merged" else f"simulated ({len(s.get('names', []))} joints)")
            L.append(f"- strand {s['object']} {s['tag']} ({s['kind']}): {what}")
        for s in r.get("hair_patch", []):
            if s.startswith("patched"):
                L.append(f"- {s}")
        for s in r.get("gltfmilo_errors", []):
            L.append(f"- glTFMilo: {s}")
        v = val.get(os.path.normcase(os.path.abspath(r.get("glb", ""))))
        if v and v[2]:
            L += [f"- validator: {s}" for s in v[2][:8]]
        if r.get("traceback"):
            L += ["", "```", r["traceback"].rstrip(), "```"]
        L.append("")
    long = [r for r in rows if len(r["name"]) > gh2_meta.NAME_FIT]
    if long:
        L += [f"## Names over {gh2_meta.NAME_FIT} characters", ""]
        L += [f"- {r['dir']}: {r['name']} ({len(r['name'])})" for r in long]
    with open(os.path.join(out, "report.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")
    return total


def dir_bytes(root):
    return sum(os.path.getsize(os.path.join(dp, f)) for dp, _, fs in os.walk(root) for f in fs)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("outfits", nargs="*")
    ap.add_argument("--work", default=DEFAULT_WORK)
    ap.add_argument("--out", help="default <work>/dropin")
    ap.add_argument("--god", default=gh2_extract.DEFAULT_GOD)
    ap.add_argument("--extract", default=gh2gltf.DEFAULT_EXTRACT)
    ap.add_argument("--meta-extract", default=gh2_meta.DEFAULT_EXTRACT)
    ap.add_argument("--no-extract", action="store_true", help="use what's in --extract/--meta-extract")
    ap.add_argument("--skeleton", default=gh2gltf.DEFAULT_SKELETON)
    ap.add_argument("--gltfmilo", default=DEFAULT_GLTFMILO)
    ap.add_argument("--validator", default=DEFAULT_VALIDATOR)
    ap.add_argument("--no-sheet", action="store_true", help="skip the RB3-rest renders and contact sheet")
    ap.add_argument("--reweight", default="auto",
                    help="auto (hair onto the head; reweight.AUTO), none, or a reweight.py preset/rules file")
    ap.add_argument("--lengths", choices=("full", "partial", "none"), default="full",
                    help="write lengths.py's <prefab>.lengths sidecar (band3 poses the character on its own "
                         "bone lengths): the full or partial joint set, or none")
    ap.add_argument("--no-ao", action="store_true", help="leave glTFMilo's white vertex colours (ao.py)")
    ap.add_argument("--hair", choices=("rigid", "physics"), default="physics",
                    help="physics (default): GH2's own CharHair objects simulated (gh2gltf.py --hair physics: "
                         "hair re-rooted below the crown as RB3's hangs, cloth on GH2's own joints; then "
                         "hairphys.py's patch: one RB3 CharHair per GH2 object, GH2's physics, RB3's collides "
                         "fitted to the body); what would cross the face, stands up or barely leads the mesh "
                         "stays rigid, and an outfit with nothing left is the rigid build. rigid: every "
                         "CharHair bone folded (the drop-in before 2026-11-21)")
    ap.add_argument("--eye-pivot", choices=gh2gltf.EYE_PIVOTS, default="lid",
                    help="where the game turns the upper lids (gh2gltf.py --eye-pivot): lid (default) = GH2's "
                         "own lid pivot at the eyeball's centre, its offset from the head in the sidecar; "
                         "eyeball = the fitted eyeball centre; rb3 = RB3's offset (before 2026-11-23). "
                         "--lengths none keeps rb3")
    ap.add_argument("--eye-back", type=float,
                    help="the lid pivot this many eyeball radii back along the head's forward axis for every "
                         "outfit (default: gh2gltf.EYE_BACK's per outfit, picked with tools/ghcheck/blink.py "
                         "--sweep: a longer lever shuts the eye in the game's fixed blink angle)")
    ap.add_argument("--blink-scale", type=float,
                    help="the sidecar's blink_scale for every outfit (band3 adds the Blink viseme at that many "
                         "times the blink weight; 1 = none; default: gh2gltf.BLINK_SCALE's per outfit, picked "
                         "with tools/ghcheck/blink.py --sweep --scales; needs --eye-pivot lid)")
    ap.add_argument("--jobs", type=int, default=4)
    a = ap.parse_args()
    if a.lengths == "none" and a.eye_pivot != "rb3":
        print("--lengths none: no sidecar to carry the eye pivots, so --eye-pivot rb3")
        a.eye_pivot = "rb3"
    out = os.path.abspath(a.out or os.path.join(a.work, "dropin"))
    outfits = a.outfits or list(gh2_extract.OUTFITS)
    bad = [d for d in outfits if d not in gh2_extract.OUTFITS]
    if bad:
        sys.exit(f"not GH2 outfit dirs: {bad}")
    if not os.path.isfile(a.gltfmilo):
        sys.exit(f"glTFMilo not found: {a.gltfmilo}")
    game = os.path.join(out, "game")
    if not a.outfits and os.path.isdir(game):
        shutil.rmtree(game)

    if not a.no_extract:
        gh2_extract.extract(a.god, a.extract, gh2_extract.patterns())
        gh2_extract.extract(a.god, a.meta_extract, gh2_meta.PATTERNS)
    rows = [r for r in gh2_meta.table(a.meta_extract) if r["dir"] in outfits]
    gh2_meta.write_game(rows, a.meta_extract, game)
    if not a.outfits:
        gh2_meta.write(os.path.join(out, "gh2_meta.json"),
                       json.dumps(rows, indent=1, ensure_ascii=False).encode("utf-8"))
    else:  # names_gh2.txt must list every outfit installed, not just this run's
        allrows = gh2_meta.table(a.meta_extract)
        have = {r["prefab"] for r in allrows
                if os.path.isfile(os.path.join(game, *CUSTOM, "gen", r["prefab"]))}
        names = "# prefab<TAB>name shown (band3: docs/integrations.md, Custom characters)\n"
        names += "".join(f"{r['prefab']}\t{r['name']}\n" for r in allrows if r["prefab"] in have)
        gh2_meta.write(os.path.join(game, *CUSTOM, gh2_meta.NAMES_FILE), names.encode("utf-8"))

    cfg = {"out": out, "extract": a.extract, "skeleton": a.skeleton, "gltfmilo": a.gltfmilo,
           "sheet": not a.no_sheet, "reweight": a.reweight, "lengths": a.lengths, "ao": not a.no_ao,
           "hair": a.hair, "eye_pivot": a.eye_pivot, "eye_back": a.eye_back, "blink_scale": a.blink_scale}
    results = {}
    with concurrent.futures.ProcessPoolExecutor(max_workers=max(1, a.jobs)) as pool:
        futs = {pool.submit(build_outfit, d, cfg): d for d in outfits}
        for f in concurrent.futures.as_completed(futs):
            r = f.result()
            results[r["dir"]] = r
            state = "ok" if r["ok"] and not r["problems"] else "PROBLEM " + "; ".join(r["problems"])
            print(f"{r['dir']:<12} {mb(r.get('milo_bytes', 0)):>5} MB  {len(r.get('gltfmilo_warnings', []))} "
                  f"glTFMilo warnings  {r['seconds']:>5} s  {state}", flush=True)
    results = [results[d] for d in outfits]
    val = validate(a.validator, [r["glb"] for r in results if r.get("glb")])
    total = report(results, val, rows, out)
    if not a.no_sheet:
        sheet = contact_sheet(results, {r["dir"]: r["name"] for r in rows},
                              os.path.join(a.work, "dropin_contact_sheet.png"))
        print("contact sheet:", sheet)
    with open(os.path.join(out, "results.json"), "w", encoding="utf-8") as f:
        json.dump(results, f, indent=1, default=str)
    failed = [r["dir"] for r in results if not r["ok"] or r["problems"]]
    print(f"milos {mb(total)} MB; game folder {mb(dir_bytes(game))} MB at {game}")
    print("report:", os.path.join(out, "report.md"))
    print("problems:", failed or "none")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

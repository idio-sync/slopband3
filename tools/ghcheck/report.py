"""Ranked report and contact sheet from check.py's results.

usage: report.py [--out DIR]

Reads <out>/<prefab>/result.json for every checked character and writes <out>/report.md
(ranked by score, worst first: per body part, the top regions with the clip and frame that
bend them worst, the static findings, links to the close-ups) and <out>/contact_sheet.png
(each character's worst pose: face, hands, shoulders; plain beside flagged).
"""
import argparse
import glob
import json
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_OUT = rb_imports.path(r"ghcheck")
PARTS = ("face", "hands", "shoulders", "arms", "torso", "legs")


def load(out):
    res = []
    for p in glob.glob(os.path.join(out, "prefab_*", "result.json")):
        with open(p, encoding="utf-8") as f:
            res.append(json.load(f))
    return sorted(res, key=lambda r: -r["score"]["score"])


def rel(path, out):
    return os.path.relpath(path, out).replace("\\", "/")


def write_md(res, out):
    L = ["# Converted Guitar Hero characters: deformation check", "",
         "Made by `tools/ghcheck` (check.py, report.py): RB3's own clips (body clips of four "
         "instruments and their dircut shots, hand rigging, visemes and expressions, the eyes' "
         "looks and blinks) posed on each converted milo as the game poses it (gender deform, "
         "head shape, viseme Base, CharEyes' look-at and lid tracking, twist servos; no IK, no "
         "hair physics) and skinned like the game. A triangle is flagged when an edge stretches "
         "past 1.8x or shrinks under 0.35x, its area triples, it flips, or a corner drifts over "
         "2 in from where its main bone alone would put it (drift alone counts a quarter in the "
         "severity); an eyeball triangle when it comes out more than 0.04 in through the skin "
         "covering it (poke).", "",
         "Score = mean + 0.25 x 95th percentile over poses of the summed (severity x bind area) "
         "of flagged triangles. Per part: each region's worst severity x its area. Rest = flagged "
         "area (in2) in the game's rest before any clip: the tearing the bind itself causes.", "",
         "| # | character | gender | score | rest in2 | " + " | ".join(PARTS) + " | top region (clip, frame) |",
         "|---:|---|---|---:|---:|" + "---:|" * len(PARTS) + "---|"]
    for i, r in enumerate(res, 1):
        s = r["score"]
        bp = s.get("by_part", {})
        top = r["regions"][0] if r["regions"] else None
        tt = (f"{top['mesh'].replace('gltf_', '')} [{', '.join(top['bones'][:3])}] {top['flags']} "
              f"({top['worst_pose']['clip']} f{top['worst_pose']['frame']})") if top else "-"
        L.append(f"| {i} | {r['prefab']} | {r['gender']} | {s['score']:.0f} | {s['rest_flagged_area']:.0f} | "
                 + " | ".join(f"{bp.get(p, 0):.0f}" for p in PARTS) + f" | {tt} |")
    L += ["", "## Per character", ""]
    for i, r in enumerate(res, 1):
        s = r["score"]
        L += [f"### {i}. {r['prefab']} ({r['gender']}, {r['game']})", "",
              f"score {s['score']:.1f}; rest flagged {s['rest_flagged_area']:.1f} in2; flagged in some "
              f"pose: {s['flagged_area_pct_ever']:.1f}% of the surface; {r['poses']} poses, "
              f"{r['triangles']} triangles. By pose kind: "
              + ", ".join(f"{k} {v:.0f}" for k, v in s["by_kind"].items()), ""]
        L.append("Worst regions:")
        L.append("")
        for g in r["regions"][:6]:
            wb = ", ".join(f"{b} {w:.0f}" for b, w in g["weighting_bones"][:5])
            L.append(f"- **{g['category']}** {g['mesh'].replace('gltf_', '')} [{', '.join(g['bones'])}]: "
                     f"{g['tris']} tris, {g['area']:.1f} in2, {g['flags']}; worst in "
                     f"`{g['worst_pose']['clip']}` f{g['worst_pose']['frame']}; weights: {wb}")
        st = r.get("static", {})
        if st.get("findings"):
            L += ["", "Static:", ""]
            L += [f"- {x}" for x in st["findings"][:14]]
        if r.get("images"):
            L += ["", "Images: " + ", ".join(f"[{k}]({rel(v, out)})" for k, v in r["images"].items())]
        if r.get("pose_files"):
            L += [f"Pose files: {len(r['pose_files'])} in `{rel(os.path.dirname(r['pose_files'][0]), out)}/`"]
        L.append("")
    path = os.path.join(out, "report.md")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")
    return path


def contact_sheet(res, out, width=760):
    tiles = []
    for i, r in enumerate(res, 1):
        p = (r.get("images") or {}).get("worstpose_0")
        if not p or not os.path.exists(p):
            continue
        im = Image.open(p).convert("RGB")
        h = int(im.height * width / im.width)
        im = im.resize((width, h))
        canvas = Image.new("RGB", (width, h + 22), (255, 255, 255))
        canvas.paste(im, (0, 22))
        ImageDraw.Draw(canvas).text((6, 5), f"{i}. {r['prefab']}  score {r['score']['score']:.0f}",
                                    fill=(0, 0, 0))
        tiles.append(np.asarray(canvas))
    if not tiles:
        return None
    cols = 3
    th = max(t.shape[0] for t in tiles)
    rows = (len(tiles) + cols - 1) // cols
    sheet = np.full((rows * th, cols * width, 3), 255, np.uint8)
    for k, t in enumerate(tiles):
        y, x = (k // cols) * th, (k % cols) * width
        sheet[y:y + t.shape[0], x:x + width] = t
    path = os.path.join(out, "contact_sheet.png")
    Image.fromarray(sheet).save(path)
    return path


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default=DEFAULT_OUT)
    a = ap.parse_args()
    res = load(a.out)
    print("report:", write_md(res, a.out))
    print("contact sheet:", contact_sheet(res, a.out))


if __name__ == "__main__":
    main()

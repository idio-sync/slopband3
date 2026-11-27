"""Fit one brightness gain per material kind (skin, hair) between the story characters' albedo
(texture x colour register, as GHWT's SkinShader/HairShader multiply them) and GHWT's own
preset photos (cas_ui.pak photo_<name>, 64x64).

usage: colourfit.py [--out <dir>]

Per character: the skin albedo is the baked head diffuse's mean over the face (UV box round the
nose and cheeks), the hair albedo the mean of its hair materials' baked diffuse over their
opaque texels; the photo's skin is the mean of a box over the face, its hair a box over the
crown. Prints the per-character ratios (photo luminance / albedo luminance) and their medians;
writes <out>/colourfit.json and colourfit.png (photo patches beside the albedo patches).
The photos are lit (GHWT's brighter lights, coloured rim lights), so a single median gain per
kind is all this can give: it is a fit, not the shader's math.
"""
import argparse
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import carbatch  # noqa: E402
import carbuild  # noqa: E402
import ghwt_meta  # noqa: E402
import ghwtgltf  # noqa: E402
import gh3gltf  # noqa: E402

LUM = np.array([0.299, 0.587, 0.114])
# boxes in the 64x64 photo (rows, cols): the face below the eyes, the crown
PHOTO_FACE = (slice(30, 44), slice(24, 40))
PHOTO_HAIR = (slice(3, 12), slice(18, 46))
# the CAR head diffuse's face (u, v): nose, cheeks, upper lip
HEAD_FACE = ((0.40, 0.60), (0.45, 0.70))


def albedo(slug, extract):
    r = ghwt_meta.row(slug)
    asm = carbuild.Assembly(r["preset"], extract, face="none", physique=False)
    rb3 = ghwtgltf.Skeleton(ghwtgltf.DEFAULT_SKELETON, asm.gender)
    gpak = os.path.join(extract, "DATA", "COMPRESSED", "ZONES", "global.pak.xen")
    gtex = os.path.join(extract, "DATA", "COMPRESSED", "PAK", "global_model_tex.pak.xen")
    ex = carbuild.CarExporter(asm, rb3, gpak, "gh3", global_tex=gtex, names={})
    skin = hair = None
    body_mats = {m.checksum for m in asm.parts[0].file.skin.materials}
    head = max((m for m in ex.skin.meshes if m.material in body_mats),
               key=lambda m: m.vertex_count if m.uv_stride >= 16 and m.pos[:, 1].mean() > 1.5 else 0)
    hm = ex.skin.mat_by_checksum[head.material]
    img = ex.texture(hm.textures[1]).decode()[..., :3].astype(float)
    H, W = img.shape[:2]
    (u0, u1), (v0, v1) = HEAD_FACE
    skin = img[int(v0 * H):int(v1 * H), int(u0 * W):int(u1 * W)].reshape(-1, 3).mean(0)
    hp = [pt for pt in asm.parts if pt.slot.endswith("_Hair")]
    acc = []
    for pt in hp:
        for m in pt.file.skin.materials:
            mm = ex.skin.mat_by_checksum.get(m.checksum)
            if mm is None or len(mm.textures) < 2:
                continue
            t = ex.texture(mm.textures[1])
            if t is None:
                continue
            a = t.decode()
            sel = a[..., 3] >= 128
            if sel.any():
                acc.append(a[..., :3][sel].astype(float))
    if acc:
        hair = np.concatenate(acc).mean(0)
    return skin, hair, ex.log


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default=os.path.join(ghwt_meta.WORK, "story", "colourfit"))
    ap.add_argument("--extract", default=ghwt_meta.EXTRACT)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    carbuild.HAIR_GAIN = 1.0
    carbuild.SKIN_GAIN = 1.0
    photos = carbatch.photos(a.extract)
    rows = {}
    for slug in ghwt_meta.STORY_ROSTER:
        p = photos.get(carbatch.PHOTO.get(slug, ""))
        if p is None:
            continue
        ph = np.asarray(p.resize((64, 64))).astype(float)
        skin, hair, _ = albedo(slug, a.extract)
        r = {"photo_skin": ph[PHOTO_FACE].reshape(-1, 3).mean(0).tolist(),
             "photo_hair": ph[PHOTO_HAIR].reshape(-1, 3).mean(0).tolist(),
             "albedo_skin": skin.tolist(), "albedo_hair": hair.tolist() if hair is not None else None}
        r["gain_skin"] = float(np.dot(r["photo_skin"], LUM) / max(np.dot(skin, LUM), 1e-6))
        r["gain_hair"] = (float(np.dot(r["photo_hair"], LUM) / max(np.dot(hair, LUM), 1e-6))
                          if hair is not None else None)
        rows[slug] = r
        print(f"{slug:8s} skin albedo {np.round(skin).astype(int)} photo {np.round(r['photo_skin']).astype(int)} "
              f"x{r['gain_skin']:.2f}   hair albedo {None if hair is None else np.round(hair).astype(int)} "
              f"photo {np.round(r['photo_hair']).astype(int)} x{r['gain_hair'] if r['gain_hair'] else 0:.2f}",
              flush=True)
    gs = [r["gain_skin"] for r in rows.values()]
    gh = [r["gain_hair"] for r in rows.values() if r["gain_hair"]]
    res = {"skin_gain_median": float(np.median(gs)), "hair_gain_median": float(np.median(gh)),
           "skin_gain_iqr": [float(np.percentile(gs, 25)), float(np.percentile(gs, 75))],
           "hair_gain_iqr": [float(np.percentile(gh, 25)), float(np.percentile(gh, 75))], "rows": rows}
    with open(os.path.join(a.out, "colourfit.json"), "w", encoding="utf-8") as f:
        json.dump(res, f, indent=1)
    print(f"skin gain median {res['skin_gain_median']:.2f} (IQR {res['skin_gain_iqr']}), "
          f"hair gain median {res['hair_gain_median']:.2f} (IQR {res['hair_gain_iqr']})")


if __name__ == "__main__":
    main()

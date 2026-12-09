"""Export every GHWT talent model to a glb with render sheets (no milos, no install).

usage: batch.py [--work <dir>] [--extract <x_ghwt>] [talent ...]

Per talent, in <work>/<talent>/: prefab_ghwt_<talent>.glb (+ .report.txt, .light.json, PNGs),
bind.png (front/side/back), bends.png (arm, forearm, thigh, knee, spine, neck), face.png (head
close-up, jaw open 20 deg), rb3rest.png (on RB3's rest skeleton, as the game poses it). Then
<work>/contact_sheet.png (the bind fronts) and <work>/batch_report.txt.
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ghwtgltf  # noqa: E402
import wtskel  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_WORK = rb_imports.path(r"ghwt-work")
RENDER = os.path.join(HERE, "..", "gh2", "render.py")
RB3_REST = ghwtgltf.DEFAULT_SKELETON
BENDS = ["bone_L-upperArm.mesh:70", "bone_R-foreArm.mesh:100", "bone_L-thigh.mesh:70",
         "bone_R-knee.mesh:-80", "bone_spine2.mesh:25", "bone_neck.mesh:20"]


def render(glb, png, *args):
    cmd = [sys.executable, "-I", RENDER, glb, png, *args]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(f"render failed: {' '.join(cmd)}\n{r.stderr}")


def one(talent, work, extract):
    d = os.path.join(work, talent)
    os.makedirs(d, exist_ok=True)
    glb = os.path.join(d, f"prefab_ghwt_{talent}.glb")
    ex = ghwtgltf.export(talent, glb, extract)
    render(glb, os.path.join(d, "bind.png"), "--views", "front,side,back")
    bends = []
    for b in BENDS:
        bends += ["--bend", b]
    render(glb, os.path.join(d, "bends.png"), "--views", "front,side", *bends)
    render(glb, os.path.join(d, "face.png"), "--views", "front,side", "--focus", "bone_head.mesh:6",
           "--bend", "bone_jaw.mesh:-20", "--size", "800")
    render(glb, os.path.join(d, "rb3rest.png"), "--views", "front,side", "--rb3-rest", RB3_REST, "--rest-only")
    return ex


def contact_sheet(work, talents):
    from PIL import Image, ImageDraw
    ims = []
    for t in talents:
        im = Image.open(os.path.join(work, t, "bind.png")).convert("RGB")
        w, h = im.size
        ims.append((t, im.crop((0, 0, w // 3 + 20, h))))
    cw = max(i.size[0] for _, i in ims)
    ch = max(i.size[1] for _, i in ims)
    cols = 5
    rows = (len(ims) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * cw, rows * (ch + 20)), (236, 236, 236))
    dr = ImageDraw.Draw(sheet)
    for k, (t, im) in enumerate(ims):
        x, y = (k % cols) * cw, (k // cols) * (ch + 20)
        sheet.paste(im, (x, y + 20))
        dr.text((x + 6, y + 4), t, fill=(0, 0, 0))
    out = os.path.join(work, "contact_sheet.png")
    sheet.save(out)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--work", default=DEFAULT_WORK)
    ap.add_argument("--extract", default=ghwtgltf.DEFAULT_EXTRACT)
    ap.add_argument("talents", nargs="*")
    a = ap.parse_args()
    talents = a.talents or sorted(wtskel.TALENT_SKELETON)
    lines = []
    for t in talents:
        ex = one(t, a.work, a.extract)
        nv = sum(m.vertex_count for m in ex.skin.meshes)
        nt = sum(len(m.triangles()) for m in ex.skin.meshes)
        cov = ex.coverage()
        guessed = [s for s in ex.log if "not known" in s or "no diffuse" in s or "not a DXN" in s]
        lines.append(f"{t}: {len(ex.skin.meshes)} meshes, {nv} verts, {nt} tris; weighted bones "
                     f"{len(cov['mapped'])} mapped / {len(cov['fold'])} folded onto a neighbour / "
                     f"{len(cov['ancestor'])} into an ancestor; head shift "
                     f"{'%.2f in' % float(sum(x * x for x in ex.head_shift) ** 0.5) if ex.head_shift is not None else '-'}")
        lines += [f"    {s}" for s in guessed]
        print(lines[-1 - len(guessed)], flush=True)
    sheet = contact_sheet(a.work, talents)
    with open(os.path.join(a.work, "batch_report.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote", sheet)


if __name__ == "__main__":
    main()

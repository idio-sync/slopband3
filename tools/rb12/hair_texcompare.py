"""RB2 items vs their RB3 look-alikes by diffuse texture: correlation of the two (grey, 128x128)
and a contact sheet (RB2 left, RB3 candidates right). Re-used art correlates near 1.

usage: hair_texcompare.py <extract root> <sheet.png>
"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import garment  # noqa: E402
import outfitmilo  # noqa: E402
import patchbake  # noqa: E402
from hair_compare import PAIRS  # noqa: E402


def diffuse(objs):
    texs = {nm: b for t, nm, b in objs if t == "Tex"}
    for nm in sorted(texs, key=lambda n: ("diff" not in n, len(n))):
        if "diff" in nm and "output" not in nm:
            try:
                return nm, patchbake.decode(texs[nm])
            except Exception:  # noqa: BLE001
                continue
    return None, None


def grey(img, size=128):
    g = Image.fromarray(img[:, :, :3].astype("uint8")).convert("L").resize((size, size))
    a = np.asarray(g, float)
    return (a - a.mean()) / (a.std() + 1e-6)


def main():
    ext, out = sys.argv[1], sys.argv[2]
    rows = []
    for g, cat, rb2, rb3s in PAIRS:
        src = os.path.join(ext, "x_rb2", "char", g, "outfits", cat, "gen", rb2 + ".milo_xbox")
        n2, d2 = diffuse(garment.objects(src)[4])
        row = [(f"RB2 {rb2}", d2)]
        for r in rb3s:
            path = os.path.join(ext, "x_rb3", "char", "main", cat, g, "gen", r + ".milo_xbox")
            n3, d3 = diffuse(outfitmilo.load(path).objs)
            c = float((grey(d2) * grey(d3)).mean()) if d2 is not None and d3 is not None else float("nan")
            print(f"{rb2:28s} vs {r:40s} corr {c:+.2f}  ({n2} / {n3})")
            row.append((f"{r} {c:+.2f}", d3))
        rows.append(row)
    cell = 160
    sheet = Image.new("RGB", (cell * 4, (cell + 14) * len(rows)), "black")
    draw = ImageDraw.Draw(sheet)
    for i, row in enumerate(rows):
        for j, (label, img) in enumerate(row[:4]):
            x, y = j * cell, i * (cell + 14)
            if img is not None:
                sheet.paste(Image.fromarray(img[:, :, :3].astype("uint8")).resize((cell, cell)), (x, y + 14))
            draw.text((x + 2, y), label[:30], fill="white")
    sheet.save(out)


if __name__ == "__main__":
    main()

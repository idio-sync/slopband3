"""portrait_sheet: pairs character_list_portraits.b3t's shots into one sheet.

  python tools/portrait_sheet.py <screenshots dir> <out.png> [prefix]

Each row is one step of the overshell's Characters list: the portrait panel
and list as the native renderer drew them, then as the emulated GPU did, and
how far apart the two portraits are (mean absolute difference of the portrait
area, 0-255, after scaling both to one size). A stale native portrait shows as
a large difference. Needs Pillow.
"""

import glob
import os
import re
import sys

from PIL import Image, ImageChops, ImageDraw, ImageStat

# the portrait panel and list, as fractions of the 16:9 picture
PANEL = (0.07, 0.19, 0.28, 0.95)
# the portrait alone
PORTRAIT = (0.08, 0.20, 0.265, 0.59)
CELL_W, CELL_H = 240, 456


def crop(image, box):
    w, h = image.size
    return image.crop((int(box[0] * w), int(box[1] * h), int(box[2] * w), int(box[3] * h)))


def difference(native, emulated):
    a = crop(native, PORTRAIT).convert("RGB").resize((128, 192))
    b = crop(emulated, PORTRAIT).convert("RGB").resize((128, 192))
    return sum(ImageStat.Stat(ImageChops.difference(a, b)).mean) / 3


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    folder, out = sys.argv[1], sys.argv[2]
    prefix = sys.argv[3] if len(sys.argv) > 3 else "portraits"
    steps = sorted({re.match(r".*-(\d+)-native\.png$", p).group(1)
                    for p in glob.glob(os.path.join(folder, f"{prefix}-*-native.png"))})
    if not steps:
        sys.exit(f"no {prefix}-NN-native.png in {folder}")
    sheet = Image.new("RGB", (CELL_W * 2 + 120, CELL_H * len(steps)), "black")
    draw = ImageDraw.Draw(sheet)
    worst = 0.0
    for row, step in enumerate(steps):
        native = Image.open(os.path.join(folder, f"{prefix}-{step}-native.png"))
        emulated = Image.open(os.path.join(folder, f"{prefix}-{step}-emulated.png"))
        y = row * CELL_H
        sheet.paste(crop(native, PANEL).resize((CELL_W, CELL_H)), (0, y))
        sheet.paste(crop(emulated, PANEL).resize((CELL_W, CELL_H)), (CELL_W, y))
        d = difference(native, emulated)
        worst = max(worst, d)
        draw.text((CELL_W * 2 + 8, y + 8), f"step {step}\ndiff {d:.1f}", fill="white")
        print(f"step {step}: portrait difference {d:.1f}")
    sheet.save(out)
    print(f"worst {worst:.1f}; sheet {out}")


if __name__ == "__main__":
    main()

"""Contact sheets of the venue tour: one row per venue (3 shots), N rows per sheet.

usage: contact_sheet.py <screenshots dir> <venue list> <out dir> [rows per sheet]
"""
import os
import sys

from PIL import Image, ImageDraw

shots, venue_list, out = sys.argv[1:4]
rows = int(sys.argv[4]) if len(sys.argv) > 4 else 4
W, H = 400, 225
TAGS = "abcd"
venues = [v.strip() for v in open(venue_list) if v.strip()]
os.makedirs(out, exist_ok=True)
for k in range(0, len(venues), rows):
    chunk = venues[k:k + rows]
    sheet = Image.new("RGB", (W * len(TAGS), (H + 22) * len(chunk)), (20, 20, 20))
    d = ImageDraw.Draw(sheet)
    for r, v in enumerate(chunk):
        y = r * (H + 22)
        d.text((6, y + 4), v, fill=(255, 220, 80))
        for c, tag in enumerate(TAGS):
            p = os.path.join(shots, f"tour-{v}-{tag}.png")
            if os.path.exists(p):
                im = Image.open(p).convert("RGB").resize((W, H))
                sheet.paste(im, (c * W, y + 22))
            else:
                d.text((c * W + 10, y + 120), "missing", fill=(255, 80, 80))
    sheet.save(os.path.join(out, f"sheet_{k // rows + 1:02d}.png"))
print("sheets:", (len(venues) + rows - 1) // rows)

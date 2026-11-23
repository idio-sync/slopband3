"""Contact sheet of camprobe frames, one tile per frame, labelled with frame number and shot.

usage: sheet.py <tag> <out.png> [frame ...]   (no frames: one tile per distinct shot, its worst frame)
env CAMLOG: the game log with the CUR lines.
"""
import os
import sys

from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import camscan  # noqa: E402

tag, out = sys.argv[1:3]
frames = [int(x) for x in sys.argv[3:]]
log = camscan.cur_lines(os.environ.get("CAMLOG") or os.path.join(camscan.HERE, "runs", f"{tag}.log"))
curs = [(t, n) for t, k, n in log if k == "CUR"]


def shot_of(path):
    mt = os.path.getmtime(path)
    before = [n for t, n in curs if t <= mt - 0.05]
    return before[-1] if before else "?"


paths = [os.path.join(camscan.SHOTS, f"cp-{tag}-{k:03d}.png") for k in frames]
if not frames:
    best = {}
    k = 0
    while os.path.exists(p := os.path.join(camscan.SHOTS, f"cp-{tag}-{k:03d}.png")):
        s = shot_of(p)
        sc = max(camscan.score(p))
        if s not in best or sc > best[s][0]:
            best[s] = (sc, p)
        k += 1
    paths = [p for _, p in sorted(best.values(), reverse=True)]
cols = 6
W, H = 320, 180
rows = (len(paths) + cols - 1) // cols
sheet = Image.new("RGB", (cols * W, rows * (H + 14)), (40, 40, 40))
d = ImageDraw.Draw(sheet)
for i, p in enumerate(paths):
    x, y = (i % cols) * W, (i // cols) * (H + 14)
    sheet.paste(Image.open(p).convert("RGB").resize((W, H)), (x, y + 14))
    d.text((x + 2, y), f"{os.path.basename(p)[3 + len(tag) + 1:-4]} {shot_of(p)[:-5]}", fill=(255, 255, 0))
sheet.save(out)
print(len(paths), "tiles")

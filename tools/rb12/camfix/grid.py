"""Grid of forced-shot screenshots: rows = shots, columns = tags. Labels: active shot (CUR) at capture.
usage: grid.py <out.png> <shots csv> <tag> [tag ...]   env CAMLOG"""
import os, sys
from PIL import Image, ImageDraw
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import camscan
out, shots, tags = sys.argv[1], sys.argv[2].split(","), sys.argv[3:]
curs = [(t, n) for t, k, n in camscan.cur_lines(os.environ["CAMLOG"]) if k == "CUR"]
W, H, L = 256, 144, 12
img = Image.new("RGB", (160 + W * len(tags), (H + L) * len(shots)), (30, 30, 30))
d = ImageDraw.Draw(img)
for c, t in enumerate(tags):
    d.text((160 + c * W + 2, 0), t, fill=(0, 255, 255))
for r, s in enumerate(shots):
    y = r * (H + L)
    d.text((2, y + 60), s[:-5], fill=(255, 255, 0))
    for c, t in enumerate(tags):
        p = os.path.join(camscan.SHOTS, f"cp-{t}-{r:03d}.png")
        if not os.path.exists(p):
            continue
        mt = os.path.getmtime(p)
        before = [n for tt, n in curs if tt <= mt - 0.05]
        cur = before[-1] if before else "?"
        fl, dk = camscan.score(p)
        img.paste(Image.open(p).convert("RGB").resize((W, H)), (160 + c * W, y + L))
        d.text((160 + c * W + 2, y), f"{'OK ' if cur == s else 'CUR ' + cur[:-5]} f{fl:.2f} d{dk:.2f}",
               fill=(255, 255, 255) if cur == s else (255, 80, 80))
img.save(out)

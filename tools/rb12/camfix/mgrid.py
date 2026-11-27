import os, sys
from PIL import Image, ImageDraw
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import camscan
lst, tag, out = sys.argv[1:4]
names = open(lst).read().split()
curs = [(t, n) for t, k, n in camscan.cur_lines(os.environ["CAMLOG"]) if k == "CUR"]
W, H = 256, 144
img = Image.new("RGB", (170 + 3 * W, len(names) * H), (30, 30, 30)); d = ImageDraw.Draw(img)
for r, n in enumerate(names):
    d.text((2, r * H + 60), n[:-5], fill=(255, 255, 0))
    for c, s in enumerate("abc"):
        p = os.path.join(camscan.SHOTS, f"cp-{tag}-{r:03d}{s}.png")
        mt = os.path.getmtime(p); b = [x for t, x in curs if t <= mt - 0.05]
        fl, dk = camscan.score(p)
        img.paste(Image.open(p).convert("RGB").resize((W, H)), (170 + c * W, r * H))
        ok = b and b[-1] == n
        d.text((172 + c * W, r * H + 2), f"{'' if ok else 'CUR ' + (b[-1] if b else '?')} f{fl:.2f} d{dk:.2f}", fill=(255, 255, 255) if ok else (255, 60, 60))
img.save(out)

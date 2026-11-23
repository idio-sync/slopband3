"""Extras-only review grid from c16_<venue>.txt: pairs (control | venue), 3 pairs per row."""
import os, sys
from PIL import Image, ImageDraw
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, '../tools')
import camscan, shotfix
sh = set(shotfix.THEATER_FRONT)
EXTRA_CTL = [0, 1, 127, 128, 129]
for v in sys.argv[1:]:
    rows = [(int(l[2:5]), l[6:37].strip()) for l in open(f'c16_{v}.txt') if l[:1] == '*' and l[6:37].strip() not in sh]
    W, H, L = 200, 112, 12
    n = len(rows); R = (n + 2) // 3
    img = Image.new('RGB', (3 * (2 * W + 6), R * (H + L)), (30, 30, 30)); d = ImageDraw.Draw(img)
    for i, (k, nm) in enumerate(rows):
        x, y = (i % 3) * (2 * W + 6), (i // 3) * (H + L)
        c = f'cp-ba01-{k:03d}.png' if k < 294 else f'cp-ca01-{EXTRA_CTL[k - 294]:03d}.png'
        d.text((x + 2, y), f'{k:03d} {nm[:-5]}', fill=(255, 255, 0))
        img.paste(Image.open(os.path.join(camscan.SHOTS, c)).convert('RGB').resize((W, H)), (x, y + L))
        img.paste(Image.open(os.path.join(camscan.SHOTS, f'cp-h_{v}-{k:03d}.png')).convert('RGB').resize((W, H)), (x + W, y + L))
    img.save(f'ex_{v}.png'); print(v, n)

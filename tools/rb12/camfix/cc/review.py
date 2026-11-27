"""Per host: every venue shot flat (>=.95) in both the forced pass (ccF) and the paired re-run (ccP),
with the padded host control (ccC2, same song time). Rows: control | ccP | ccF. -> grids/rev_<host>.png"""
import os, sys
from PIL import Image, ImageDraw
import ccana
H2V = {}
for v, h in ccana.VEN.items():
    H2V.setdefault(h, []).append(v)
W, H, Lh = 160, 90, 12
out = open('review.tsv', 'w')
for h, vs in sorted(H2V.items()):
    cs = ccana.scores(f'ccC2_{h}')
    if cs is None:
        continue
    cl = ccana.names(f'flag_{h}.txt'); lst = ccana.names(f'list_{h}.txt')
    rows = []
    for v in vs:
        sp = ccana.scores(f'ccP_{v}')
        if not sp:
            continue
        for i, n in enumerate(cl):
            r = sp.get(f'{i:03d}')
            if r and r[1] >= .95:
                rows.append((v, i, n, r, cs.get(f'{i + 4:03d}')))
                out.write(f'{v}\t{h}\t{len(rows)-1}\t{n}\n')
    if not rows:
        continue
    C = 2
    R = (len(rows) + C - 1) // C
    img = Image.new('RGB', (C * (3 * W + 8), R * (H + Lh)), (30, 30, 30)); d = ImageDraw.Draw(img)
    for j, (v, i, n, r, c) in enumerate(rows):
        x, y = (j % C) * (3 * W + 8), (j // C) * (H + Lh)
        d.text((x + 2, y), f'{j} {v[-10:]} {n[5:-5]} c{c[1] if c else 0:.2f}', fill=(255, 255, 0))
        img.paste(ccana.thumb(f'ccC2_{h}', f'{i + 4:03d}').resize((W, H)), (x, y + Lh))
        img.paste(ccana.thumb(f'ccP_{v}', f'{i:03d}').resize((W, H)), (x + W, y + Lh))
        img.paste(ccana.thumb(f'ccF_{v}', f'{lst.index(n):03d}').resize((W, H)), (x + 2 * W, y + Lh))
    img.save(f'grids/rev_{h}.png'); print(h, len(rows))

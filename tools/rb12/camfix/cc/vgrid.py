from PIL import Image, ImageDraw
import ccana, sys
L = ccana.logs()
rows = []
for v in sys.argv[2:]:
    t = f'ccV_{v}'; sc = ccana.scores(t)
    for f, r in sorted(sc.items()):
        if r[1] >= .95:
            rows.append((v, f, ccana.cur_at(L[t], r[0]), r))
W, H, Lh, C = 240, 135, 12, 4
img = Image.new('RGB', (C * W, ((len(rows) + C - 1) // C) * (H + Lh)), (30, 30, 30)); d = ImageDraw.Draw(img)
for j, (v, f, c, r) in enumerate(rows):
    x, y = (j % C) * W, (j // C) * (H + Lh)
    d.text((x + 2, y), f'{v[-12:]} {f} {c[5:-5]} d{r[2]:.1f}', fill=(255, 255, 0))
    img.paste(ccana.thumb(f'ccV_{v}', f).resize((W, H)), (x, y + Lh))
img.save(sys.argv[1]); print(len(rows))
for v, f, c, r in rows: print(v, f, c, round(r[2], 2))

"""Pair each sound cue's samples in two games, measure them, and draw comparison sheets.

usage: soundkit.py <listening dir> <bank stem, e.g. ingame> <game a> <game b>
Needs <dir>/<stem>_<game>.cues.json (cuemap.py --json) and decoded WAVs in <dir>/<stem>_<game>/.
Writes <dir>/<stem>_<a>_vs_<b>.tsv (cue, which samples, lengths, levels, same-or-not) and
<dir>/<stem>_sheets/sheet_NN.png (per cue: game a's samples over game b's).
"""
import json
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import audiolook  # noqa: E402


def wav(d, stem, game, sample):
    return os.path.join(d, f"{stem}_{game}", sample.replace(".wav", "") + ".wav")


def main():
    d, stem, ga, gb = sys.argv[1:5]
    ca = json.load(open(os.path.join(d, f"{stem}_{ga}.cues.json")))
    cb = json.load(open(os.path.join(d, f"{stem}_{gb}.cues.json")))
    shared = sorted(k for k in set(ca) & set(cb) if ca[k]["samples"] and cb[k]["samples"])
    rows, blocks = [], []
    for cue in shared:
        sa, sb = ca[cue]["samples"], cb[cue]["samples"]
        stats = {}
        for g, names in ((ga, sa), (gb, sb)):
            got = []
            for s in names:
                p = wav(d, stem, g, s)
                if os.path.exists(p):
                    rate, x = audiolook.load(p)
                    got.append((s, rate, x, audiolook.stats(rate, x)))
            stats[g] = got
        if not stats[ga] or not stats[gb]:
            continue
        same = sorted(sa) == sorted(sb) and all(
            np.array_equal(x1, x2) for (_, _, x1, _), (_, _, x2, _) in zip(stats[ga], stats[gb]))

        def summ(g):
            ls = [st[0] for *_, st in stats[g]]
            rm = [st[2] for *_, st in stats[g]]
            return f"{len(ls)} x {min(ls):.2f}-{max(ls):.2f}s rms {np.mean(rm):.0f} dB"
        rows.append(f"{cue}\t{'same' if same else 'different'}\t{ga}: {summ(ga)}\t{gb}: {summ(gb)}\t"
                    f"{' '.join(sa)}\t{' '.join(sb)}")
        blocks.append((cue, stats))
    with open(os.path.join(d, f"{stem}_{ga}_vs_{gb}.tsv"), "w") as f:
        f.write("cue\tsame\t" + ga + "\t" + gb + "\t" + ga + " samples\t" + gb + " samples\n")
        f.write("\n".join(rows) + "\n")
    print("\n".join(r.split("\t", 4)[0] + "  " + "  ".join(r.split("\t")[1:4]) for r in rows))
    # sheets: per cue, up to 3 samples of each game, spectrogram strips on a shared 5 s axis
    out = os.path.join(d, f"{stem}_sheets")
    os.makedirs(out, exist_ok=True)
    W, H, SECS, PER = 700, 70, 5.0, 6
    for si in range(0, len(blocks), PER):
        part = blocks[si:si + PER]
        heights = [20 + 6 * (H + 4) for _ in part]
        sheet = Image.new("RGB", (W + 230, sum(heights)), "white")
        dr = ImageDraw.Draw(sheet)
        y = 0
        for (cue, stats), h in zip(part, heights):
            dr.text((4, y + 2), cue, fill="black")
            yy = y + 20
            for g in (ga, gb):
                for s, rate, x, st in stats[g][:3]:
                    img = audiolook.spectrogram(rate, x[: int(rate * SECS)], W, H, secs=SECS)
                    sheet.paste(img.convert("RGB"), (230, yy))
                    dr.text((4, yy + 4), f"{g} {s[:22]}", fill="black")
                    dr.text((4, yy + 20), f"{st[0]:.2f}s rms {st[2]:.0f} dB", fill="gray")
                    yy += H + 4
            dr.line([(0, y + h - 2), (W + 230, y + h - 2)], fill="red")
            y += h
        sheet.save(os.path.join(out, f"sheet_{si // PER + 1:02d}.png"))
    print(f"{len(rows)} shared cues; sheets in {out}")


if __name__ == "__main__":
    main()

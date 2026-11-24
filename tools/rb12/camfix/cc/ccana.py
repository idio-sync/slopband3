"""Analyse forced passes (scores/<tag>.tsv + the game log named in run*.status).

usage: ccana.py flag            -> per venue: shots flat (>=.95) in ccF_<venue>; writes flag_<host>.txt
                                   (union per host, for the control run) and flagged.tsv
       ccana.py cand            -> with the controls ccC_<host>: candidates (control flat < .90);
                                   writes cand.tsv and grids grid_<venue>.png (control | venue)
       ccana.py mflag           -> multi pass ccM_<venue>: shots with any solid frame or all-black
"""
import collections
import glob
import os
import re
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import camscan  # noqa: E402

VEN = dict(l.split() for l in open(os.path.join(HERE, "venues.tsv")) if l.strip())


def logs():
    """tag -> game log path, from the status files."""
    out = {}
    for st in glob.glob(os.path.join(HERE, "*.status")):
        for l in open(st):
            m = re.search(r" (\S+) frames \d+ .* log (\S+)", l)
            if m:
                out[m.group(1)] = os.path.join(HERE, "..", "runs", m.group(2))
    return out


_curs = {}


def curs(log):
    if log not in _curs:
        _curs[log] = [(t, n) for t, k, n in camscan.cur_lines(log) if k == "CUR"]
    return _curs[log]


def scores(tag):
    p = os.path.join(HERE, "scores", f"{tag}.tsv")
    if not os.path.exists(p):
        return None
    d = {}
    for l in open(p):
        fr, mt, fl, dk = l.split()
        d[fr] = (float(mt), float(fl), float(dk))
    return d


def names(f):
    return open(os.path.join(HERE, f)).read().split()


def cur_at(log, mt):
    b = [x for t, x in curs(log) if t <= mt - 0.05]
    return b[-1] if b else "?"


def flag():
    L = logs()
    per_host = collections.defaultdict(set)
    with open(os.path.join(HERE, "flagged.tsv"), "w") as out:
        for v, h in VEN.items():
            tag = f"ccF_{v}"
            sc = scores(tag)
            if sc is None:
                print(v, "NO RUN")
                continue
            lst = names(f"list_{h}.txt")
            fl, notcur, missing = [], 0, 0
            for k, n in enumerate(lst):
                r = sc.get(f"{k:03d}")
                if r is None:
                    missing += 1
                    continue
                if cur_at(L[tag], r[0]) != n:
                    notcur += 1
                if r[1] >= .95:
                    fl.append(n)
                    per_host[h].add(n)
            out.write(f"{v}\t{h}\t{len(fl)}\t{notcur}\t{missing}\t{' '.join(fl)}\n")
            print(f"{v:20s} {h:14s} flagged {len(fl):3d} notcur {notcur:3d} missing {missing}")
    for h, s in per_host.items():
        open(os.path.join(HERE, f"flag_{h}.txt"), "w").write("\n".join(sorted(s)) + "\n")


def thumb(tag, fr):
    return Image.open(os.path.join(HERE, "shots", tag, fr + ".jpg"))


def cand(only=None):
    rows_all = []
    for v, h in VEN.items():
        if only and v not in only:
            continue
        sc = scores(f"ccF_{v}")
        cs = scores(f"ccC_{h}")
        if sc is None or cs is None:
            continue
        lst = names(f"list_{h}.txt")
        cl = names(f"flag_{h}.txt")
        rows = []
        for k, n in enumerate(lst):
            r = sc.get(f"{k:03d}")
            if r and r[1] >= .95 and n in cl:
                c = cs.get(f"{cl.index(n):03d}")
                if c and c[1] < .90:
                    rows.append((k, n, r, cl.index(n), c))
        rows_all.append((v, h, rows))
        if rows:
            W, H, Lh = 200, 112, 12
            R = (len(rows) + 2) // 3
            img = Image.new("RGB", (3 * (2 * W + 6), R * (H + Lh)), (30, 30, 30))
            d = ImageDraw.Draw(img)
            for i, (k, n, r, ci, c) in enumerate(rows):
                x, y = (i % 3) * (2 * W + 6), (i // 3) * (H + Lh)
                d.text((x + 2, y), f"{i} {n[:-5]} f{r[1]:.2f}", fill=(255, 255, 0))
                img.paste(thumb(f"ccC_{h}", f"{ci:03d}").resize((W, H)), (x, y + Lh))
                img.paste(thumb(f"ccF_{v}", f"{k:03d}").resize((W, H)), (x + W, y + Lh))
            img.save(os.path.join(HERE, "grids", f"grid_{v}.png"))
    with open(os.path.join(HERE, "cand.tsv"), "w") as out:
        for v, h, rows in rows_all:
            out.write(f"{v}\t{h}\t{len(rows)}\t{' '.join(r[1] for r in rows)}\n")
            print(f"{v:20s} {len(rows):3d} " + " ".join(f"{i}:{r[1][5:-5]}" for i, r in enumerate(rows)))


def pair(only=None):
    """ccP_<venue> (flag_<host> order) vs ccC_<host> (same order, same song times): venue flat
    >= .95 and control < .90 -> candidate; grid pairs (control | venue) + the forced-pass frame."""
    out = open(os.path.join(HERE, "pair.tsv"), "w")
    for v, h in VEN.items():
        if only and v not in only:
            continue
        ctag, off = f"ccC2_{h}", 4   # padded control: 4 throwaway frames first
        sp, cs = scores(f"ccP_{v}"), scores(ctag)
        if sp is None or cs is None:
            continue
        L = logs()
        cl = names(f"flag_{h}.txt")
        lst = names(f"list_{h}.txt")
        rows = []
        for i, n in enumerate(cl):
            r, c = sp.get(f"{i:03d}"), cs.get(f"{i + off:03d}")
            if r and c and r[1] >= .95 and c[1] < .90:
                if cur_at(L[ctag], c[0]) != n:
                    print(f"  control not on {n} ({v})")
                rows.append((i, n, r, c))
        out.write(f"{v}\t{h}\t{len(rows)}\t{' '.join(r[1] for r in rows)}\n")
        print(f"{v:20s} {len(rows):3d} " + " ".join(f"{j}:{r[1][5:-5]}" for j, r in enumerate(rows)))
        if not rows:
            continue
        W, H, Lh = 200, 112, 12
        R = (len(rows) + 1) // 2
        img = Image.new("RGB", (2 * (3 * W + 6), R * (H + Lh)), (30, 30, 30))
        d = ImageDraw.Draw(img)
        for j, (i, n, r, c) in enumerate(rows):
            x, y = (j % 2) * (3 * W + 6), (j // 2) * (H + Lh)
            d.text((x + 2, y), f"{j} {n[:-5]} f{r[1]:.2f}", fill=(255, 255, 0))
            img.paste(thumb(ctag, f"{i + off:03d}").resize((W, H)), (x, y + Lh))
            img.paste(thumb(f"ccP_{v}", f"{i:03d}").resize((W, H)), (x + W, y + Lh))
            img.paste(thumb(f"ccF_{v}", f"{lst.index(n):03d}").resize((W, H)), (x + 2 * W, y + Lh))
        img.save(os.path.join(HERE, "grids", f"pair_{v}.png"))


def mflag():
    for v, h in VEN.items():
        sc = scores(f"ccM_{v}")
        if sc is None:
            continue
        lst = names(f"multi_{h}.txt")
        solid, black = [], []
        for k, n in enumerate(lst):
            fr = [sc.get(f"{k:03d}{s}") for s in "abc"]
            fr = [x for x in fr if x]
            if any(f >= .95 and d < .5 for _, f, d in fr):
                solid.append(n)
            elif fr and all(f >= .95 for _, f, d in fr):
                black.append(n)
        print(f"{v}\tsolid {solid}\tall-black {black}")


if __name__ == "__main__":
    os.makedirs(os.path.join(HERE, "grids"), exist_ok=True)
    {"flag": flag, "cand": lambda: cand(sys.argv[2:] or None), "mflag": mflag, "pair": lambda: pair(sys.argv[2:] or None)}[sys.argv[1]]()

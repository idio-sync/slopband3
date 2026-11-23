"""Which Rock Band 2 clothes Rock Band 3 (and Deluxe) lack, and how each could be brought over.

usage: clothes_survey.py <listings dir: rb2_ark.txt rb3_ark.txt dx_ark.txt> <extract root> [--json out.json]

For each RB2 outfit item with no RB3/Deluxe item of the same normalized name:
  design  -- RB3 has the same base garment (name before the first '_') for that gender and category,
             and the RB2 item's own textures (named after the item) are its only new data:
             RB3's garment with RB2's design textures swapped in.
  garment -- RB3 has no garment of that base: the RB2 model itself would have to come over.
"""
import collections
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import charoverlap  # noqa: E402
import miloinfo  # noqa: E402


def objects(path):
    _, d = miloinfo.decompress(open(path, "rb").read())
    r = miloinfo.R(d)
    r.u32()
    r.s(), r.s()
    r.u32(), r.u32()
    n = r.u32()
    return [(r.s(), r.s()) for _ in range(n)]


def old_items_g(ps):
    items = collections.defaultdict(set)   # (gender, category) -> names
    for p in ps:
        m = re.fullmatch(r"char/(male|female)/outfits/(\w+)/gen/(\w+)\.milo_xbox", p)
        if m:
            items[(m.group(1), m.group(2))].add(m.group(3))
    return items


def rb3_items_g(ps):
    items = collections.defaultdict(set)
    for p in ps:
        m = re.fullmatch(r"char/main/(\w+)/(male|female)/gen/(\w+)\.milo_xbox", p)
        if m:
            items[(m.group(2), m.group(1))].add(m.group(3))
    return items


def main():
    lst, ext = sys.argv[1], sys.argv[2]
    rb3 = rb3_items_g(charoverlap.paths(os.path.join(lst, "rb3_ark.txt")))
    dx = rb3_items_g(charoverlap.paths(os.path.join(lst, "dx_ark.txt")))
    have = collections.defaultdict(set)
    for src in (rb3, dx):
        for k, v in src.items():
            have[k] |= v
    have_norm = {charoverlap.norm(n) for v in have.values() for n in v}
    rb2 = old_items_g(charoverlap.paths(os.path.join(lst, "rb2_ark.txt")))
    rows = []
    for (g, cat), names in sorted(rb2.items()):
        for n in sorted(names):
            if charoverlap.norm(n) in have_norm:
                continue
            base = n.split("_")[0]
            same = sorted(i for i in have[(g, cat)] if i.split("_")[0] == base and i != n)
            path = os.path.join(ext, "x_rb2", "char", g, "outfits", cat, "gen", n + ".milo_xbox")
            objs = objects(path) if os.path.exists(path) else []
            design = n.split("_", 1)[1] if "_" in n else ""
            own = [o for t, o in objs if t == "Tex" and design and design in o]
            kind = "design" if same and own else ("garment" if not same else "other")
            rows.append(dict(gender=g, cat=cat, item=n, kind=kind, rb3_same_base=same[:4],
                             own_tex=own, objs=[f"{t}:{o}" for t, o in objs]))
    c = collections.Counter((r["cat"], r["kind"]) for r in rows)
    cats = sorted({r["cat"] for r in rows})
    print(f"{len(rows)} RB2 items not in RB3/Deluxe")
    for cat in cats:
        print(f"  {cat:12s} " + "  ".join(f"{k} {c[(cat, k)]:3d}" for k in ("design", "garment", "other")))
    if "--json" in sys.argv:
        json.dump(rows, open(sys.argv[sys.argv.index("--json") + 1], "w"), indent=1)


if __name__ == "__main__":
    main()

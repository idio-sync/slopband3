"""How many of RB2's non-top clothing items (hair, hats, gloves, shoes, trousers, accessories)
Rock Band 3 and Deluxe genuinely lack.

usage: nontorso_survey.py <listings dir> <extract root>
For each RB2 item with no same-named RB3/Deluxe item (charoverlap.norm):
  renamed  -- an RB3/Deluxe item of that category whose name holds the same words (capes were
              capepointy_silk in RB2, capepointymale_silk in RB3)
  design   -- RB3 has the same garment (name before '_') with other designs: a texture swap
  new      -- neither: new geometry
Per-head copies (RB2's head_N_ prefix) count once.
"""
import collections
import difflib
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import charoverlap  # noqa: E402
import clothes_survey  # noqa: E402

SKIP = {"torso", "heads", "eyes", "lips"}   # tops done; RB3 faces are sliders


def words(n):
    n = charoverlap.norm(n)
    n = re.sub(r"(male|female)", "", n)
    return {w for w in re.split(r"[_\d]+", n) if len(w) > 2}


def main():
    lst = sys.argv[1]
    rb2 = clothes_survey.old_items_g(charoverlap.paths(os.path.join(lst, "rb2_ark.txt")))
    have = collections.defaultdict(set)
    for f in ("rb3_ark.txt", "dx_ark.txt"):
        for k, v in clothes_survey.rb3_items_g(charoverlap.paths(os.path.join(lst, f))).items():
            have[k[1]] |= v                     # by category, either gender
    have_norm = {charoverlap.norm(n) for v in have.values() for n in v}
    out = collections.defaultdict(lambda: collections.defaultdict(list))
    seen = set()
    for (g, cat), names in sorted(rb2.items()):
        if cat in SKIP:
            continue
        for item in sorted(names):
            key = (cat, charoverlap.norm(item))
            if key[1] in have_norm or key in seen:
                continue
            seen.add(key)
            w = words(item)
            rb3cat = have.get(cat, set())
            ren = [n for n in rb3cat if w and w <= words(n)]
            if not ren:
                close = difflib.get_close_matches(charoverlap.norm(item), [charoverlap.norm(n) for n in rb3cat], 1, 0.88)
                ren = close
            base = charoverlap.norm(item).split("_")[0]
            same = [n for n in rb3cat if charoverlap.norm(n).split("_")[0] == base]
            kind = "renamed" if ren else ("design" if same else "new")
            out[cat][kind].append((g, item, (ren or same)[:2]))
    for cat in sorted(out):
        k = out[cat]
        print(f"{cat:10s} " + "  ".join(f"{kind} {len(k[kind]):3d}" for kind in ("renamed", "design", "new")))
    print()
    for cat in sorted(out):
        for kind in ("renamed", "design", "new"):
            for g, item, ex in out[cat][kind]:
                print(f"  {cat:9s} {kind:8s} {g:6s} {item:45s} {' '.join(ex)}")


if __name__ == "__main__":
    main()

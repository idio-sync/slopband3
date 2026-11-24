"""Which RB1/RB2 outfit, instrument and prefab items Rock Band 3 (and Deluxe) already have, by name.

usage: charoverlap.py <listings dir with rb1_ark.txt rb2_ark.txt rb3_ark.txt dx_ark.txt> <extract root>
RB1/RB2 items: char/<gender>/outfits/<category>/gen/<item>.milo_xbox and
char/instruments/<kind>/gen/<item>.milo_xbox; RB3: char/main/<category>/<gender>/gen/<item>.milo_xbox
(instruments: char/main/<kind>/...). Prefabs: RB2 config prefabs.dta / RB1 minimal_prefabs.dta.
"""
import collections
import os
import re
import sys


def paths(f):
    out = []
    for line in open(f, encoding="utf-8", errors="replace"):
        if line.startswith("#") or not line.strip():
            continue
        parts = line.split(None, 3)
        out.append(parts[3].strip() if len(parts) == 4 else parts[-1])
    return out


def old_items(ps):
    items = collections.defaultdict(set)   # (category) -> names
    for p in ps:
        m = re.fullmatch(r"char/(male|female)/outfits/(\w+)/gen/(\w+)\.milo_xbox", p)
        if m:
            items[m.group(2)].add(m.group(3))
            continue
        m = re.fullmatch(r"char/instruments/(\w+)/gen/(\w+)\.milo_xbox", p)
        if m:
            items["inst_" + m.group(1)].add(m.group(2))
    return items


def rb3_items(ps):
    items = collections.defaultdict(set)
    for p in ps:
        m = re.fullmatch(r"char/main/(\w+)/(?:(?:male|female)/)?gen/(\w+)\.milo_xbox", p)
        if m:
            cat = m.group(1)
            if cat in ("guitar", "bass", "drum", "mic", "keyboard"):
                cat = "inst_" + cat
            items[cat].add(m.group(2))
    return items


def norm(name):
    """An item's name without what RB3 renamed: gender and category prefixes, head_N_, _resource."""
    n = name.lower()
    n = re.sub(r"_resource$", "", n)
    n = re.sub(r"^head_\d+_", "", n)
    n = re.sub(r"^(fe)?male_?", "", n)
    for cat in ("hair_", "hands_", "gloves_", "glasses_", "wrist_", "rings_", "earrings_", "piercing_",
                "piercings_", "eyebrows_", "facehair_", "torso_", "legs_", "feet_"):
        if n.startswith(cat):
            n = n[len(cat):]
    n = re.sub(r"^(fe)?male(gloves|glasses|wrist|rings|earrings|piercings?)_", "", n)
    return n


def normalized_report(lst):
    rb3 = rb3_items(paths(os.path.join(lst, "rb3_ark.txt")))
    dx = rb3_items(paths(os.path.join(lst, "dx_ark.txt")))
    have = {norm(n) for v in list(rb3.values()) + list(dx.values()) for n in v}
    rb2 = old_items(paths(os.path.join(lst, "rb2_ark.txt")))
    print("\n## RB2 by normalized name (prefixes/_resource stripped)")
    for cat, names in sorted(rb2.items()):
        miss = sorted(n for n in names if norm(n) not in have)
        print(f"   {cat:16s} {len(names):4d} items, {len(names) - len(miss):4d} in RB3/Deluxe, "
              f"{len(miss):4d} not   e.g. {' '.join(miss[:6])}")


def prefab_names(dta):
    if not os.path.exists(dta):
        return []
    return re.findall(r"^  \((\w+)\s*$", open(dta, encoding="utf-8").read(), re.M)


def main():
    lst, ext = sys.argv[1], sys.argv[2]
    rb3 = rb3_items(paths(os.path.join(lst, "rb3_ark.txt")))
    dx = rb3_items(paths(os.path.join(lst, "dx_ark.txt")))
    all3 = set().union(*rb3.values()) | set().union(*dx.values())
    for g in ("rb1", "rb2"):
        old = old_items(paths(os.path.join(lst, f"{g}_ark.txt")))
        tot = sum(len(v) for v in old.values())
        have = sum(len(v & all3) for v in old.values())
        print(f"\n## {g}: {tot} outfit/instrument items; {have} have a same-named item in RB3/Deluxe")
        for cat, names in sorted(old.items()):
            same = names & all3
            print(f"   {cat:16s} {len(names):4d} items, {len(same):4d} in RB3/Deluxe, {len(names) - len(same):4d} not")
    rb1 = old_items(paths(os.path.join(lst, "rb1_ark.txt")))
    rb2 = old_items(paths(os.path.join(lst, "rb2_ark.txt")))
    a1, a2 = set().union(*rb1.values()), set().union(*rb2.values())
    print(f"\nRB1 items also in RB2: {len(a1 & a2)} of {len(a1)}; RB1-only not in RB3/Deluxe: {len(a1 - a2 - all3)}")
    p2 = prefab_names(os.path.join(ext, "x_rb2", "config", "gen", "prefabs.dta"))
    p1 = prefab_names(os.path.join(ext, "x_rb1", "config", "gen", "minimal_prefabs.dta"))
    print(f"prefab characters: RB2 {len(p2)} ({' '.join(p2[:12])} ...), RB1 minimal {len(p1)} ({' '.join(p1[:8])})")
    normalized_report(lst)


if __name__ == "__main__":
    main()

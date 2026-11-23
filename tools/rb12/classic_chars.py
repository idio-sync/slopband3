"""Rock Band 1/2's stock characters as Rock Band 3 prefab characters (BandCharDesc saves).

usage: classic_chars.py <listings dir (rb3_ark.txt, dx_ark.txt)> <extract root> <game dir> [--report FILE]
                        [--clothes <game>/char/main/classic/clothes.txt]  (the RB2 clothes, clothes.py)
Reads RB2's config/gen/prefabs.dta (103 recipes: outfit item names, colors, skin, height, weight;
the 65 without "rb2" in their name date from Rock Band 1) and writes
<game>/char/main/classic/characters/gen/prefab_classic_<name>, which band3 adds to the game's
characters (src/Hooks/custom_characters.cpp), named by the note ("[RB1] Drummer 7": RB1 or RB2 by which game first had it).
Items map to Rock Band 3's own by name (RB3 renamed some: male_hair_X_resource, X_resource,
head_N_ dropped); an item RB3 hasn't got is swapped for one of the same kind (same name before
the first "_"), else left off, and the report lists each swap. RB2 faces (head_N with its own
eyes and lips) don't exist in RB3, whose face is one head with sliders: each gets a face built
from its head and feature numbers.
"""
import collections
import difflib
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chardesc  # noqa: E402
import charoverlap  # noqa: E402

CATEGORIES = ("eyebrows", "earrings", "facehair", "glasses", "hair", "piercings", "feet", "hands",
              "legs", "rings", "torso", "wrist")
KINDS = ("guitar", "bass", "drum", "mic", "keyboard")
# RB2 items neither RB3 nor the classic clothes have, and the closest RB3 item looked up by hand,
# so the character isn't left bald or bare-handed. Empty since the classic clothes took in RB2's
# own models (garment.py, 2026-11-19): every RB2 item a character wears is RB3's or classic.
STAND_INS = {}
ROLES = {"guitar": "Guitarist", "bass": "Bassist", "drum": "Drummer", "drums": "Drummer",
         "vocals": "Singer", "mic": "Singer"}
# Rock Band 3's face options, as its own and Deluxe's characters use them
FACE = {"shape": 18, "chin": 9, "nose": 18, "eye": 17, "mouth": 12}


def parse_dta(text):
    """Nested lists from .dta text (symbols, numbers, strings)."""
    tokens = re.findall(r'"[^"]*"|\(|\)|[^\s()]+', text)
    stack = [[]]
    for t in tokens:
        if t == "(":
            stack.append([])
        elif t == ")":
            done = stack.pop()
            stack[-1].append(done)
        else:
            if t.startswith('"'):
                stack[-1].append(t[1:-1])
                continue
            try:
                stack[-1].append(int(t))
            except ValueError:
                try:
                    stack[-1].append(float(t))
                except ValueError:
                    stack[-1].append(t)
    return stack[0]


def field(entry, key):
    for x in entry[1:]:
        if isinstance(x, list) and x and x[0] == key:
            return x[1:]
    return None


def rb3_catalog(lst):
    """(category, gender or None) -> set of RB3/Deluxe item names."""
    cat = collections.defaultdict(set)
    for g in ("rb3", "dx"):
        for p in charoverlap.paths(os.path.join(lst, f"{g}_ark.txt")):
            m = re.fullmatch(r"char/main/(\w+)/(?:(male|female)/)?gen/(\w+)\.milo_xbox", p)
            if m:
                cat[(m.group(1), m.group(2))].add(m.group(3))
    return cat


def number(name, default=0):
    m = re.search(r"(\d+)", name or "")
    return int(m.group(1)) if m else default


class Mapper:
    def __init__(self, catalog):
        self.catalog = catalog
        self.swaps = collections.Counter()
        self.missing = collections.Counter()
        self.exact = 0

    def items(self, category, gender):
        names = self.catalog.get((category, gender), set()) | self.catalog.get((category, None), set())
        if category == "drum":
            # a kit has a scene per venue size (MakeInstrumentPath adds it); characters name the kit
            names = {re.sub(r"_(arena|big_club|small_club|festival|video|theater)$", "", n) for n in names}
        return sorted(names)

    def find(self, category, gender, name):
        if not name or name in ("none", "null"):
            return ""
        have = self.items(category, gender)
        if name in have:
            self.exact += 1
            return name
        by_norm = {charoverlap.norm(h): h for h in have}
        n = charoverlap.norm(name)
        if n in by_norm:
            self.exact += 1
            return by_norm[n]
        if name in STAND_INS and STAND_INS[name] in have:
            self.swaps[(category, name, STAND_INS[name])] += 1
            return STAND_INS[name]
        if category == "feet" and "barefeet" in n:
            hit = [h for h in have if h.endswith("feet_naked")]
            if hit:
                self.exact += 1
                return hit[0]
        if category == "hands" and n in ("naked", ""):
            hit = [h for h in have if h.endswith("naked")]
            if hit:
                self.exact += 1
                return hit[0]
        # the same words in another order or shortened: RB3's hats are hat_<hat>_<hair>
        # (ladylayered_cowboyhat -> female_hat_cowboyhat_ladylayered_resource)
        words = [w for w in n.split("_") if w and w != "hat"]

        def covers(h):
            hw = [w for w in charoverlap.norm(h).split("_") if w and w not in ("hat", "hands", "gloves")]
            return all(any(a.startswith(b) or b.startswith(a) for b in hw) for a in words)

        hatted = re.search(r"hat|cap|helm|visor|fedora|tam|beret|bandann?a|veil|headdress", n)
        token_hits = [h for h in have if covers(h) and (hatted or "_hat_" not in h)]
        if token_hits:
            best = min(token_hits, key=len)
            self.swaps[(category, name, best)] += 1
            return best
        # renamed past the prefixes (malegloves_bandaged -> male_hands_bandage_wrap)
        close = difflib.get_close_matches(n, list(by_norm), n=1, cutoff=0.75)
        if close:
            self.swaps[(category, name, by_norm[close[0]])] += 1
            return by_norm[close[0]]
        stem = n.split("_")[0]
        alike = [h for h in have if charoverlap.norm(h).split("_")[0] == stem]
        if alike:
            self.swaps[(category, name, alike[0])] += 1
            return alike[0]
        self.missing[(category, name)] += 1
        return ""


def build(entry, mapper, number_in_role, source="RB2"):
    name = entry[0]
    gender = field(entry, "gender")[0]
    outfit = {x[0]: (x[1], x[2][1:] if len(x) > 2 and isinstance(x[2], list) else [0, 0])
              for x in field(entry, "outfit") or []}
    role = ROLES.get((field(entry, "instrument") or ["guitar"])[0], "Musician")
    head_n = number(outfit.get("heads", ("head_1",))[0], 1)
    eyes_n = number((outfit.get("eyes", ("",))[0] or "").split("eyes")[-1], 0)
    lips_n = number((outfit.get("lips", ("",))[0] or "").split("lips")[-1], 0)
    eyebrow_items = [i for i in mapper.items("eyebrows", gender) if gender in i] or mapper.items("eyebrows", gender)
    d = {
        "note": f"[{source}] {role} {number_in_role}",
        "prefab": f"prefab_classic_{name}",
        "gender": gender,
        "skin_color": min(max(int((field(entry, "skin_color_index") or [0])[0]), 0), 6),
        "head": {
            "hide": False, "eye_color": int((field(entry, "eye_color_index") or [0])[0]) % 10,
            "shape": (head_n - 1) % FACE["shape"], "chin": (head_n + eyes_n) % FACE["chin"],
            "chin_width": 0.5, "chin_height": 1.0, "jaw_width": 0.5, "jaw_height": 0.5,
            "nose": (head_n * 3 + lips_n) % FACE["nose"], "nose_width": 0.5, "nose_height": 0.5,
            "eye": eyes_n % FACE["eye"], "eye_separation": 0.5, "eye_height": 1.0, "eye_rotation": 0.5,
            "mouth": lips_n % FACE["mouth"], "mouth_width": 0.5, "mouth_height": 1.0,
            "brow_separation": 0.5, "brow_height": 0.3,
        },
        "outfit": {},
        "height": float((field(entry, "height") or [0.5])[0]),
        "weight": float((field(entry, "weight") or [0.5])[0]),
        "muscle": 0.5,
        "instruments": {},
        "patches": [],
    }
    brow_color = int((field(entry, "eyebrow_color_index") or [0])[0])
    d["outfit"]["eyebrows"] = (eyebrow_items[head_n % len(eyebrow_items)] if eyebrow_items else "",
                               [brow_color, 0, 0])
    for cat in CATEGORIES[1:]:
        item, colors = outfit.get(cat, ("", [0, 0]))
        mapped = mapper.find(cat, gender, item)
        d["outfit"][cat] = (mapped, [int(colors[0]) if colors else 0, int(colors[1]) if len(colors) > 1 else 0, 0])
    for kind in KINDS:
        item, colors = outfit.get(kind, ("", [0, 0]))
        mapped = mapper.find(kind, None, item) if kind != "keyboard" else ""
        if not mapped:
            defaults = {"guitar": "51squier_paint", "bass": "precision01_paint", "drum": "ludclassic_diamond",
                        "mic": "beta57_resource", "keyboard": "m50_resource"}
            mapped = defaults[kind]
        d["instruments"][kind] = (mapped, [int(colors[0]) if colors else 0, int(colors[1]) if len(colors) > 1 else 0, 0])
    return d


def rb1_prefabs(ext):
    """The stock characters Rock Band 1 already had: the names in its config/gen/characters.dtb
    (prefab ...) list (RB1 names none of them; the shown name is "[RB1] <Role> N", else "[RB2]")."""
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
    import read_game_config as rgc
    tree = rgc.parse_dtb(rgc.decrypt(open(os.path.join(ext, "x_rb1", "config", "gen", "characters.dtb"), "rb").read()))
    for node in tree:
        if isinstance(node, list) and node and node[0] == "prefab":
            return {n[0] for n in node[1:] if isinstance(n, list) and n}
    sys.exit("RB1's characters.dtb has no prefab list")


def main():
    lst, ext, game = sys.argv[1:4]
    report = sys.argv[sys.argv.index("--report") + 1] if "--report" in sys.argv else None
    recipes = parse_dta(open(os.path.join(ext, "x_rb2", "config", "gen", "prefabs.dta"), encoding="utf-8").read())
    entries = [e for e in recipes[0][1:] if isinstance(e, list)]
    catalog = rb3_catalog(lst)
    if "--clothes" in sys.argv:
        # the classic clothes (clothes.py) go in under their RB2 names, so a recipe's item is
        # found as itself: item, gender, catalogue type (bandanas are kept with facehair)
        folder = {"bandana": "facehair", "hat": "hair"}
        path = sys.argv[sys.argv.index("--clothes") + 1]
        for line in open(path, encoding="utf-8"):
            f = line.rstrip("\n").split("\t")
            if len(f) >= 5 and not line.startswith("#"):
                catalog[(folder.get(f[2], f[2]), f[1])].add(f[0])
    mapper = Mapper(catalog)
    out = os.path.join(game, "char", "main", "classic", "characters", "gen")
    os.makedirs(out, exist_ok=True)
    per_role = collections.Counter()
    made = []
    rb1 = rb1_prefabs(ext)
    for e in entries:
        if not field(e, "outfit"):
            # drum18/19, guitar35/36: Harmonix's memory-test characters, whose outfit is the
            # RAM_MALE / RAM_FEMALE macro (heaviest items, defined only under an #ifdef in
            # characters.dta) and which no prefab_groups entry uses; built, they were a
            # floating head
            print(f"{e[0]}: no outfit (a RAM test character), left out")
            continue
        role = ROLES.get((field(e, "instrument") or ["guitar"])[0], "Musician")
        source = "RB1" if e[0] in rb1 else "RB2"
        per_role[(source, role)] += 1
        d = build(e, mapper, per_role[(source, role)], source)
        open(os.path.join(out, d["prefab"]), "wb").write(chardesc.write(d))
        made.append((d["prefab"], d["note"], d["gender"]))
    print(f"{len(made)} characters in {out}; items mapped {mapper.exact}, swapped "
          f"{sum(mapper.swaps.values())}, left off {sum(mapper.missing.values())}")
    print("by role:", dict(per_role))
    if report:
        with open(report, "w") as f:
            json.dump({"characters": made,
                       "swaps": [[c, a, b, n] for (c, a, b), n in mapper.swaps.most_common()],
                       "left_off": [[c, a, n] for (c, a), n in mapper.missing.most_common()]}, f, indent=1)


if __name__ == "__main__":
    main()

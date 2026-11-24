"""Names, genders, portraits and character descriptions for Guitar Hero World Tour talents in band3.

The GHWT counterpart of tools/gh3/gh3_meta.py (whose portrait encoder it uses, with tools/gh2's
BandCharDesc and RndBitmap writers). Per talent, under <game dir>:

  char/main/custom/characters/gen/prefab_ghwt_<talent>.bmp_xbox   portrait (band3)
  char/prefab/images/gen/prefab_ghwt_<talent>_keep.bmp_xbox       portrait (Rock Band 3 Deluxe)
  char/main/custom/characters/gen/prefab_ghwt_<talent>            BandCharDesc, head hidden
  char/main/custom/characters/names_ghwt.txt                      "[GHWT] Name"

Talent models have no magazine photo of their own, so the portrait is the model rendered from
the front on RB3's rest skeleton (dropin.py).
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "gh3"))
sys.path.insert(0, os.path.join(HERE, "..", "gh2"))
import gh2_meta as gm  # noqa: E402
import gh3_meta  # noqa: E402
import wtskel  # noqa: E402

TAG = "GHWT"
PREFAB = "prefab_ghwt_{}"
NAMES_FILE = "names_ghwt.txt"
WORK = r"C:\Users\Virtual\Desktop\rb-imports\ghwt-work"
EXTRACT = r"C:\Users\Virtual\Desktop\rb-imports\extract\x_ghwt"

# talent (MODELS/TALENT/<name>.skin.xen, lower case) -> name shown. Deluxe already ships an Ozzy
# ("Ozzy"), so ours carries the tag.
NAMES = {
    "ozzy": "[GHWT] Ozzy",
    "billy": "[GHWT] Billy Corgan",
    "hayleywilliams": "[GHWT] Hayley Williams",
    "jimi": "[GHWT] Jimi Hendrix",
    "rockbot": "[GHWT] Rockbot",
    "skeleton": "[GHWT] Skeleton",
    "sting": "[GHWT] Sting",
    "tednugent": "[GHWT] Ted Nugent",
    "travisbarker": "[GHWT] Travis Barker",
    "zakkwylde": "[GHWT] Zakk Wylde",
}
ROSTER = list(NAMES)
FEMALE = {"hayleywilliams"}   # car_rocker_full_body.qb's is_female


def gender(talent):
    return "female" if talent.lower() in FEMALE else "male"


def row(talent):
    t = talent.lower()
    if t not in wtskel.TALENT_SKELETON:
        raise KeyError(f"not a GHWT talent: {talent}")
    return {"talent": t, "dir": t, "prefab": PREFAB.format(t), "name": NAMES[t], "gender": gender(t)}


def write_desc(r, game):
    custom = os.path.join(game, "char", "main", "custom", "characters")
    gm.write(os.path.join(custom, "gen", r["prefab"]), gm.chardesc(r["prefab"], r["gender"]))


def write_portrait(r, game, rgba):
    """rgba: a 256x512 picture (gh3_meta.portrait_from_rgba encodes both portraits)."""
    mine, dx = gh3_meta.portrait_from_rgba(rgba)
    gm.write(os.path.join(game, "char", "main", "custom", "characters", "gen", r["prefab"] + ".bmp_xbox"), mine)
    gm.write(os.path.join(game, "char", "prefab", "images", "gen", r["prefab"] + "_keep.bmp_xbox"), dx)


def write_names(rows, game):
    gh3_meta.NAMES_FILE = NAMES_FILE
    gh3_meta.write_names(os.path.join(game, "char", "main", "custom", "characters", NAMES_FILE), rows)

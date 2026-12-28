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

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

WORK = rb_imports.path(r"ghwt-work")
EXTRACT = rb_imports.path(r"extract\x_ghwt")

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

# Create-A-Rocker presets (story characters; tools/ghwt/carbuild.py): slug -> (preset name in
# guitar_band_preset_profiles.qb, name shown: the preset's own `fullname` string from qs.pak,
# female). The four band members (drummer, bassist, Guitarist, singer) carry GHWT's names for
# them; "Nick" is the Best Buy kid preset, Johnny Viper Thorne the 2008 Rock Icon contest winner.
STORY = {
    "axel": ("axel", "[GHWT] Axel Steel", False),
    "casey": ("Casey", "[GHWT] Casey Lynch", True),
    "izzy": ("Izzy", "[GHWT] Izzy Sparks", False),
    "judy": ("judy", "[GHWT] Judy Nails", True),
    "johnny": ("Johnny", "[GHWT] Johnny Napalm", False),
    "lars": ("Lars", "[GHWT] Lars Umlaut", False),
    "midori": ("Midori", "[GHWT] Midori", True),
    "clive": ("Clive", "[GHWT] Clive Winston", False),
    "pandora": ("Pandora", "[GHWT] Pandora", True),
    "eddie": ("Eddie", "[GHWT] Eddie Knox", False),
    "matty": ("drummer", "[GHWT] Matty Cannz", False),
    "shirley": ("bassist", "[GHWT] Shirley Crowley", True),
    "marcus": ("Guitarist", "[GHWT] Marcus Fretshreder", False),
    "riki": ("singer", "[GHWT] Riki Lee", False),
    "nick": ("NickArnold", "[GHWT] Nick", False),
    "aaron": ("Aaron Steele", "[GHWT] Aaron Steele", False),
    "rina": ("Rina", "[GHWT] Rina", True),
    "viper": ("GH4_CAR_Winner", "[GHWT] Johnny Viper Thorne", False),
}
STORY_ROSTER = list(STORY)
# carbuild --face per character (default nomouth: the sliders that don't move or tear the lips)
STORY_FACE = {}
# hair physics (dropin --hair auto): the story characters whose back/side strands simulate by
# gh3gltf's hair rules (GHWT_FORMAT_NOTES.md, "Story characters' hair physics"); the rest rigid
STORY_HAIR = {"axel", "marcus", "izzy", "viper", "riki", "casey", "rina"}


def is_story(name):
    return name.lower() in STORY


def gender(talent):
    t = talent.lower()
    if t in STORY:
        return "female" if STORY[t][2] else "male"
    return "female" if t in FEMALE else "male"


def row(talent, game="ghwt"):
    t = talent.lower()
    if game != "ghwt":
        import games
        g = games.GAMES[game]
        if t not in g.talents:
            raise KeyError(f"not a {g.tag} talent: {talent}")
        name, skel, gen = g.talents[t]
        return {"talent": t, "dir": t, "prefab": g.prefab(t), "name": name, "gender": gen,
                "game": game, "skeleton": skel, "names_cache": g.names_cache}
    if t in STORY:
        return {"talent": t, "dir": t, "prefab": PREFAB.format(t), "name": STORY[t][1], "gender": gender(t),
                "preset": STORY[t][0], "story": True}
    if t not in wtskel.TALENT_SKELETON:
        raise KeyError(f"not a GHWT talent or story character: {talent}")
    return {"talent": t, "dir": t, "prefab": PREFAB.format(t), "name": NAMES[t], "gender": gender(t)}


def write_desc(r, game):
    custom = os.path.join(game, "char", "main", "custom", "characters")
    gm.write(os.path.join(custom, "gen", r["prefab"]), gm.chardesc(r["prefab"], r["gender"]))


def write_portrait(r, game, rgba):
    """rgba: a 256x512 picture (gh3_meta.portrait_from_rgba encodes both portraits)."""
    mine, dx = gh3_meta.portrait_from_rgba(rgba)
    gm.write(os.path.join(game, "char", "main", "custom", "characters", "gen", r["prefab"] + ".bmp_xbox"), mine)
    gm.write(os.path.join(game, "char", "prefab", "images", "gen", r["prefab"] + "_keep.bmp_xbox"), dx)


def write_names(rows, game, names_file=NAMES_FILE):
    gh3_meta.NAMES_FILE = names_file
    gh3_meta.write_names(os.path.join(game, "char", "main", "custom", "characters", names_file), rows)

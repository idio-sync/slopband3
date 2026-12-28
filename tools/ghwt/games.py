"""The Guitar Hero games tools/ghwt converts: World Tour itself, Guitar Hero: Metallica and
Guitar Hero: Van Halen on World Tour's engine, and (family "gh5") Guitar Hero 5, Warriors of Rock
and Band Hero on Guitar Hero 5's (GH5_FORMAT_NOTES.md).

usage: python -I games.py extract <ghm|ghvh|gh5|ghwor|bh>  (the disc's paks + the talent models unpacked)
       python -I games.py unpack <game>                    (only the unpacking, from an extract)
       python -I games.py list                             (every game's roster)

Guitar Hero 5's family keeps every character in DATA/PAK/ARCHIVE/cas_pieces (g5pak.py);
`unpack_g5` writes the whole-body models (models/gh_rockers, models/talent) to the same
MODELS/TALENT place and the rocker skeletons to DATA/COMPRESSED/SKELETONS, so the rest of the
pipeline reads them as World Tour's talents.

Metallica and Van Halen keep World Tour's formats (GHWT_FORMAT_NOTES.md, "Metallica and Van
Halen") with three differences the readers handle: the talent models live inside
DATA/PAK/CAS/cas_full_parts.pak.xen (each entry "GZ"-compressed, chnk.gunzip) instead of loose
MODELS/TALENT files; the sMesh header is 0x90 bytes (wtskin.smesh_layout); and a few new shader
templates (ghwtgltf.TEMPLATE_SKIN_N2, TEMPLATE_ENV_5). `extract` writes the talents where
World Tour keeps them (<extract>/DATA/COMPRESSED/MODELS/TALENT/<name>.skin.xen + .tex.xen), so
ghwtgltf.py and dropin.py read every game the same way.

Names: the default outfit by full name, the others by first name and look (Classic = the
1980s outfits, Zombie = the `_ZomB` monster versions, Vintage = Van Halen's `_Alt`), all within
the ~25 characters Deluxe's Characters list shows.

Talents (car_rocker_full_body.qb's CAS_Full_Body: mesh, skeleton): one entry per mesh with the
first skeleton the game pairs it with. The `_2` skeletons (James_2, LarsU_2, Lemmy_2, ...) are
the same rocker with other accessory/face bones for a second slot; not needed for Rock Band 3.
Left out: the Van Halen "drill" outfits (Eddie/Wolfgang holding a cordless drill: a prop
model with non-character shaders), GH_VH_David (Van Halen's "DLR" entry on the plain
GH_Rocker_Male skeleton: a bare body in underwear, no head or hair) and BoneMan_Female (a debug
figure, as in GH3).

Hair: several Van Halen hair textures are grey and tinted brown by the hair shader's diffuse
colour (ps[1]; vintage Eddie 0.27/0.18/0.12, Wolfgang's alternate 0.37/0.26/0.21). matlight
carries that colour into the milo's Mat, so they are brown in game; tools/gh2/render.py's
previews don't apply it and show them grey.
"""
import os
import sys
from dataclasses import dataclass, field

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "gh3"))

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

RB_IMPORTS = rb_imports.root()


@dataclass
class Game:
    key: str
    tag: str
    god: str
    talents: dict = field(default_factory=dict)   # file stem -> (name shown, skeleton, gender)
    family: str = "wt"       # "wt": World Tour's engine; "gh5": Guitar Hero 5's (g5pak archives)
    work_dir: str = ""       # default rb-imports\<key>-work
    curated: tuple = ()      # dropin.py's `curated` group (empty: the whole roster)
    # dropin.py --panels auto: ghwtgltf keywords for every talent of the game (`panels_default`)
    # and per talent (`panels`, replacing the default)
    panels_default: dict = field(default_factory=dict)
    panels: dict = field(default_factory=dict)
    # dropin.py --hair auto / content_import: talents whose hanging hair strands simulate cleanly
    # (verified with tools/ghcheck/clothsim.py); the rest stay rigid
    hair_auto: tuple = ()

    @property
    def work(self):
        return self.work_dir or os.path.join(RB_IMPORTS, f"{self.key}-work")

    @property
    def extract_dir(self):
        return os.path.join(RB_IMPORTS, "extract", f"x_{self.key}")

    @property
    def names_cache(self):
        return os.path.join(self.work, f"{self.key}_names.txt")

    @property
    def names_file(self):
        return f"names_{self.key}.txt"

    def prefab(self, stem):
        return f"prefab_{self.key}_{stem}"


GHM = Game("ghm", "GHM",
           os.path.join(RB_IMPORTS, "Guitar Hero Metallica", "41560830", "00007000", "C391346EB8AC5F62A66A.data"), {
               "jameshetfield": ("[GHM] James Hetfield", "GH_Rocker_Male_James", "male"),
               "jameshetfield_alt": ("[GHM] James (Classic)", "GH_Rocker_Male_James_ALT", "male"),
               "jameshetfield_zomb": ("[GHM] James (Zombie)", "GH_Rocker_Male_James", "male"),
               "kirkhammett": ("[GHM] Kirk Hammett", "GH_Rocker_Male_Kirk", "male"),
               "kirkhammett_alt": ("[GHM] Kirk (Classic)", "GH_Rocker_Male_Kirk_Alt", "male"),
               "kirkhammett_zomb": ("[GHM] Kirk (Zombie)", "GH_Rocker_Male_Kirk_ZomB", "male"),
               "robtrujillo": ("[GHM] Robert Trujillo", "GH_Rocker_Male_Rob", "male"),
               "robtrujillo_alt": ("[GHM] Robert (Classic)", "GH_Rocker_Male_Rob_ALT", "male"),
               "robtrujillo_zomb": ("[GHM] Robert (Zombie)", "GH_Rocker_Male_Rob", "male"),
               "larsulrich": ("[GHM] Lars Ulrich", "GH_Rocker_Male_LarsUlrich", "male"),
               "larsulrich_alt": ("[GHM] Lars (Classic)", "GH_Rocker_Male_LarsU_ALT", "male"),
               "larsulrich_zomb": ("[GHM] Lars (Zombie)", "GH_Rocker_Male_LarsUlrich", "male"),
               "lemmykilmister": ("[GHM] Lemmy", "GH_Rocker_Male_Lemmy", "male"),
               "kingdiamond": ("[GHM] King Diamond", "GH_Rocker_Male_KingD", "male"),
               "zachharmon": ("[GHM] Zach Harmon", "GH_Rocker_Male_ZachHarmon", "male"),
               "zachharmon_alt": ("[GHM] Zach Harmon (Camo)", "GH_Rocker_Male_ZachHarmon", "male"),
           })

GHVH = Game("ghvh", "GHVH",
            os.path.join(RB_IMPORTS, "Guitar Hero Van Halen", "4156083D", "00007000", "F4DA4AFDDDB2919D3271.data"), {
                "eddie_van_halen": ("[GHVH] Eddie Van Halen", "GH_Rocker_Male_EddieVH", "male"),
                "eddie_van_halen_alt": ("[GHVH] Eddie (Vintage)", "GH_Rocker_Male_EddieAlt", "male"),
                "alex_van_halen": ("[GHVH] Alex Van Halen", "GH_Rocker_Male_AlexVH", "male"),
                "alex_van_halen_alt": ("[GHVH] Alex (Vintage)", "GH_Rocker_Male_AlexAlt", "male"),
                "david_lee_roth": ("[GHVH] David Lee Roth", "GH_Rocker_Male_DLR", "male"),
                "david_lee_roth_alt": ("[GHVH] David (Vintage)", "GH_Rocker_Male_DLRAlt", "male"),
                "wolf_van_halen": ("[GHVH] Wolfgang Van Halen", "GH_Rocker_Male_WolfVH", "male"),
                "wolf_van_halen_alt": ("[GHVH] Wolfgang (Alt)", "GH_Rocker_Male_WolfAlt", "male"),
            })

GH5_WORK = os.path.join(RB_IMPORTS, "gh5-work")


def _outfits(tag, people, outfits):
    """{stem: (name, skeleton, gender)} for the story characters' whole-body outfits: the first
    listed outfit by full name, the others by first name and the game's own outfit name."""
    out = {}
    for who, (full, female) in people.items():
        for i, (n, title) in enumerate(outfits[who]):
            stem = f"{who}_{n}"
            name = f"[{tag}] {full}" if i == 0 else f"[{tag}] {full.split()[0]} ({title})"
            out[stem] = (name, f"GH_Rocker_{who.capitalize()}_{n}", "female" if female else "male")
    return out


# Guitar Hero 5's story characters (car_rocker_full_body.qb's CAS_Full_Body: desc_id, mesh,
# skeleton, is_female; the outfit names are each entry's frontend_desc string in qs.pak)
GH5_PEOPLE = {"axel": ("Axel Steel", False), "casey": ("Casey Lynch", True), "clive": ("Clive Winston", False),
              "eddie": ("Eddie Knox", False), "izzy": ("Izzy Sparks", False), "johnny": ("Johnny Napalm", False),
              "judy": ("Judy Nails", True), "lars": ("Lars Umlaut", False), "pandora": ("Pandora", True)}
GH5_OUTFITS = {
    "axel": [(1, "Stormbringer"), (2, "Shoulder Blades"), (3, "Hog Wild"), (4, "Battlescar")],
    "casey": [(1, "Sharp Shooter"), (2, "Flying Trapeze"), (3, "Monochrome Maiden"), (4, "Daredevil")],
    "clive": [(1, "Slick Rags"), (2, "The Persuader"), (3, "Sugar Daddy"), (4, "Deer Scout")],
    "eddie": [(1, "On Lockdown"), (2, "Casual Wednesday"), (3, "Sueded Spade"), (4, "The Cruiser")],
    "izzy": [(1, "Glam Tease"), (2, "The Impresario"), (3, "Stiki"), (4, "Sideshow")],
    "johnny": [(1, "Klobber"), (2, "Suburban Snot Punk"), (3, "Generation Zzyzx"), (4, "1976")],
    "judy": [(1, "Big Knee Pin"), (2, "Mall Chic"), (3, "Combat Girl"), (4, "The Riot Starts Here")],
    "lars": [(1, "Tundra Beast"), (2, "Grendel"), (3, "Soldier of Faroe"), (4, "Valhalla Battledress")],
    "pandora": [(1, "Ringmistress"), (2, "Gretel"), (3, "Strapped"), (4, "State of Fluxus")],
}

GH5 = Game("gh5", "GH5",
           os.path.join(RB_IMPORTS, "Guitar Hero 5", "41560840", "00007000", "917C62C97DEC2E704F71.data"), {
               "johnnycash_1": ("[GH5] Johnny Cash", "GH_Rocker_JohnnyCash_1", "male"),
               "santana_1": ("[GH5] Carlos Santana", "GH_Rocker_Santana_1", "male"),
               "m_bellamy": ("[GH5] Matt Bellamy", "GH_Rocker_M_Bellamy_1", "male"),
               "kurtcobain": ("[GH5] Kurt Cobain", "GH_Rocker_Kurt_1", "male"),
               "shirleymanson": ("[GH5] Shirley Manson", "GH_Rocker_ShirleyManson_1", "female"),
               "frankenrocker": ("[GH5] FrankenRocker", "GH_Rocker_FrankenRocker_1", "male"),
               **_outfits("GH5", GH5_PEOPLE, GH5_OUTFITS),
           }, family="gh5", work_dir=os.path.join(GH5_WORK, "gh5"))

# Warriors of Rock: the eight warriors in their street clothes (_1), as warriors (_2) and as
# spirits (_2_ghost: the warrior's mesh with one hair-template material on everything), the guest
# figures, and the WoR versions of Izzy, Eddie and Clive (guitar_band_ghrocker_profiles.qb's
# fullname strings). The GH5 outfits WoR carries over (_3/_4, re-exported) are left to GH5's roster.
GHWOR = Game("ghwor", "GHWoR",
             os.path.join(RB_IMPORTS, "Guitar Hero Warriors of Rock", "41560883", "00007000",
                          "FD9DA0D4100B014A9208.data"), {
                 "axel_1": ("[GHWoR] Axel Steel", "GH_Rocker_Axel_1", "male"),
                 "axel_2": ("[GHWoR] Warrior Axel", "GH_Rocker_Axel_2", "male"),
                 "axel_2_ghost": ("[GHWoR] Spirit Axel", "GH_Rocker_Axel_2", "male"),
                 "casey_1": ("[GHWoR] Casey Lynch", "GH_Rocker_Casey_1", "female"),
                 "casey_2": ("[GHWoR] Warrior Casey", "GH_Rocker_Casey_2", "female"),
                 "casey_2_ghost": ("[GHWoR] Spirit Casey", "GH_Rocker_Casey_2", "female"),
                 "2009_1": ("[GHWoR] Echo Tesla", "GH_Rocker_2009_1", "female"),
                 "2009_2": ("[GHWoR] Warrior Echo", "GH_Rocker_2009_2", "female"),
                 "2009_2_ghost": ("[GHWoR] Spirit Echo", "GH_Rocker_2009_2", "female"),
                 "newmale_1": ("[GHWoR] Austin Tejas", "GH_Rocker_NewMale_1", "male"),
                 "newmale_2": ("[GHWoR] Warrior Austin", "GH_Rocker_NewMale_2", "male"),
                 "newmale_2_ghost": ("[GHWoR] Spirit Austin", "GH_Rocker_NewMale_2", "male"),
                 "johnny_1": ("[GHWoR] Johnny Napalm", "GH_Rocker_Johnny_1", "male"),
                 "johnny_2": ("[GHWoR] Warrior Johnny", "GH_Rocker_Johnny_2", "male"),
                 "johnny_2_ghost": ("[GHWoR] Spirit Johnny", "GH_Rocker_Johnny_2", "male"),
                 "judy_1": ("[GHWoR] Judy Nails", "GH_Rocker_Judy_1", "female"),
                 "judy_2": ("[GHWoR] Warrior Judy", "GH_Rocker_Judy_2", "female"),
                 "judy_2_ghost": ("[GHWoR] Spirit Judy", "GH_Rocker_Judy_2", "female"),
                 "lars_1": ("[GHWoR] Lars Umlaut", "GH_Rocker_Lars_1", "male"),
                 "lars_2": ("[GHWoR] Warrior Lars", "GH_Rocker_Lars_2", "male"),
                 "lars_2_ghost": ("[GHWoR] Spirit Lars", "GH_Rocker_Lars_2", "male"),
                 "pandora_1": ("[GHWoR] Pandora", "GH_Rocker_Pandora_1", "female"),
                 "pandora_2": ("[GHWoR] Warrior Pandora", "GH_Rocker_Pandora_2", "female"),
                 "pandora_2_ghost": ("[GHWoR] Spirit Pandora", "GH_Rocker_Pandora_2", "female"),
                 "izzy_1": ("[GHWoR] Izzy Sparks", "GH_Rocker_Izzy_1", "male"),
                 "eddie_1": ("[GHWoR] Eddie Knox", "GH_Rocker_Eddie_1", "male"),
                 "clive_1": ("[GHWoR] Clive Winston", "GH_Rocker_Clive_1", "male"),
                 "demigod": ("[GHWoR] Demigod of Rock", "GH_Rocker_DemiGod_1", "male"),
                 "demigod_ghost": ("[GHWoR] Demigod Spirit", "GH_Rocker_DemiGod_1", "male"),
                 "minotaur_1": ("[GHWoR] Minotaur", "GH_Rocker_Minotaur_1", "male"),
                 "arthas_1": ("[GHWoR] Arthas", "GH_Rocker_Arthas_1", "male"),
             }, family="gh5", work_dir=os.path.join(GH5_WORK, "ghwor"))

# Band Hero: what it adds to GH5's whole-body set (the GH5 outfits it also ships, _1.._4, are
# GH5's: some byte-identical, some re-exported, e.g. Axel_1 12,643 -> 13,369 vertices; left to
# GH5's roster): Quinton (its new rocker), Midori, a fifth
# outfit for each GH5 character, the guest stars, and Electrika Steel (VBot, on Casey_5's skeleton).
BH_OUTFITS = {
    "quinton": [(1, "Uptown Vintage"), (2, "Spanish Harlem"), (3, "Prep Skool Style"), (4, "In The Key Of Q")],
    "midori": [(4, "Kandy"), (3, "Tweeny Bopper"), (2, "Nurse M"), (1, "Kat Bella")],
}
BH = Game("bh", "BH",
          os.path.join(RB_IMPORTS, "Band Hero", "4156085C", "00007000", "A121A450AD4D3EDD4532.data"), {
              "taylorswift": ("[BH] Taylor Swift", "GH_Rocker_TaylorSwift_1", "female"),
              "taylorswift2": ("[BH] Taylor Swift (Dress)", "GH_Rocker_TaylorSwift_1", "female"),
              "adamlevine": ("[BH] Adam Levine", "GH_Rocker_AdamLevine_1", "male"),
              "gwenstefani": ("[BH] Gwen Stefani", "GH_Rocker_GwenStefani", "female"),
              "gwenstefani2": ("[BH] Gwen Stefani (Alt)", "GH_Rocker_GwenStefani", "female"),
              "tomdumont": ("[BH] Tom Dumont", "GH_Rocker_TomDumont_1", "male"),
              "tonykanal": ("[BH] Tony Kanal", "GH_Rocker_TonyKanal_1", "male"),
              "adrianyoung": ("[BH] Adrian Young", "GH_Rocker_AdrianYoung_1", "male"),
              "vbot": ("[BH] Electrika Steel", "GH_Rocker_Casey_5", "female"),
              **_outfits("BH", {"quinton": ("Quinton", False), "midori": ("Midori", True)}, BH_OUTFITS),
              "axel_5": ("[BH] Axel (Gilded Skully)", "GH_Rocker_Axel_5", "male"),
              "casey_5": ("[BH] Casey (Electric Melrose)", "GH_Rocker_Casey_5", "female"),
              "clive_5": ("[BH] Clive (Strawberry Hill)", "GH_Rocker_Clive_5", "male"),
              "eddie_5": ("[BH] Eddie (Flywheel)", "GH_Rocker_Eddie_5", "male"),
              "izzy_5": ("[BH] Izzy (10 Min To Pluto)", "GH_Rocker_Izzy_5", "male"),
              "johnny_5": ("[BH] Johnny (Burnt Udon)", "GH_Rocker_Johnny_5", "male"),
              "judy_5": ("[BH] Judy (Telegraph Ave)", "GH_Rocker_Judy_5", "female"),
              "pandora_5": ("[BH] Pandora (Luna Bleue)", "GH_Rocker_Pandora_5", "female"),
          }, family="gh5", work_dir=os.path.join(GH5_WORK, "bh"))

GAMES = {"ghm": GHM, "ghvh": GHVH, "gh5": GH5, "ghwor": GHWOR, "bh": BH}

# The set installed (user's choice, 2026-11-25): every one-of-a-kind character once, plus each
# story character's main outfit per game. Left out: GH5's outfits 2-4, the WoR spirit forms
# (Spirit Johnny is Warrior Johnny's mesh with the ghost material) and Demigod Spirit, Taylor
# Swift's and Gwen Stefani's second outfits. Band Hero's main outfit for the returning story
# characters is its own `_5` (its `_1`..`_4` are GH5's); Midori's main is `_4` (named plain).
STORY = ("axel", "casey", "clive", "eddie", "izzy", "johnny", "judy", "lars", "pandora")
GH5.curated = ("johnnycash_1", "santana_1", "m_bellamy", "kurtcobain", "shirleymanson", "frankenrocker") + \
    tuple(f"{s}_1" for s in STORY)
GHWOR.curated = tuple(f"{s}_{n}" for s in ("axel", "casey", "2009", "newmale", "johnny", "judy", "lars", "pandora")
                      for n in (1, 2)) + ("izzy_1", "eddie_1", "clive_1", "demigod", "minotaur_1", "arthas_1")
BH.curated = ("taylorswift", "adamlevine", "gwenstefani", "tomdumont", "tonykanal", "adrianyoung", "vbot",
              "quinton_1", "midori_4") + tuple(f"{s}_5" for s in STORY if s != "lars")
for _g in (GH5, GHWOR, BH):
    assert all(t in _g.talents for t in _g.curated), _g.key

# The crotch on the pelvis (ghwtgltf --crotch, World Tour's Ozzy fix) for Metallica and Van Halen,
# chosen 2026-11-25 with tools/ghcheck/legcloth.py over guitar, seated drum and walk/kick clips
# (worst leg-region stretch, base -> crotch): Zach Harmon 74 -> 3.4, Lars (Classic) 22.6 -> 4.9,
# Eddie 12.3 -> 3.9, David 10.9 -> 3.7, James 18.8 -> 15.1 (edges past 3x 75.6 -> 28.3 a sample);
# 17 of 24 better, the rest unchanged. Lemmy scored a little worse (3.1 -> 3.9 edges past 3x a
# sample) and keeps the plain build. Wolfgang (Alt) stays at 20.8 either way (another cause).
for _g in (GHM, GHVH):
    _g.panels_default = {"panels": "smooth", "crotch": {}}
GHM.panels["lemmykilmister"] = {}

# GH5 / WoR / Band Hero: per character the best of the plain build, the crotch on the pelvis and
# Rock Band 3's coat/kilt weighting on the thighs (--panels thigh), by tools/ghcheck/legcloth.py
# over the curated sets (2026-11-25; guitar, seated drum, walk/kick clips). A change is taken only
# for a real gain: the worst leg stretch down by a fifth, or held while edges past 3x fall by 30%.
# Crotch, e.g.: Bellamy 143.5 -> 4.3, Santana 24.1 -> 7.5, Kurt Cobain 18.3 -> 3.5, Quinton
# 17.5 -> 5.9. Thigh, e.g.: Johnny Cash's coat 108.3 -> 3.3 (legs through the coat seated 22 -> 3
# vertices a frame), Adam Levine 28.9 -> 2.7, Tony Kanal 9.1 -> 3.1. The other 21 stay plain.
_CROTCH = {"panels": "smooth", "crotch": {}}
_THIGH = {"panels": "thigh", "leg_smooth": 0}
for _g, _mode, _stems in (
        (GH5, _CROTCH, ("axel_1", "casey_1", "frankenrocker", "kurtcobain", "m_bellamy", "pandora_1", "santana_1")),
        (GH5, _THIGH, ("johnnycash_1", "johnny_1", "shirleymanson")),
        (GHWOR, _CROTCH, ("2009_1", "2009_2", "axel_1", "eddie_1", "izzy_1", "johnny_1", "judy_1", "judy_2",
                          "minotaur_1", "newmale_1", "newmale_2", "pandora_1")),
        (BH, _CROTCH, ("adrianyoung", "izzy_5", "johnny_5", "midori_4", "quinton_1", "tomdumont", "vbot")),
        (BH, _THIGH, ("adamlevine", "axel_5", "gwenstefani", "tonykanal"))):
    for _s in _stems:
        assert _s in _g.talents, (_g.key, _s)
        _g.panels[_s] = dict(_mode)

# Hair physics (dropin --hair auto / content_import): verified 2026-12-09 with tools/ghcheck/clothsim.py
# (30 steps/s, guitar + drum fast_spazz/fast_banger/medium_rocker) after adding HairShader_VertexColor
# (0xB7A178FF) to TEMPLATE_HAIR_SET. Every included character improves or matches rigid clipping with
# clean visuals (17 of 18 at max stretch <= 4.3x and <= 3 faces > 3x; GH5 Casey drops drum inside
# mean 96.1 -> 6.7 and guitar 31.0 -> 5.3 with clean worst-frame silhouettes). Left rigid: GHM Lars
# (Classic) (14.5x stretch), GHM Lemmy (6.3x, 18 faces > 3x), GH5 Shirley Manson (5.7x, 55 faces > 3x),
# and all 22 Warriors of Rock characters (0 weighted accessory bones; WoR uses .clt vertex cloth).
GHM.hair_auto = ("jameshetfield_alt", "kirkhammett", "kirkhammett_alt", "kirkhammett_zomb", "kingdiamond")
GHVH.hair_auto = ("alex_van_halen_alt", "david_lee_roth_alt", "wolf_van_halen_alt")
GH5.hair_auto = ("santana_1", "kurtcobain", "axel_1", "casey_1", "clive_1", "izzy_1")
BH.hair_auto = ("taylorswift", "midori_4", "izzy_5", "pandora_5")
for _g in (GHM, GHVH, GH5, GHWOR, BH):
    assert all(t in _g.talents for t in _g.hair_auto), _g.key

# extract.py's character patterns, plus the CAS paks that hold the talents on these discs
PATTERNS = [
    "data/compressed/zones/global.pa?.xen",
    "data/compressed/pak/global_model_tex.pak.xen",
    "data/compressed/pak/qb.pa?.xen",
    "data/compressed/pak/qs.pak.xen",
    "data/compressed/pak/dbg.pak.xen",
    "data/fxfiles/materiallibrary.bin.xen",
    "data/pak/cas/cas_full_parts.pa?.xen",
]


def unpack_talents(g, names=None):
    """cas_full_parts' talent entries -> <extract>/DATA/COMPRESSED/MODELS/TALENT/<stem>.skin.xen
    and .tex.xen (still GZ-compressed: wtskin/wttex inflate through chnk.load)."""
    import names as wtnames
    import wtpak
    nm = names if names is not None else wtnames.load(g.names_cache, os.path.join(
        g.extract_dir, "DATA", "COMPRESSED", "PAK", "dbg.pak.xen"))
    out = os.path.join(g.extract_dir, "DATA", "COMPRESSED", "MODELS", "TALENT")
    os.makedirs(out, exist_ok=True)
    pak = os.path.join(g.extract_dir, "DATA", "PAK", "CAS", "cas_full_parts.pak.xen")
    n = 0
    for e in wtpak.Pak(pak).entries:
        fn = (e.filename or nm.get(e.full, "")).replace("\\", "/").lower()
        if "/talent/" not in fn or e.ext() not in (".skin", ".tex"):
            continue
        with open(os.path.join(out, os.path.basename(fn)), "wb") as f:
            f.write(e.data)
        n += 1
    return n


# Guitar Hero 5 / Warriors of Rock / Band Hero: the characters are entries of the archive paks
# (g5pak.py); the rocker skeletons are in PAK/global_rag_skel.pak (GH5, BH; "GZ" entries) or the
# archives (WoR)
G5_PATTERNS = [
    "data/pak/archive/cas_pieces.pa?.xen",
    "data/pak/archive/cas_globalarchive.pa?.xen",
    "data/compressed/zones/global.pak.xen",
    "data/compressed/pak/global_model_tex.pak.xen",
    "data/compressed/pak/global_rag_skel.pak.xen",
    "data/compressed/pak/qb.pa?.xen",
    "data/compressed/pak/qs.pak.xen",
    "data/compressed/pak/dbg.pak.xen",
    "data/compressed/fxfiles/materiallibrary.bin.xen",
]


def unpack_g5(g, names=None):
    """The archives' whole-body models (models/gh_rockers/..., models/talent/...) ->
    <extract>/DATA/COMPRESSED/MODELS/TALENT/<stem>.skin.xen / .tex.xen, and the rocker skeletons
    -> <extract>/DATA/COMPRESSED/SKELETONS/<name>.ske.xen (where wtskel.load looks after
    ZONES/global.pak), all inflated."""
    import chnk
    import g5pak
    import names as wtnames
    import wtpak
    comp = os.path.join(g.extract_dir, "DATA", "COMPRESSED")
    nm = names if names is not None else wtnames.load(g.names_cache, os.path.join(comp, "PAK", "dbg.pak.xen"))
    talent = os.path.join(comp, "MODELS", "TALENT")
    skel = os.path.join(comp, "SKELETONS")
    os.makedirs(talent, exist_ok=True)
    os.makedirs(skel, exist_ok=True)
    n = 0

    def put(d, fn, data):
        nonlocal n
        with open(os.path.join(d, fn), "wb") as f:
            f.write(data)
        n += 1

    arch = os.path.join(g.extract_dir, "DATA", "PAK", "ARCHIVE")
    for pak in ("cas_pieces.pak.xen", "cas_globalarchive.pak.xen"):
        for e in g5pak.Archive(os.path.join(arch, pak)).entries:
            fn = nm.get(e.full, "").replace("\\", "/").lower()
            base = os.path.basename(fn)
            if e.ext() in (".skin", ".tex") and ("/gh_rockers/" in fn or "/talent/" in fn):
                put(talent, base, e.read())
            elif e.ext() == ".ske" and "/skeletons/gh_" in fn:
                put(skel, base, e.read())
    rag = os.path.join(comp, "PAK", "global_rag_skel.pak.xen")
    if os.path.isfile(rag):
        for e in wtpak.Pak(rag).entries:
            fn = nm.get(e.full, "").replace("\\", "/").lower()
            if e.ext() == ".ske" and "/skeletons/gh_" in fn:
                put(skel, os.path.basename(fn), chnk.decompress(e.data))
    return n


def extract(g):
    import extract as wtextract     # tools/ghwt/extract.py (HERE is first on the path)
    if g.family == "gh5":
        wtextract.gh3extract.extract(g.god, g.extract_dir, G5_PATTERNS)
        print(f"{unpack_g5(g)} talent and skeleton files unpacked")
        return
    wtextract.gh3extract.extract(g.god, g.extract_dir, PATTERNS)
    print(f"{unpack_talents(g)} talent files unpacked")


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else "list"
    if cmd == "extract":
        extract(GAMES[sys.argv[2]])
    elif cmd == "unpack":
        g = GAMES[sys.argv[2]]
        print(f"{unpack_g5(g) if g.family == 'gh5' else unpack_talents(g)} files unpacked")
    else:
        for g in GAMES.values():
            print(f"{g.key}: {len(g.talents)} talents")
            for stem, (name, skel, gender) in g.talents.items():
                print(f"  {stem:22s} {name:30s} {skel} {gender}")


if __name__ == "__main__":
    main()

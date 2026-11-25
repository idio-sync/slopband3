"""The Guitar Hero games on World Tour's engine that tools/ghwt converts: World Tour itself,
Guitar Hero: Metallica and Guitar Hero: Van Halen.

usage: python -I games.py extract <ghm|ghvh>     (the disc's paks + the talent models unpacked)
       python -I games.py list                   (every game's roster)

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

RB_IMPORTS = r"C:\Users\Virtual\Desktop\rb-imports"


@dataclass
class Game:
    key: str
    tag: str
    god: str
    talents: dict = field(default_factory=dict)   # file stem -> (name shown, skeleton, gender)
    # dropin.py --panels auto: ghwtgltf keywords for every talent of the game (`panels_default`)
    # and per talent (`panels`, replacing the default)
    panels_default: dict = field(default_factory=dict)
    panels: dict = field(default_factory=dict)

    @property
    def work(self):
        return os.path.join(RB_IMPORTS, f"{self.key}-work")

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

GAMES = {"ghm": GHM, "ghvh": GHVH}

# The crotch on the pelvis (ghwtgltf --crotch, World Tour's Ozzy fix) for Metallica and Van Halen,
# chosen 2026-11-25 with tools/ghcheck/legcloth.py over guitar, seated drum and walk/kick clips
# (worst leg-region stretch, base -> crotch): Zach Harmon 74 -> 3.4, Lars (Classic) 22.6 -> 4.9,
# Eddie 12.3 -> 3.9, David 10.9 -> 3.7, James 18.8 -> 15.1 (edges past 3x 75.6 -> 28.3 a sample);
# 17 of 24 better, the rest unchanged. Lemmy scored a little worse (3.1 -> 3.9 edges past 3x a
# sample) and keeps the plain build. Wolfgang (Alt) stays at 20.8 either way (another cause).
for _g in (GHM, GHVH):
    _g.panels_default = {"panels": "smooth", "crotch": {}}
GHM.panels["lemmykilmister"] = {}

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


def extract(g):
    import extract as wtextract     # tools/ghwt/extract.py (HERE is first on the path)
    wtextract.gh3extract.extract(g.god, g.extract_dir, PATTERNS)
    print(f"{unpack_talents(g)} talent files unpacked")


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else "list"
    if cmd == "extract":
        extract(GAMES[sys.argv[2]])
    else:
        for g in GAMES.values():
            print(f"{g.key}: {len(g.talents)} talents")
            for stem, (name, skel, gender) in g.talents.items():
                print(f"  {stem:22s} {name:30s} {skel} {gender}")


if __name__ == "__main__":
    main()

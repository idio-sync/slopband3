# Guitar Hero 5, Warriors of Rock, Band Hero (Xbox 360) characters: format notes

Survey of 2026-11-24: the three games on Guitar Hero 5's engine, read with tools/ghwt's World Tour
readers plus format branches (GHWT_FORMAT_NOTES.md has the World Tour formats these build on).
Notes only: nothing from the discs is in this repo; names come from each disc's own dbg.pak at
run time and are cached outside it.

```
python -I tools/ghwt/games.py extract gh5|ghwor|bh     # paks + archive entries -> extract\x_<game>
python -I tools/ghwt/games.py list                     # rosters (stem, name, skeleton, gender)
python -I tools/ghwt/g5pak.py list <archive.pak.xen> --names <names.txt> [--match gh_rockers]
python -I tools/ghwt/dropin.py --game gh5 johnnycash_1 --no-extract --out <dir>
```

Work folders: `<rb-imports>\gh5-work\<game>` (names cache `<game>_names.txt`, the dropin).

## Discs

| game | GoD | title id | dbg path prefix |
|---|---|---|---|
| Guitar Hero 5 | `41560840\00007000\917C62C97DEC2E704F71.data` | 41560840 | `c:/gh5_burn/` |
| Warriors of Rock | `41560883\00007000\FD9DA0D4100B014A9208.data` | 41560883 | `c:/gh6_burn/` |
| Band Hero | `4156085C\00007000\A121A450AD4D3EDD4532.data` | 4156085C | `c:/gh5_1_burn/` |

All loose files, no ARK. There is no `MODELS/` folder any more: every character part is an entry
of `DATA/PAK/ARCHIVE/cas_pieces.pak.xen` + `.pab.xen` (GH5 532 MB, WoR 642 MB, BH 598 MB; 6658 /
6799 / 7272 entries: CAR parts, instruments, whole-body characters, skeletons, ragdolls, cloth),
the CAR bodies' shared heads in `cas_globalarchive.pak/.pab` (WoR also the four base rocker/drummer
skeletons there). Also on each disc: `PAK/cas_captextures`, `cas_precache_lists`, `cas_ui`
(GH5's `hw_<name>` select images), `global_model_tex.pak` (the shared mouth/eye/lash maps, as
World Tour's), `qb.pak/.pab`, `qs.pak`, `dbg.pak`; GH5 and BH `PAK/global_rag_skel.pak` (the
rocker skeletons and ragdolls); WoR `PAK/global_skeletons.pak` (one empty-character .ske only),
`char1..4_galleries`, `axel_example_gallery` (UI images, not models) and `PAK/ARCHIVE/anim_loops`.

## Archive paks (g5pak.py)

The `.pak.xen` of an archive is stored plain: 32-byte big-endian entries, `.last` at the end:

    u32 type (QB key of ".skin", ".tex", ".ske", ".rag", ".clt", ".mqb", ".img", ...)
    u32 offset in the .pab, u32 stored size (0x800-aligned), u32 decompressed size,
    u32 full-path QB key, u32 CHNK chunk count, u32 first chunk's stored length, u32 0x200

No name/parent keys (World Tour's paks have them). Each entry is its own CHNK chain in the .pab,
so one file reads without inflating 600 MB. Every key resolves through the disc's dbg names
(e.g. `c:/gh5_burn/data/models/gh_rockers/johnnycash/johnnycash_1.skin.xen`).

## Other paks

- `.pak` + `.pab` pairs in PAK/ (qb, global_textures): offsets count from the start of the
  .pab (World Tour's from the entry); the first entry's offset is 0. `wtpak.load` rebases them.
- `global_rag_skel.pak` (GH5, BH): `.ske` / `.rag` entries "GZ"-wrapped (chnk.gunzip).
- dbg.pak: ~97,500 (GH5, BH) / 107,400 (WoR) names, every archive entry named.

## Skin (.skin.xen)

World Tour's scene format (wtskin.py) with:

- **0x60 more bytes in the header**: the material list header is at 0x80, not 0x20; materials
  are World Tour's (template at +0x70, the texture list, +0xB8 alpha test).
- **Scene** aligned to 0x80 after the materials (no BABEFACE block seen).
- **sMesh 0x90 bytes, two layouts** (`wtskin.smesh_layout`):
  - GH5 / BH (`SMESH_G5`): Metallica's 0x90 sMesh with one more u32 (0x111) at +0x28: uv stride
    byte +0x2F, index-block descriptor +0x30, 0x00020040 at +0x48, material +0x50, single bone
    +0x58, index/vertex counts +0x60, vertex block +0x74, primitive +0x7C.
  - WoR (`SMESH_WOR`): rearranged: +0x18 uv block, +0x1C u8 uv stride / u16 vertex count (no uv
    length), +0x24 flags, +0x30 index-block descriptor, +0x48 0x00020040, +0x50 material,
    +0x64 primitive, +0x68 vertex block, +0x78 u32 index count, +0x7C u16 vertex count, +0x82
    single bone. Told apart from GH5's by +0x14 (GH5: -1).
- uv / index / vertex blocks unchanged (32-byte headers; CAFEBAB4 pieces of 1-3 weights; 32-byte
  vertices ending BAADF00D); triangle lists. Every gh_rockers/talent skin of the three discs reads.

## Materials

Texture lists as World Tour's: normal (DXN), diffuse, specular first (checked by format on every
material of the three probes). Pixel constants are fewer: SkinShader 852105c8 / _VertexColor
acd09a98 7 (World Tour 11), SkinShaderEnvMap 96a8d9b5 / 9c2d3c81 10 (World Tour 14), hair
6f3f03f3 12 (as World Tour). By the values: [0]-[2] colours as World Tour's, one scalar [3] where
World Tour has three, then the specular power [4] (2-100), the specular colour [5], the edge
colour [6] (alpha 0.91). `ghwtgltf._G5Ps` moves [4]-[6] to World Tour's [6]-[8] for matlight;
inferred from values only. New templates (not in World Tour, seen on the probes, exported with
the exporter's normal/diffuse guess, which picked the DXN and DXT maps right): abe0df0e (11
constants, alpha test: Taylor Swift's), b7a178ff (12, blend 3), and on other characters
c6e2c13e, eab84057, a0ce5538, 08730395, f650e1a3, cbe040d9, d825b71c, 11f5a92c, 2c3737cb,
371c32bd, cc4aba54, 3dc11803, e2d4e7a3, f5c05494, ... (not checked). WoR's `_ghost` (spirit)
skins put the hair template 6f3f03f3 on every material.

## Textures

`.tex.xen` = World Tour's dictionary (FACECAA7 011C, 0x28-byte entries), CHNK-compressed in the
archive; wttex reads them unchanged. global_model_tex.pak reads as World Tour's.

## Skeletons

GH5 / BH: `PAK/global_rag_skel.pak` (`c:/gh5_burn/data/skeletons/gh_rocker_<name>_<n>.ske.xen`,
GZ-wrapped), drummer variants in `ZONES/global.pak` (`GH_Rocker_<Name>_<n>_Drummer`). WoR: in
cas_pieces (`gh_rocker_<name>.ske` + `gh_drummer_<name>.ske`), the base rocker/drummer male/
female in cas_globalarchive. Format: GH3's .ske; every rocker/drummer skeleton on the three discs
has 128 bones with exactly bone_map.json's keys and order (checked against all of them), so the
World Tour bone map applies unchanged. `games.unpack_g5` writes them inflated to
`<extract>/DATA/COMPRESSED/SKELETONS/<name>.ske.xen`, where `wtskel.load` looks after
ZONES/global.pak.

## QB / rosters

`scripts\create_a_rocker\car_rocker_full_body.qb` (`CAS_Full_Body`) as World Tour's:

- GH5 / BH: `desc_id`, `frontend_desc` (qs key: the outfit's name, e.g. "Stormbringer"), `mesh`
  (`models/GH_Rockers/Axel/Axel_1`), `skeleton`, `ragdoll`, the Male/Female common settings
  (`is_female`), `locked` / `hidden`. BH reorders: its `Casey_1` desc is the `Casey_5` mesh, etc.
- WoR: `skeleton_id`, `body_skeleton` / `body_skeleton2` paths (rocker / drummer), `cloth` (a
  `.clt` beside the skin), `cloth_coll_skeleton` / `cloth_coll_bones`, `is_fat`, `guitar_offset`;
  `frontend_desc` is blank. Display names come from `guitar_band_ghrocker_profiles.qb`
  (`Preset_Musician_Profiles_GHRockers`: `fullname` qs keys: "Axel Steel", "Warrior Axel",
  "Spirit Axel", ...).

**Story characters are whole-body models now** (World Tour built them from Create-A-Rocker parts):
`models/gh_rockers/<name>/<name>_<n>.skin` per outfit.

Guitar Hero 5 (`[GH5]`, 42 in games.py): Johnny Cash (`johnnycash_1`), Carlos Santana
(`santana_1`), Matt Bellamy (`m_bellamy`), Kurt Cobain (`kurtcobain`, also a lefty entry on the
same mesh), Shirley Manson (`shirleymanson`, female), FrankenRocker; Axel, Casey, Clive, Eddie,
Izzy, Johnny, Judy, Lars, Pandora × 4 outfits each. Left out: Skeleton (World Tour's model again),
Fool's Gold (`silhouette_gold`), the `_CAR` duplicate entries (same mesh, CAR skeleton),
BoneMan_Female, Avatar.

Warriors of Rock (`[GHWoR]`, 31): the eight warriors (Axel, Casey, Echo Tesla = `2009_*`,
Austin Tejas = `newmale_*`, Johnny, Judy, Lars, Pandora) × street (`_1`), warrior (`_2`), spirit
(`_2_ghost`); WoR's Izzy, Eddie and Clive (`_1`); the Demigod of Rock and his spirit; the
Minotaur; Arthas. Left out: the GH5 outfits WoR carries (`_3`/`_4`, re-exported with a few more
vertices: GH5's roster has them), Casey's cutscene bodies (`casey_cut_body` / `_skin`), the
`bh2_lightstreaks` research model, Skeleton, Fool's Gold, FrankenRocker (GH5's again).

Band Hero (`[BH]`, 25): Taylor Swift (two meshes, three entries), Adam Levine, Gwen Stefani (×2),
Tom Dumont, Tony Kanal, Adrian Young, Electrika Steel (`vbot`, on Casey_5's skeleton), Quinton ×4,
Midori ×4, a fifth outfit for Axel, Casey, Clive, Eddie, Izzy, Johnny, Judy, Pandora. Left out:
the GH5 outfits it also ships (some byte-identical, some re-exported).

Not looked at: WoR's `.clt` cloth (one per warrior skin; the probe is rigid like World Tour's),
the `.rag` ragdolls, the CAR parts (cas_pieces' car/male, car/female: Create-A-Rocker, as World
Tour's carbuild would need), the `_ghost` skins' look (one hair-template material over the whole
body: a glow effect in the game, probably not right through matlight).

## Probes (2026-11-24)

One per game with dropin.py's World Tour defaults (gh bind, reweight hair, rigid hair/cloth,
AO, matlight, own lengths, portrait from the model): `[GH5] Johnny Cash` (johnnycash_1, 16
meshes, 8.6 MB milo), `[GHWoR] Warrior Axel` (axel_2: a bandaged undead giant with shoulder
spikes and an axe-gauntlet; 18 materials, 22.9 MB milo, 16.7 MB of it duplicate textures:
glTFMilo gives each material its own copy and eight of his materials share one map set),
`[BH] Taylor Swift` (taylorswift, female rest, 7.0 MB). Every glTFMilo [SUCCESS], validator
clean, Axel's big mesh split in two chunks (over 40 bones). Previews: render.py sheets in
`gh5-work\<game>\probe`.

In game (main's band3 of 2026-11-24 14:38, port 21265, small_club_15, Quickplay guitar on
autoplay, `gh5-work\ingame\p1..p3`, close-ups `gh5-work\ingame\closeups*`): all three listed
with names and portraits, picked, on stage playing guitar; band3.log "posed on its own bone
lengths (28 joints)" for each. Song-start heaps main 51.6-52.2 of 127.8 MB free, char 23.8-24.3
of 30.5 MB. Worst edges in the venue_closeups checks: Johnny Cash's jacket skirt (m04) 43-47x
at the pelvis/thigh (his coat tails hang on ACC_Legs_04/ACC_Torso_04, folded into the knees: the
World Tour coat problem, dropin.PANELS not tuned for him) and 7-10x at the right pinky; Axel's
loin cloth (m09) 7.6x between the thighs, his right wrist 7-8x; Taylor's dress hem (m05/m06)
7.2x between the thighs, wrists 5-6x, lip corners 4-5x. Johnny Cash's suit texture is light grey
(the render sheet shows a grey suit); in the venue's light it reads dark. Not checked: blinks,
mouth on vocals, drums, bass.

## Hair physics & `HairShader_VertexColor` (2026-12-09)

MaterialLibrary.bin.xen identifies `b7a178ff` (12 pixel constants, blend 3, normal/diffuse/specular)
as `HairShader_VertexColor` (used on 31 materials across 17 characters, including Kurt Cobain,
Carlos Santana, Taylor Swift, and Midori). Adding it to `gh3gltf.TEMPLATE_NDS` and
`TEMPLATE_HAIR_SET` gives those meshes `_hair` matlight highlights, `ps[1]` hair diffuse tinting
(e.g. Midori's purple hair), `reweight="hair"`, and hair chain detection. Branching head accessory
bones (`bh/axel_5`'s forehead hub `Bone_ACC_Head_01` -> `02/03/04`) are now kept rigid with a note
instead of aborting `find_hair_chains`.

Evaluated every hanging-hair candidate with `tools/ghcheck/clothsim.py` (30 steps/s, guitar + drum
`fast_spazz,fast_banger,medium_rocker`, `--clips 1 --every 12`). Enabled in `games.py` (`hair_auto`,
recipe version 2 in Content Import):

- **GH5 (6):** `santana_1` (3 str, in 10.9/19.3 gtr, 14.7/29.2 drm, str 2.7/3.0, o3 0/0),
  `kurtcobain` (3 str, str 1.7/1.9, o3 0/0), `axel_1` (3 str, in 41.6/56.0 gtr, 53.3/79.0 drm,
  str 2.5/3.8, o3 0/2), `casey_1` (3 str, in 5.3/31.0 gtr, 6.7/96.1 drm — 93% drum clipping drop,
  clean worst-frame silhouettes), `clive_1` (1 str, str 1.3/1.6, o3 0/0), `izzy_1` (2 str, str
  1.9/2.1, o3 0/0). Left rigid: `shirleymanson` (5.7x stretch across 45-55 faces > 3x).
- **Band Hero (4):** `taylorswift` (1 str, in 29.5/81.0 gtr, 107.5/198.8 drm, str 1.8/2.4, o3 0/0),
  `midori_4` (1 ponytail str, in 0.6/24.6 gtr, 0.1/87.0 drm, str 1.9/2.0, o3 0/0), `izzy_5` (3 str,
  str 1.8/1.8, o3 0/0), `pandora_5` (1 str, str 1.5/1.5, o3 0/0).
- **Warriors of Rock (0):** All 22 characters have 0 weighted accessory bones on their skeletons
  (WoR simulates hair/cloth via `.clt` vertex cloth).

In-game spot-check (2026-12-10, `ingame_check.py`, `small_club_15`, native captures + `venue_closeups.py`
+ `venue_hair.py`): `taylorswift` (`HairShader_VertexColor`, cover 0/4923, swing max 1.67 in, hair
stretch 1.40x), `casey_1` (cover 0/1962, swing max 7.79 in, hair stretch 1.72x, 0 faces > 3x),
`midori_4` (`HairShader_VertexColor` purple tint + ponytail clean in hub and on stage), `kurtcobain`
(`HairShader_VertexColor` blonde sheen clean on stage).

# Guitar Hero III (Xbox 360) characters: format notes

Survey of 2026-11-19 for the GH3 half of the Guitar Hero characters pipeline (design:
[2026-11-19-gh2-characters-design.md](../../docs/superpowers/specs/2026-11-19-gh2-characters-design.md);
the back half, glb → glTFMilo → band3, is the GH2 one: [GLTFMILO_NOTES.md](../gh2/GLTFMILO_NOTES.md)).
Notes only: no GH3 data in this repo. Formats were worked out from the disc's files, with the
GH3 modding community's NXTools (gitgud.io/fretworks/nxtools, Blender add-on, no license file)
read as a reference for the scene and texture layouts; no code from it is used.

## Tools (all `python -I`, venv `out/gh2venv`)

| file | does |
|---|---|
| `extract.py` | pulls the character paks, the QB/debug paks and `ZONES/global.pak/.pab` out of the GoD into `Desktop\rb-imports\extract\x_gh3` (case-insensitive globs; `--all-paks` for everything under PAK) |
| `pak.py` | `.pak.xen`/`.pab.xen` reader, `qbkey()`; `list` / `extract` |
| `tex.py` | texture dictionaries (`.tex`) and standalone `.img`; decodes to PNG via `tools/gh2/xtex.py` |
| `skin.py` | skinned model (`.skin`): materials, meshes, weights, strips |
| `skeleton.py` | skeletons (`.ske` in global.pak), GH3 → Milo space conversion |
| `bone_map.json` | GH3 → RB3 bone map (QB keys, our descriptions, RB3 targets) |
| `gh3gltf.py` | glb exporter for glTFMilo (`--bind gh3|rb3|retarget`) |
| `proportions.py` | GH3 skeleton vs RB3 rest table |
| `gh3_meta.py` | portraits (from the pak's magazine photo), head-hidden BandCharDescs and `names_gh3.txt` for band3, via `tools/gh2/gh2_meta.py`'s writers; the batch's roster and its names from GH3's character profiles |
| `dropin.py` | the whole roster in one run: export, glTFMilo, portraits/descriptions/names, report and contact sheet, laid out as a game folder (`Desktop\rb-imports\gh3-work\dropin\game`) |

Previews use `tools/gh2/render.py` unchanged; validation `node out/gltfval/validate.js`.

```
python -I tools/gh3/extract.py
python -I tools/gh3/gh3gltf.py axel_1 <work>/axel_1/prefab_gh3_axel_1.glb [--bind retarget] [--names <work>/gh3_bone_names.txt]
python -I tools/gh2/render.py <glb> <png> --views front,side --rb3-rest <x_rb3>/char/main/gen/skeleton.milo_xbox [--bend bone_L-foreArm.mesh:80]
python -I tools/gh3/proportions.py gh3_guitarist_axel --out <work>/axel_1/proportions.md
```

`--names` takes a `0x<key> <name>` list kept outside the repo (only for the report; built
from NXTools' GHWT bone list plus hashed guesses: 121 of the 125 guitarist bones resolve).

## The disc

GoD `415607F7\00007000\F49343C0BB4A0BB57CA9.data`, 660 loose files (no ARK). Characters
live in `DATA/COMPRESSED/PAK/*.pak.xen`; skeletons in `DATA/COMPRESSED/ZONES/global.pak.xen`
(+ `global.pab.xen`). Every `.pak.xen` / `.pab.xen` is a single raw-deflate stream
(zlib wbits -15).

## QB keys

Neversoft names everything by QB key: CRC-32 with the reflected polynomial 0xEDB88320,
initial 0xFFFFFFFF, **no final xor**, of the lower-cased string. `pak.qbkey()`. Extension keys:
`.tex` 8bfa5e8e, `.skin` 64112e85, `.ske` 7330095c, `.ska` 745dcd45 (animation), `.qb`
a7f505c4, `.scn` 2c3b5adc, `.img` dad5e950, `.last` 2cb3ef3b. `dbg.pak.xen` holds 1356 `.dbg`
text files mapping QB-script keys to names (`[Checksums] 0x... name`); no bone names there.

## Pak

Decompressed: a table of 32-byte big-endian entries, then the files. Entry: u32 type key,
u32 offset (from the entry), u32 size, u32 pak name key, u32 full name key, u32 short name
key, u32 parent key (e.g. the `.skin` names its `.tex`), u32 flags (0x20: a 0xA0-byte name
follows; none on this disc). Ends with a `.last` entry. For a `.pak` + `.pab` pair, the `.pab`'s
bytes follow the `.pak`'s and offsets run on into them.

A character pak (`axel_1`, 8.9 MB decompressed, 45 entries):

| entry | what |
|---|---|
| `.qb` (0x118 bytes) | the character's script: model path `models\guitarists\Axel_1`, its `.tex`/`.skin`, a `_Highway` texture and the `images\MagPhotos\...img`. Not plain QB: the body is LZSS-like compressed (flag bytes between literals); not needed |
| `.tex` (5.8 MB) | texture dictionary for the skin (parent of the `.skin`) |
| `.skin` (355 KB) | the whole-body model |
| `.tex` + `.scn` | the character's note-highway texture (a small scene with 2 materials); skip |
| `.img` (512x512 DXT5) | the character's magazine photo (a posed shot with guitar, square): portrait candidate |
| 39 `.ska` | face/hand animations (Axel has more than most; Casey's pak has 20 entries) |

`<Name>_anims.pak.xen` (6-9 MB): one `.qb` and ~200 `.ska` (the character's own body
animations); `perm_anims.pak.xen`: 544 shared `.ska`. Not needed: characters use RB3's
animations.

## Outfits and colours

Each outfit colour is a **whole separate pak** holding a complete copy of the model: `axel_1`
(colour 1), `Axel_1_color2..4`. Geometry, weights and vertex order are identical across the four
(checked for Axel 1: all 14 meshes, positions equal); material keys differ and the clothing's
diffuse/specular textures are swapped (about 8 of 26 textures differ; the face, hair, normal maps
and the photo are shared). So the exporter handles a colour by just pointing it at the colour's
pak; the skeleton is the outfit's (`Axel_1_color3` → `gh3_guitarist_axel`). No shared parts
between outfits; no in-game tinting needed. Outfit 2 is a different model (`axel_2`: 13 meshes,
own skeleton `gh3_guitarist_axel_2`).

## Roster (paks with a `.skin`)

| pak | meshes | verts | colours | skeleton | notes |
|---|---:|---:|---|---|---|
| axel_1 / axel_2 | 14 / 13 | 6218 / 6649 | +3 each | gh3_guitarist_axel(_2) | Axel Steel |
| Casey_1 / _2 | 12 / 12 | 8701 / 8046 | +3 each | gh3_guitarist_casey(_2) | |
| Izzy_1 / _2 | 13 / 12 | 8049 / 8929 | +3 each | gh3_guitarist_izzy(_2) | |
| Johnny_1 / _2 | 11 / 14 | 9195 / 9592 | +3 each | gh3_guitarist_johnny(_2) | |
| Judy_1 / _2 | 12 / 14 | 8691 / 8714 | +3 each | gh3_guitarist_judy(_2) | |
| Lars_1 / _2 | 12 / 18 | 8810 / 10562 | +3 each | gh3_guitarist_lars(_2) | |
| Midori_1 / _2 | 21 / 17 | 13156 / 13130 | +3 each | gh3_guitarist_midori(_2) | |
| Xavier_1 / _2 | 15 / 15 | 6462 / 9166 | +3 each | gh3_guitarist_xavier(_2) | |
| Slash_1 | 16 | 7442 | | gh3_guitarist_slash | boss / unlock |
| Morello_1 | 6 | 4887 | | gh3_guitarist_morello | Tom Morello |
| Ripper_1 | 6 | 7910 | | gh3_guitarist_ripper | Grim Ripper |
| RockGod_1 | 10 | 7601 | | gh3_guitarist_rockgod | God of Rock |
| Satan / Satan_2 | 18 / 5 | 8342 / 3103 | | gh3_guitarist_satan | Lou; Satan_2 uses bones ≤ 67 only |
| BoneMan_axel / _judy / _Lars / _Xavier | 7 / 2 / 6 / 7 | ~4000 | | the guitarist's | debug bone figures: a stick per bone, guitar and IK bones included, one 32x32 colour, all UVs 0. Not characters: left out |
| Skeleton_1 | 1 | 9912 | | gh3_guitarist_judy (best fit) | an anatomical skeleton, no profile; its photo is Xavier's. Fits Judy's skeleton (joints a median 0.6 in from its weighted parts; gh3_guitar 2.5 in, hands 20 in off) |
| Bassist, Drummer | 4, 2 | 4538, 4675 | | gh3_bassist, gh3_drummer | backing band; pak holds only qb/skin/tex |
| Singer_Male, Singer_Female, Singer_Brett | 7, 5, 8 | 8016, 5672, 6054 | | gh3_singer_male / _female | Brett = Bret Michaels |

Not characters but with skins: guitars (`les_paul*`, `Explorer_*`, `Morello`, `ripper`, ... about
80 paks), `Drum_Set001`, `Microphone00x`, crowd (`crowd_ped_*`, `crowd_pedf_*`, `crowd_prison_*`).

## Skin (`.skin`)

Neversoft's scene format (THAW / THPG family), big-endian:

- 0x00 u32 offset of a trailing block (+0x20), then 28 bytes FA AA BA CA.
- 0x20 material list: u8 version 4, u8 16, u16 count, u32 list size, two u32. Each material:
  u32 key, u32 name key, 152 zero bytes, then at +0xA0 u32 **template** key, u32 0, u32 vs
  property count + offset, ps count + offset, **texture count + offset** (offsets from the
  material start), u32 0, u32 size, ... +0xCC flags, +0xD4 draw order, blend mode (0 opaque,
  3 alpha blend), bloom, ... +0xE4 u8 alpha cutoff. The texture list is texture keys; for the
  character templates (hair 6f3f03f3, SkinShader 852105c8, SkinShader_VertexColor acd09a98,
  SkinShaderEnvMap 96a8d9b5, ...) it is **normal, diffuse, specular**. Two unnamed templates
  have the same first three slots: f650e1a3 (Judy; a fourth 64x64 DXT5) and dd4d7730
  (Johnny 1's face; two more maps).
  Axel's list holds one empty material (key 0).
- After the list: BA BE FA CE, u32 n, n pad bytes, then the CScene: bounds, sphere, mesh count
  at +0x4C, sMesh table offset at +0x80 (all scene offsets are from the CScene start).
- sMesh, 128 bytes: sphere, u16 2, u16 0x42, material key, u32, flags (0x2A05EE on every
  Axel mesh: weights, 1 tangent, 3 UV sets), u8 single bone (255 = skinned), u16 index count,
  u16 vertex count, u32 primitive (6 = strips split by 0x7FFF), +0x40 UV block, +0x4C its
  length, +0x5A UV stride, +0x5C index block, +0x60 vertex block.
- UV block: 32-byte header, then per vertex 3 × (u, v) **half floats** (12 bytes; the three
  sets are equal on Axel). No flip needed for glTF. With sMesh flag **0x10** (vertex colours;
  the SkinShader_VertexColor meshes, on every character but Axel, Morello, Ripper and Lou) each
  record starts with a 4-byte colour (stride 16; the header's element list `03 07 06 0a 05 05
  05` instead of `03 07 06 05 05 05`); read without that, Judy's UVs were all NaN (her dark
  face) and the others' garbage. Johnny 1's face has 5 UV sets (stride 20, flags 0x2aa05ee).
- Index block: 32-byte header (incl. the three piece counts), then u16 strip indices.
- Vertex block: CA FE BA B4 ×4, u32 0, u32 n1, n2, n3 = pieces with 1, 2, 3 weights. Piece:
  u32 vertex count, u8[4] bone indices **into the skeleton** (no per-mesh palette), 8 bytes,
  then 32-byte vertices: f32 x, y, z; u16 w1, u16 w0 (/65535); u32 normal (11:11:10 signed:
  x/1024, y/1024, z/512); two u32 packed tangents; BA AD F0 0D. w2 = 1 − w0 − w1. Vertices
  are numbered in piece order; max 3 influences.
- Space: **metres, Y up, facing +Z, the character's left at +X** (Axel's bounds:
  x ±0.93, y 0..1.89, z ±0.26). Strip winding decodes to triangles whose geometric normal
  agrees with the vertex normals (≥ 99.4%), the same convention as the GH2 glbs.

Axel 1: 14 meshes, 6218 vertices, 8990 triangles; one mesh per material: jeans, belt, belt
buckle, shirt, vest+jacket, hands, boots, head, eyes, eyelashes (alpha), chest hair (alpha,
32x32), three hair meshes (alpha). No LOD meshes in the pak.

## Textures (`.tex` dictionary, `.img`)

Header FA CE CA A7 01 1C, u16 count, u32 table offset. Entries (0x28 bytes): u8 10, u8 0x28,
flags, type, u32 key (what materials name), u16 width/height (twice), mips, depth, DXT n,
then u32 mip-1 offset (mip 0 runs from the data offset to here), u32 D3D header offset,
u32 total size (0 in some), u32 data offset. The D3D header is the usual 360 one; its fetch
constant gives tiled (bit 31 of dword 0, set on all), format (0x52 DXT1, 0x54 DXT5, 0x71 DXN,
low 6 bits) and endian (8-in-16). Data is **tiled** (XGAddress2DTiledOffset per 4x4 block,
pitch aligned to 32 blocks, so even a 16x16 texture occupies an 8 KB tile) and 16-bit
swapped. `.img`: the same entry at offset 0 with data at 0x1000.

Axel 1: 25 textures, 1024x1024 at most (head diffuse/normal/specular); normals are DXN.

## Skeleton (`.ske`, in global.pak)

35 skeletons; names found by hashing (`gh3_guitarist_<name>[_2]` for every guitarist outfit,
`gh3_guitar`, `gh3_bassist`, `gh3_drummer` (100 bones), `gh3_singer_male` / `_female` (121),
`gh3_ped` (28); 8 more unnamed small ones, probably props/cameras). Layout in `skeleton.py`:
bone keys, parent keys, mirror keys and indices, a byte per bone, **inverse bind matrices**
(row-vector, metres), local translations and quaternions.

All guitarist skeletons, `gh3_guitar` and `gh3_bassist` have the same 125 bones in the same
order; bone sizes differ a lot per character (shoulder width 10-25 in). Bones: Control_Root
(at the feet), a pelvis master, pelvis, Thigh/Knee/Ankle/Toe, Stomach_Lower/Upper, Chest,
Collar/Bicep/Forearm/Palm, Neck/Head, twist bones (Bicep top and middle, wrist, thigh),
buttock (Split_Ass), knee and elbow helpers, 5 fingers × 3, 30 face bones (jaw, eyes, upper and
lower lids, mouth corners, lip corners/sides/middles, brows ×5, cheeks ×4, nostrils, tongue),
foot and hand IK, 15 accessory bones (ACC_01..08 + 15 are Axel's hair strands, 09..14 torso),
6 guitar bones. Rest pose: arms 45° down (RB3's: 43°).

## Bone map (bone_map.json)

95 of the 125 bones map to RB3 joints, matched by hierarchy and rest position (all the body,
twists, fingers and the face as below). Unmapped, weights folded into the nearest mapped
ancestor: Control_Root, thigh twists, the 15 accessory bones (hair → bone_head: Axel's hair is
rigid with the head; torso accessories → spine2/spine3), foot/hand IK and guitar bones (no
weights on Axel). On Axel: 895 vertex influences folded (hair ACC_01..08 and 15: 681;
torso ACC_09..14: 214); every other weighted bone maps directly.

Choices worth knowing:
- Stomach_Lower/Upper/Chest → spine1/2/3; Collar → clavicle; Bicep → upperArm;
  Twist_Bicep_Top/Mid → upperTwist1/2; elbow helper → foreTwist1; Twist_Wrist → foreTwist2;
  knee helper → knee; Split_Ass → butt (bound at RB3's offset from the pelvis, as GH3's sits
  on the hip joint).
- Face: Eye → eye, Eyelid_Upper → lid-blink, Eyelid_Lower → eyelid-low-blink, Mouth → lipcorner,
  lip corners/sides → liptop_/lowlip_ left/right, lip middles → liptop_mid/lowlip_mid, Brow →
  brow3, Brow_Mid_L/R → brow2, Brow_Mid → brow-mid, Cheek → cheek2, Cheek_Upper → cheek,
  Nostrils → nose, Tongue → tongue1, Jaw → jaw.

## Binds and proportions

`gh3` bind (default, the GH2-bind equivalent): RB3 joints at their GH3 twins' positions,
oriented as RB3's rest swung onto GH3's bone directions (feet and head not swung), face joints
at RB3's head-relative offsets on GH3's head. `retarget`: the mesh is posed into RB3's rest pose
(the game's own skinning of the gh3 bind) with the clavicle, upper arm, forearm, thigh and shin
segments scaled along their bones to RB3's lengths, then bound at RB3's rest.

Axel vs RB3 (proportions.py): shoulder width 25.5 vs 14.8 in (+72%), clavicle 12.0 vs 6.2 in,
upper arm +20%, hand +42%, shin −11%, face larger (eyes 4.4 in above the head joint vs 2.8).
Casey and Judy are within ±30%. With the gh3 bind on RB3's rest skeleton Axel's upper arms
sink into the vest; the retarget keeps the arms attached (shoulders narrower, vest kept).
Either glb converts with MiloGLTFUtils (14 meshes, 14 materials, 28 textures, no warnings).

## In game (Axel 1, 2026-11-19)

Both binds converted (14 meshes, 14 materials, 28 textures, 5.0 MB milo, no warnings), loaded
(`Custom character: prefab_gh3_axel_1 (with its saved description)`), listed as `[GH3] Axel
Steel` / `[GH3] Axel RT` with the magazine-photo portrait, and played 20th Century Boy and
Antibodies to the end on guitar (autoplay), the gh3 bind also on drums and vocals. Stock head
not loaded; the outfit dir held only the 14 `gltf_` meshes. Heaps at song start: main 56.9-59.1
of 127.8 MB free, char 21.6-22.9 of 30.5 MB (as with the GH2 characters).

- gh3 bind: broad shoulders and the vest as in GH3, arms attached, hands on the neck and
  strings, sticks and mic held. The better-looking of the two.
- retarget: narrower shoulders, arms attached, otherwise the same; no clear gain in shots.
- Both: eyes show mostly white (the irises turn away: the eye pivots sit ~1.5 in off GH3's
  eyeballs); jaw and lips move (wide-open singing mouth works, some lip-corner skew); hair rigid
  with the head; normal/specular maps give the leather jacket its sheen; hands are GH3's
  low-poly blocky ones, the fingerless glove dark and jagged on the fretting hand.

A Deluxe `mod_nohud` 1 in the test profile's `dx_modifiers.dta` takes the track off for shots.

## Deluxe's GH3 characters as references

Rock Band 3 Deluxe ships two GH3 characters made by its authors, `[GH3] Casey` (prefab
`prefab_gh_casey`, female) and `[GH3] Grim Ripper` (`prefab_grim`, male), as whole-body scenes
in the earrings slot: `char/main/earrings/female/gen/case.milo_xbox` and
`.../male/gen/grim.milo_xbox` in `patch_xbox_0.ark` (read 2026-11-19 with
`tools/gh2/milo2glb.py`, which turns such a milo back into a skinned glb for `render.py`;
`milo.py` now reads RB3's Mesh rev 37/38 and Tex rev 11).

Format: uncompressed Milo v28 (magic CABEDEAF) with a `Character` root, Mesh rev 38 with
mesh-local bone lists and offsets, compressed next-gen vertices (36 bytes, type 1; layout in
`milo.read_ng_vertices`): the same layout glTFMilo writes, and the names (`Body.011_3.mesh`:
a second primitive gets `_n`) say it was made with glTFMilo or its predecessor from a Blender
import of GH3's meshes. No `gltf_` prefix (the head is hidden by the prefab's description).
Textures at most 512 (DXT1/DXT5, normal maps BC5, a few `_spec`), materials not pre-lit, cull
off, alpha cut on hair and lashes.

| | Casey | Grim Ripper |
|---|---|---|
| source | GH3 `Casey_1` (8704 vertices vs 8701; face and eyes match ours vertex for vertex after a uniform x0.991 and 1.04 in back) | GH3 `Ripper_1` (10855 triangles vs 10873; head = ours x1.042), unwelded (3 vertices per triangle) |
| bind | its own: joints at hand-placed positions, oriented as RB3's rest (0-5° off except arms 18°); legs moved in to RB3's hip width, arms posed 61° down (GH3 45°), GH3's narrow shoulders kept | **RB3's rest skeleton exactly** (every joint within 0.001 in after the Y-up to Z-up swap); the mesh posed and stretched onto it |
| eyes | separate eye mesh (130 vertices) weighted **half to `bone_L/R-eye`, half to `bone_head`**; eye joints 0.35 in from GH3's eyeball centres, with the head joint placed so that RB3's head-to-eye offset (0.24 in off) lands there | no eyes (skull) |
| lids | upper lid weights on `bone_X-lid` (not `-blink`), lower on `bone_X-eyelid-low`; lashes rigid on `bone_X-lid` | - |
| face | GH3's weights carried over: jaw, lips (`liptop_*`, `lowlip_*`, `lipcorner`), brows; cheeks and nostrils folded into the head; face joints near RB3's head-relative offsets (0.2-0.6 in), not at GH3's face bones (lips 0.9-1.2 in from them) | jaw only (head, jaw, neck, collars) |
| hands | separate hand meshes, every finger segment weighted (1-4 influences); finger joints in the hand's own layout | the same, every segment |
| body | RB3 names incl. `bone_X-collar`, `shoulderTwist2-4`, `deltoid`, `foreTwist1/2`; arm and leg segments keep GH3's sizes | posed onto RB3's proportions |
| hair | one merged rigid mesh on `bone_head` (some `spine3`); no CharHair, no hair bones | cowl on head/neck/shoulders |

How that differs from ours (gh3 bind before 2026-11-19): our face joints sat at RB3's offsets
from GH3's head joint, so RB3's eye joints were 0.9 in (Casey) to 2.3 in (Johnny) from the
eyeball centres (Axel 1.8) and the eyeballs, all on the eye joints, swung out of their sockets
when the game turned the eyes. Deluxe instead moves the head joint so the eye offsets fit,
and halves the eye rotation. Our hands kept GH3's finger joints while the game puts RB3's
fingers at RB3's (smaller) offsets from the hand: each finger segment landed 1.5-2.5 in inside
the palm and the knuckles folded (the jagged hands); on RB3's rest skeleton the old export
already shows the steps (`render.py --rb3-rest --focus bone_R-hand.mesh:7`). Grim avoids that
by being bound at RB3's rest; Casey's hands are close to RB3's size. Deluxe's materials and
textures are simpler than ours (512 cap; ours keep 1024 and the normal maps).

## Fixes (2026-11-19)

`gh3gltf.py` defaults now:
- `--face-fit eyes`: the head joint is bound where RB3's head-to-eye offsets put the eye
  joints on GH3's eye bones (the eyeball centres); every face joint at RB3's offsets from it, so
  the face is still rigid with the head at rest. The cost: the head sits that much lower and
  back on the neck in game (Axel 1.8 in, Casey 0.8, Judy 1.3, Lars 1.9, Johnny 2.3).
  `--face-fit rb3` is the old placement.
- `--eye-weight 0.5`: half of each eyeball's weight moved to the head, as Deluxe's Casey (1 = old).
- hand fit (`--no-hand-fit` for the old): each hand's vertices are scaled about the hand joint
  so the knuckle line reaches RB3's (along the palm by the finger roots' distance, across by
  the knuckle spread), each finger segment moved onto RB3's joint (hand-relative, carried by
  GH3's hand) and scaled along its bone to RB3's length, and the finger joints bound there. Axel:
  palm x0.74 long, x0.69 wide. Shared with gh2gltf (`gh2gltf.hand_fit_transforms`).

In game (Axel 1, `[GH3] Axel new` beside `[GH3] Axel old`, 20th Century Boy on vocals twice
and on guitar, `--test_random_seed=21`, worktree build; the guitar runs' cameras gave no
fret-hand close-ups, so the hands were judged on the mic hand): the old eyes bulge out of the sockets as
white rings with the irises rolled away; the new ones sit in the sockets, irises visible
under the lids (the singing squint). The old mic hand is a fist of blocky, stepped finger
segments; the new hand wraps the mic with separate fingers (smaller than GH3's). The head sits
lower on the jacket collar (expected, 1.6 in) without looking wrong in the close-ups.

## Batch (2026-11-19)

`python -I tools/gh3/dropin.py` (all of `gh3_meta.ROSTER`; `--no-extract` to skip the GoD;
`--jobs 4`) builds 23 outfits, each in its default colour, in about a minute: the 16 guitarist
outfits, Slash, Tom Morello, Grim Ripper, God Of Rock, Lou (`Satan`) and Lou 2 (`Satan_2`, GH3's
"Thick Izzy" puppet), and Skeleton. Names come from GH3's character profiles in qb.pak (QB
`name` + `fullname` strings, outfits as wide `name` + `id`): GH3 spells them "Lars Umlaut" and
"God Of Rock"; Lou's two outfits are `satan` and `satan_puppet`. `gh3_meta.NAMES` overrides
four (the user's choice, 2026-11-21): "[GH3] Grim Ripper 2" (apart from Deluxe's own
`prefab_grim`, "[GH3] Grim Ripper"), "[GH3] Lars Ümlaüt" / "... 2" (GH2's spelling, so both games'
Lars match) and "[GH3] God of Rock". All converted with
`[SUCCESS]`, 0 validator errors; 141 MB of milos (1.1-12.7 MB; the big ones are glTFMilo's
per-material texture copies). BoneMan_* are left out (debug bone figures, not characters).

- Portraits: most photos are DXT1, not DXT5 (Judy, Lars, Midori, ...): their blocks get an
  opaque alpha half. `CROP_X` per pak centres the face. Skeleton_1's photo is Xavier's, so its
  portrait is rendered from the model (`RENDER_PORTRAIT`).
- `names_gh3.txt` beside GH2's `names_gh2.txt` (band3 reads `names.txt` and every
  `names_*.txt`).
- The face fit's head drop per outfit is in the report: 0.3 (Midori) to 2.3 in (Johnny) and
  3.3 in for Lou (his face sits high on a long head). Lip pivots end up 0.5-1.9 in off GH3's
  (Lars and Lou the most), lids 0.9-1.5 in.

In game (`out/gh3_batch_user_data`, the worktree build, GH2's 19 beside GH3's 23 with
names and portraits; `--test_random_seed=21`; 20th Century Boy on autoplay): Judy 1 vocals
(face lit and textured now, eyes in the sockets), Johnny 1 vocals (head sits on the neck, no
visible drop or gap in close-ups), Slash guitar (hands on the neck, hair and hat fine), God Of
Rock bass, Axel 1 vocals, and a 3-player song with Lars 2 (vocals), Lou (drums) and Midori 1
(guitar). Mouths opened cleanly with `--lip-damp 0.5` in every close-up seen; Axel's lids are
open in neutral close-ups and close in the singing squint, so the low lids seen before were
the squint animation. Heaps at song start: main 57.5-59.2 of 127.8 MB free, char 21.2-21.9 of
30.5 MB (the largest free char block fell to 6.3 MB after several loads).

## Gender rest (2026-11-20)

`tools/ghcheck` (an offline replay of RB3's clips on the converted milos) found that the game
doesn't pose a character on skeleton.milo's rest: `BandCharacter::SetDeformation` applies the
gender's deform clip (`char/main/shared/gen/deform.milo_xbox`) and the face servo puts the face
joints at the gender's viseme `Base` every frame. skeleton.milo is the male rest; a female's
face joints sit 1-1.8 in off it and her finger, hand and arm offsets differ too. Judy 1 was
bound against the male offsets, so in game her lids, brows and cheeks were dragged about an
inch (the flat white patch over the eye in vocal close-ups) and her finger joints moved off
the hand fit (the jagged knuckles). `gh2gltf.Skeleton(path, gender)` now builds the game's rest
for the gender (`tools/ghcheck/rig.py`), and both drop-ins and `gh3gltf.py`/`gh2gltf.py`
(`--gender`, default from the meta tables; `skeleton` = the old rest) bind against it. The
male rest moves by < 0.6 in (the male Base), so male characters barely change on a rebuild.
Judy 1 rebuilt 2026-11-20 (before: `gh3-work\fix\gender\before`): face and finger joint misfit
1.24 in → 0. Still open there: body joints stay at GH3's positions by design (gh3 bind), so
the shoulders tear where the game pulls the upper arm 2.4 in (and knees 4.2 in, female thighs
are 5.3 in longer than skeleton.milo's); the top's sleeves are weighted to spine3 (torso
accessories folded) and the upper-arm twists.

## Head shape and the eyes (2026-11-20)

The venue captures (native view, 4 venues) showed torn lids and eye whites through the face on
male characters (Axel 1, Johnny Napalm, Lars) that ghcheck didn't flag. In the captures their
eye pivots (`bone_X-eye-base`, which carries the eye and the upper lid) sat 0.98 in from the
rest they were bound at: at the female head shape's place, while Judy and Casey sat at the
male's and Xavier at skeleton.milo's. RB3's `BandCharacter::DeformHead` shapes the head
(`BandHeadShaper`: `head_<gender>_clips.milo` `base` plus the description's eye, nose, mouth,
chin and brow sliders, on the head mesh and on the eye-base, lid-blink, eyelid-low-blink,
brow eyeshape, jaw_base and teeth bones) only for an outfit with a `head.mesh`, so a headless
prefab kept whatever its pooled BandCharacter last had.

- band3 (`src/Hooks/custom_characters.cpp`) now gives a headless character its gender's
  neutral shape after DeformHead (checked in game: Axel's and Judy's eye pivots on it to
  0.00 in).
- `tools/ghcheck/rig.py` poses that shape in the rest, and so the converters bind against it
  (`gh2gltf.Skeleton`): GH3 face fits put the eye joints on the eyeballs at the shaped
  offsets; GH2 lids are bound at them.
- The descriptions' head sliders are 0.5 (BandHeadShaper's neutral; 0 is each one's far end,
  e.g. the eyes 0.24 in low), in case the game shapes a head over them (a user's
  `head_custom.milo`).
- ghcheck now runs CharEyes (the eye look-at within the eye shape's limits, the game's lid
  tracking and clamping, read from its code) and flags eyeballs poking through the skin.
  Left after the rebuild (`Desktop
b-imports\ghcheckefore_after.md`): blinks (GH2 lids
  turn about RB3's eye pivot, inches off GH2's eyeballs; GH3 lids half on their lid bones) and
  sideways looks on half-weighted GH3 eyeballs (pokes 0.1 in).

## Own bone lengths (2026-11-20)

The gh bind keeps the GH body's proportions while the game drives RB3's bone lengths (the
gender's deform rest): the mesh was pulled between the two, tearing at shoulders, collars and
knees. RB3's clips only turn the limb joints (every body clip sets `bone_pelvis.pos`; no spine,
clavicle, arm, leg, neck or head joint gets a position; only IK targets, instrument and mic
bones do), so the game can pose each character on its own lengths instead:

- `tools/gh2/lengths.py` writes `gen/<prefab>.lengths` (both drop-ins, `--lengths full`, the
  default): each body joint's bind position relative to its RB3 parent in the parent's bind
  frame (pelvis, spine1-3, neck, head, clavicles, upper arms and their twists, forearms and
  their twists, hands, thighs, knees, ankles, toes; 30 joints; head's RB3 parent bone_head_nod,
  unbound, is carried at its rest offset). The face (RB3 offsets from the head by design) and
  fingers (the hand fit binds them at RB3's offsets) are left alone.
- band3 (`src/Hooks/custom_characters.cpp`, the `CharIKScale::CaptureAfter` hook) sets them
  after `BandCharacter::SetDeformation` poses the description's deform and before it captures
  the pelvis height scale (`pelvis_height.ikscale`) and the hand IK's arm lengths
  (`CharIKHand::MeasureLengths`), so both follow the character: clips' pelvis heights are
  scaled to its legs, and the venue's CharIKHands (rigging/guitar_rh, drum, keyboard, vocal)
  put its hands on the neck, strings, sticks and mic with its own arms.
- Offline (`tools/ghcheck/check.py --lengths`, `ownlen.py`; Desktop\rb-imports\ghcheck\ownlen):
  the 42 characters' scores sum 9882 -> 5074 (full) / 8145 (partial: clavicles, shoulders and
  upper arms only); rest tearing from 60-870 in2 to 0-100. Standing feet land within 0.3 in
  of the floor (median) for all but Lou (-5.5, was -9.4); Judy, Midori, Casey, Axel no longer
  sink 1.2-3.6 in. Drummers' seats move by the pelvis scale (-5.4 to +4.8 in: GH2 Alterna,
  Goth 2 lower, Grim, Funk, Punk higher).
- In game (venue captures out/venue_caps_len, small_club_15, 20th Century Boy; A without the
  sidecars, B with): the captured bones have the sidecar's lengths (Axel's upper arm 11.96 in,
  RB3's 6.23), the face joints the same offsets from the head in both; stretched edges per
  capture Judy 125 -> 58, Lou 171 -> 64, Axel 50 -> 52; Lars's shoulder spikes and arms no
  longer tear; hands on the neck, strings, sticks and mic for Axel, Lars, Judy, Lou, God of
  Rock, GH2 Izzy, GH3 Izzy and Slash. Deluxe's GH3 Casey and stock characters aren't touched.

## Hair physics (2026-11-20; `dropin.py`'s default since the re-rooting below)

`gh3gltf.py --hair physics` / `dropin.py` (default; `--hair rigid` for none) turn the
accessory bones that hang off GH3's head into simulated `bone_hair_<where>-<n>` chains under
RB3's `bone_hair.mesh` (where RB3's own hair strands hang; it sits on the head joint), bound
with Y along the strand as CharHair::Simulate sets them, and write `<prefab>.hair.json`;
after glTFMilo, `tools/gh2/hairphys.py patch` rewrites its `hair.hair` (physics, hookups,
radii, tip lengths) and adds CharCollides. Outfits without hanging hair stay rigid, and
their milos are byte-identical to the rigid build's.

- **The accessory bones are per character.** All guitarist skeletons have the same 15
  (ACC_01..15, bone_map.json's "hair ..." and "torso accessory ..."), but each character
  parents and uses them its own way: Axel's hair on 104-111/118 (on the head), Casey's and
  Judy's hair also on 112-114 (on the head too), Grim Ripper's wings and cape on 104-113
  (on the clavicles/spine), Lou's tail on 116-118 (pelvis) and his beard/horns on 104/105.
  bone_map.json's descriptions are Axel's. The chains are found from the character's own
  parents: accessory bones whose accessory-only path up ends at the head.
- **RB3's hair, as found** (`char/main/hair/<g>/gen/*_resource.milo`): one or two CharHair
  per hair milo, strands rooted on `bone_hair.mesh` at the head's surface below the crown
  (back strands 2-3 in behind, side strands at the ears), 3-5 points of 2-3.5 in. Male long
  hair (`hair_long.hair`): stiffness 0.1, torsion 0.8, inertia 0.5, gravity 1, weight 0.7,
  friction 0 (the hat variants stiffness 0.2, inertia 0.6; female long 0.04/0.1/0.8/1/0.5/0).
  Point radius 0.5-1 (outer 1-2.5). Hookup flags: back strands 0xB9, sides 0xD8/0xE0,
  fronts 0xD2-0xEE. The hair milos hold **no CharCollides**: the head milo
  (`head/<g>/gen/head.milo`: face 0x40 and nose 0x40 cigars, forehead 0x04 and head 0x08
  spheres on bone_head, neck 0x80 cigar on bone_neck) and every torso (back 0x01 r10 and
  chest 0x02 r9 spheres on spine3 (back's centre in front of the spine: one big sphere round
  the upper body), shoulder cigars on the clavicles, arm cigars on the upper arms: left 0x10,
  right 0x20; 34 jackets add `collar.coll` 0x81 on spine3) do. BandCharacter::AddObject
  gathers every outfit's collides and hands them to each CharHair (`Hookup(list)`, sorted
  by radius); a strand keeps a collide when flags match and, per point, when it can reach
  it (the recompiled `CharHair::Hookup`). Shapes: CharCollide rev 7 (Load in the decomp):
  1 sphere, 3 cigar along its X from l0 to l1, radius r0 to r1; RB3's are fitted to their
  mesh at load through 8 vertex indices (`mesh`); ours have no mesh, so the radii stand.
- **Collides for a headless prefab**: it loads neither head nor torso milo, so the
  character's milo carries RB3's set itself: `hairphys.fit_collides` takes RB3's head and
  naked-torso collides (plus a jacket's collar) for the gender and moves each onto the
  character in its parent bone's frame: the body part's 5-95th percentile extents (vertices
  the bone leads; for the clavicles, those nearest the clavicle segment) on RB3's mesh
  against ours give a per-axis scale and centre. Then `fit_to_rest` shrinks a collide (to
  60% at most) that holds a hair point of a strand hooked to it at the bind, since the hair
  rests where it was modelled; before that `clear_tips` pulls a strand's last point in along
  its bone (to 40% at most; the bone keeps its direction, so nothing changes at rest) when
  it rests inside a collide it hooks (hair lying on the shoulders). The female naked torso
  has no collides, but every female top carries the same inlined set (back, chest, both
  breasts on spine3, shoulders, arms; `rb3_collides` reads inlined subdirs): the tube top's,
  fitted against the female naked torso. (Female collars are chest-flagged and few: none.)
- **First try (779db48), in game**: GH3 roots its strands at the crown with 5-7 in bones
  where RB3's start low on the head, so in hard head throws (20th Century Boy's start) a
  strand swung over the top and across the face and a fringe card flipped over the
  forehead (hair-mesh edges up to 6.4x; `out/hair_caps`).
- **Re-rooting** (`hairphys.reroot`, `gh3gltf.Exporter.resample_hair`): each chain's line
  (its GH3 bones and the tip past the last, from the vertices that bone leads) starts its
  simulation where it comes down to 1 in below GH3's eyes (RB3's roots sit 0.7-2.6 in
  below the eyes) and is split there into points of ~3 in (`SEG`); the part above is rigid
  on the head. The mesh's weight on the old chain moves to the new joints by where each
  vertex lies along the line (projected; the head's above the root, blended over 0.75 in
  either side; neighbouring joints blended over a quarter spacing), then
  `smooth_weights` blends the strands' and the head's weights over each hair mesh's
  neighbouring vertices (2 passes, half own; coincident seam vertices count as neighbours)
  so cards that bridge two strands don't tear where the strands part. Weight changes don't
  change the simulation, so this was tried offline first: the 19 captures of the first
  re-rooted build re-skinned with their own bone matrices (`venue_hair.py`'s dumps): hair
  stretch 4.65x -> 2.84x, draws over 3x 6 -> 0 of 57.
- **What stays rigid** (noted per chain in the glb's report): a chain that starts below the
  root level (beards: Axel 2's, God of Rock's, Lou's; Lars 2's beard and moustache), never
  reaches it (fringes on the brow, horns, Johnny's mohawks, Xavier 2's quiff, Izzy 2's
  spikes, Midori 2's big pigtails), hangs less than 3 in below it (Judy's short locks),
  sticks out more than it hangs (drop under 60% of its length: Judy 2's lock, Midori 2's
  pigtail end), hangs in front of the face, or leads under 8 units of skin weight (Lars 1,
  Lars 2: their hair hardly follows the chain in GH3 either). A chain mostly in
  hair-template meshes loses the last bones that aren't (Slash's third bones lead his
  jacket's lapels).
- **Rigid after the in-game check** (rules added from what the head-frame views showed):
  face-framing locks whose hanging part lies less than 2 in behind the eyes, i.e. in front
  of the ears (Judy 1's long lock, Casey 2's and Midori 1/2's side locks, Slash's right
  front curtain: they swung across the mouth and cheeks); strands hanging more than 15 in
  below the root (Casey 2's 17 in ponytail whipped round in front of her neck; RB3's
  longest hang ~13.4 in); chains whose rigid part is over 1.5x the swinging part (Midori
  1's tied pigtails: the end hinged sideways); chains in mostly non-hair-template meshes
  (Izzy 1's skin-shaded hair, also weighted to his neck, spine and clavicles, tore at the
  shoulders: 15 of 40 hair draws past 3x).
- **Simulated** (final drop-in): Axel 1 (side L/R 2 points, back 4), Axel 2 (the same under
  his cap), Casey 1 (sides 3, back 4), Slash (left side 3, back 4; his right front curtain
  stays rigid, as GH3 hangs it in front of his face), God of Rock (sides 2, back 4). The
  other 18 are byte-identical to the rigid build. Remaining bind overlaps (radius
  included): Casey 1's tips 0.5 in into the arm cigars, Slash's 0.6 (pushed out on the
  first frame; the arms move away in play).
- **Checking it in game** (`tools/ghvenue/venue_hair.py`): from venue_closeups' draw dumps,
  every posed vertex moved into the head's bind frame (the inverse of the head bone's
  skinning matrix), so what's rigid on the head lands where it was bound; reports hair
  vertices that come in front of the face (`cover`), how far the hair swings, the hair
  meshes' stretched edges, and draws the head from the front and side flat-lit, hair
  coloured, stretched faces red: venue lighting (black-outs, colour washes) made the
  close-ups unreliable for this. Axel 1, same venue/song/seed, 6 points x 4 captures 5
  frames apart (`out/hair_caps2`): first try 54 hair vertices over the face in 18 of 19
  captures (a strand across the eye, the fringe flipped up), swing up to 24.7 in, stretch
  5.67x; re-rooted + smoothed: 0 over the face in 17 captures, swing up to 18.8 in (the hair
  still visibly swings), stretch max 3.04x (one draw, 2 faces). `axel_before_after_headframe.png`.
  Same song with the cast (only the ten hair characters and RB3's own visible, player 1 on
  vocals, the band random; `out/hair_caps3`): Axel 2 0 over the face, swing 14 in, stretch
  2.2x; Casey 1 1-3 vertices of her face-framing locks at the jaw in 6 of 15 captures, swing
  10.5 in, 2.1x; God of Rock 0, 10.9 in, 2.2x; Axel 1 (final) 1 vertex at the cheek in 1 of
  21 captures, 15 in, 2.6x; Slash (final) 1 vertex in 11 of 20 (his rigid front curtain's
  edge), 14.2 in, 2.7x. Before the rules above: Judy 1 60 vertices over the face (all 21
  captures), Casey 2 74 (18 of 20), Midori 2 49 (4 of 21, 3.7x), Slash 38 (13 of 19),
  Izzy 1 29 (16 of 20, 4.1x), Midori 1 a pigtail end at 4.2x. Song-start heaps the same as
  rigid (main 58.8-59.2 MB free, char 23.6-24.3 MB, across all runs). Frame cost (Slash as
  player 1, the same stage, `venue_run.py --stats` over the captures, 120 Hz console
  session): game frame mean 9.19 / 9.17 ms, p50 8.24 / 8.24, p95 10.17 / 10.09 (physics /
  rigid): none measurable.
- **ghcheck** (own lengths, 23 GH3 outfits, before = the rigid drop-in): every score
  unchanged (total 3742.25).

- **Flaring and folding cards** (2026-11-23): GH3's hair cards are coarse, so one triangle often
  spans the scalp and a strand point 3 in down, or two points; in hard head throws the points
  turned apart and the cards flared and folded over. Measured offline at the console's 30 steps
  a second over clothsim.py's clips (guitar and drums, fast_spazz/fast_banger/medium_rocker),
  counting adjacent hair faces whose normals turn from facing the same way (dot > 0.5 at the
  bind) to opposite (< -0.2), faces stretched past 2.5x/3x their rest edges, and hair vertices
  that come into the face's box in the head's frame. Stiffness, inertia or torsion changed the
  folds by under 20% (Axel 1: 5110 fold events at 0.1/0.5/0.8, 4058 at stiffness 0.2), a wider
  root or joint blend not at all; fewer, longer points and wider weight smoothing did:
  `hairphys.GH3_SEG` 4.5 in (was SEG, 3) and `GH3_SMOOTH_ITERS` 8 (was 2), GH3 only (GH2's
  re-rooted hair keeps SEG/SMOOTH_ITERS). Before -> after (fold events / faces past 3x / hair
  verts into the face / swing p99 mean, max in): Axel 1 5110 / 4 / 0 / 5.5, 19.1 -> 670 / 0 /
  0 / 3.4, 14.0; Axel 2 4374 / 2 / 0 / 4.1, 17.9 -> 300 / 0 / 0 / 2.6, 13.5; Casey 1 922 / 0 /
  107 / 5.4, 13.7 -> 148 / 0 / 50 / 4.0, 13.0; Slash 1784 / 0 / 546 / 6.9, 17.1 -> 330 / 0 /
  554 / 5.3, 14.2; God of Rock 3062 / 1 / 7 / 7.1, 21.0 -> 606 / 0 / 3 / 5.5, 18.5. The hair
  swings a quarter to a third less, still up to 13-18 in. The rigid/simulated choices don't
  change (the rules don't depend on the spacing); the 18 rigid outfits are byte-identical.
  In game (venue_hair.py on native view captures, 20th Century Boy): Axel 1 stretch max 2.71x
  -> 2.30x (swing max 15.7 -> 10.5 in, nothing over the face); after: Casey 1 2.86x, 4 vertices
  of her face-framing locks at the jaw in 3 of 12 captures (as before); Slash 1.92x, 1 vertex
  (the rigid curtain's edge) in 8 of 10; God of Rock 2.37x, none; no draw past 3x.
- **Slash's right front curtain stays rigid** (2026-11-23): simulated (EAR_BEHIND_EYES relaxed
  for it) it brought 34% more hair vertices into the face's box offline (743 against 554), and
  in a CharHair of its own at stiffness 0.3/0.5/0.7 (inertia 0.4/0.3/0.2) still 731/693/718: a
  lock hanging 0.7 in behind the eyes stays put while the head turns into it, however stiff.
- Grim Ripper's wings: "Wings" below. The GH2
  outfits ship their own CharHair objects; `gh2gltf.py --hair physics` (2026-11-21) keeps
  them, with these rules: [GLTFMILO_NOTES.md](../gh2/GLTFMILO_NOTES.md), "GH2's own hair and
  cloth physics". GH2 Grim's wings (`bone_L/R-wing01..03`) are animated by a `wings.drv`
  CharDriver, not simulated, and his robe has no bones of its own (a CharPosConstraint on the
  hems; cloak bones exist only in his animations): both stay as they were.

## Wings (2026-11-22; `dropin.py --cloth auto`, the default: Grim Ripper only)

`gh3gltf.py --cloth physics` simulates the accessory chains a character hangs off its body
rather than its head (`find_cloth_chains`, `resample_cloth`); `dropin.py --cloth auto`
turns it on for `gh3gltf.CLOTH_DEFAULT` (`ripper_1`), `--cloth rigid` for the build before.

- **Grim Ripper's chains** (Ripper_1, `gh3_guitarist_ripper`): ACC_01 / ACC_02 (104/105) sit
  on the collars at the upper back, 2.7 in either side of the spine, and lead the wing bases
  (~107 weight each, shared about half with Chest = spine3). Each branches into an upper wing
  arm ACC_07 > ACC_08 / ACC_09 > ACC_10 (up and out to the wing's top edge at z 70, then out
  and down 45 deg; it leads the big outer feather fan out to x 43 in: ~53 weight) and a lower,
  hanging feather layer ACC_03 > ACC_04 / ACC_05 > ACC_06 (behind the arms, down to z 42;
  ~22 weight, ACC_04/06 leading next to nothing). No accessory bone leads his robe or the
  tan back panel (Stomach, Pelvis, Thighs); ACC_11..15 on Stomach_Lower lead nothing. GH3
  hangs part of his right robe sleeve on ACC_05 (vertices shared with Forearm_R, the bicep
  twists and Stomach): the left side doesn't.
- **Rooting**: a root that branches stays rigid (ACC_01/02 fold onto the clavicles, then
  reweight.py's "far" rule moves the far part to spine3, as before); each branch is a strand
  of GH3's own joints and weights, `bone_hair_cloth_wing_L/R-01..02` and
  `bone_hair_cloth_cape_L/R-01..02`, parented to **spine3** (`CLOTH_ROOT`; the clavicles turn
  with the arms, which is what tore the shoulders before), hinged at ACC_07 / ACC_03.
  RB3's CharHair pulls each point towards straight on from its parent segment (the
  decompilation's SimulateInternal), so a chain's own bends would be straightened: chains of
  more than two joints stay rigid, and the last joint's tip lies straight on from its segment
  (so the mesh rests as bound), as far as the strand's vertices reach (wings 17 in past
  ACC_08, the feathers 4-6 in past ACC_04). Weight a strand leads on a vertex the body also
  holds (>= 10% on a bone other than spine3 and the clavicles: the sleeve on ACC_05, 141
  vertices with little weight) stays where the rigid build has it.
- **Kind and physics** (`CLOTH_PHYSICS`, two CharHairs `wings.hair` and `cape.hair`): a strand
  falling less than 0.8 of its length is a wing (the upper arms fall 0.68), the rest capes
  (the feather layer 0.87; RB3's capes 0.9-1.0). Wings stiffness 0.3, torsion 0.8, inertia
  0.4; feathers 0.12, 0.5, 0.5; gravity 1, friction 0, no slack. RB3's own: strands that stick
  out hold at 0.3 (feathers) to 0.7 (a windbreaker scarf), capes 0.04 / inertia 0.7 on
  exo_spine3 (`capedracula_silk`: 5 strands of 3 points, hookup 0xF39, radius 4).
- **Collides and hookups**: hairphys's fitted RB3 head/torso set plus the legs' (the feathers
  reach within a foot of the pelvis; the hips were skipped, too few pelvis vertices under the
  robe), wing/cape vertices left out of the fit. Every strand hooks the back and its own
  side's shoulder and arm (0x11 / 0x21) and the legs (0xF00); point radius 1. No point rests
  inside a collide at the bind.
- **Offline**: ghcheck (own lengths; it carries strands rigidly on their parent): score
  267.09 -> 266.91, shoulders 524.6 -> 505.9, torso 190.0 -> 200.6 (the wing base's spine3
  region). `tools/ghcheck/clothsim.py` (new: RB3's CharHair step over guitar and drum body
  clips, the milo's collides) chose the physics: wings at 0.15 / inertia 0.6 came round in
  front of the body in the jumps (7 vertices more than 3 in ahead of spine3; rigid 0) and
  stretched faces past 3x; 0.3 / 0.4: none ahead, guitar stretch 2.9x, strand vertices in the
  body 0.08 a frame (rigid placement 0.07; max 5 against 4), swing p99 3.5 in a frame (max
  18.8) at RB3's 60 steps a second. band3 steps CharHair once per game frame with RB3's 60 fps
  step and the game ran capped at 240 fps in the console session, so in game the strands
  settle four times faster: `--rate 240` gives swing p99 1.35 in (max 8.1), inside 0.08 vs
  0.07, none ahead. Drums: nothing inside or ahead; 3-4 faces at 3.7x come from the seated
  body pose (the same with the strands near-rigid).
- **In game** (2026-11-22, main's build, Deluxe mod_nohud, native post effects off, ¡Olé!
  from Quickplay, player 1 Grim on guitar and drums, small_club_15 and arena_04, 10 points x
  4 screenshots 4 frames apart; `Desktop\rb-imports\gh3-work\wings_ab`, v2_* = the final
  physics): the camera cuts differ between runs (seed 21 doesn't fix them), so shots are
  compared by kind. Wings move between a burst's frames in the guitar and drum close-ups; no
  tear at the wing roots or shoulders, the raised drumstick arm passes in front of the far
  wing, nothing through the body. The arena hardly frames the drummer. Heaps at the song's
  start the same as rigid (main 50.4/45.9 MB free in club/arena, char 24.1/22.9). Frame cost
  none: both builds hold the 240 fps cap (game frame p50 4.05 / 4.08 ms, p95 6.05 / 5.84).
  The replay tool in main's out\ predates `--dump-draws`, so venue_closeups/venue_cloth
  couldn't count vertices in game; clothsim stands in for that.
- **At the console's rate** (2026-11-23): the "once per game frame" above was wrong for
  venue characters (band3 stepped hair once per venue poll, up to 210 a second at 240 Hz,
  with the step rescaled) and is gone: `console_hair_physics` (on by default) steps every
  CharHair at the console's 30 a second of f = 30 at any frame rate, and clothsim now does the
  same by default. Re-checked with clothsim at 30 against 60 (one clip per set, guitar and
  drums; `Desktop\rb-imports\physics_fix\gh_rate_table.txt`): Axel 1/2, Casey 1, Slash, God
  of Rock and the wings within a few percent of the 60-step numbers they were picked at (inside,
  ahead, swing, stretch); nothing new goes into the body, comes round in front or tears, so
  the rules and physics stand (Slash's strands sit in the body about twice the rigid build's,
  at 60 as at 30, as accepted in game).
- **Open**: The wings are cards round a two-joint strand: a
  wide fan can't fold. Lou's tail (ACC on the pelvis) would go through the same path
  (`--cloth physics`), untried.

## Lighting (2026-11-20)

In the venues every converted character (GH2 and GH3) looked flat and evenly lit next to
RB3's own. Not pre-lighting: glTFMilo's Mats read `use_environ` true and `prelit` false, as
RB3's do, and the native view's captures show the game drawing them without PRELIT, with the
same lights (one point light in the small club, no ambient box) as the stock band. The cause
was glTFMilo's specular, (1, 1, 1) at power 0 with no map, which RB3 floors at 0.5: each
point light added ~0.4 of its colour over the whole lit side (GLTFMILO_NOTES.md, "Materials
and textures"). The option words of the stock characters' draws differed in SPECULAR_MAP (and
RIM_LIGHT on skin, NORM_DETAIL on skin and hair).

The fix gives each Mat its game's specular (tools/gh2/matlight.py): the GH3 material's
specular map (the third texture of the character templates), and from its pixel-shader
constants, which share one layout across the character templates (852105c8, acd09a98,
96a8d9b5, f650e1a3, dd4d7730, 9c2d3c81): `ps[1]` the diffuse colour (mostly 1, 0.85-0.9 on
some clothes, 0.58 on God of Rock's beard), `ps[7]` the specular power (2-255), `ps[8]` the
specular colour; the hair template's `ps[1]` diffuse colour (0.36-0.81), `ps[2]`/`ps[4]` a
broad and a tight highlight colour (powers 90 and 100 in `ps[3]`/`ps[5]`). GH2 Mats (rev 28)
have specular maps and powers (30-100) with a zero colour; their maps carry it. Powers are
capped at 60 and the colour scaled so RB3's normalised peak is no more than at power 10 (GH's
highlights aren't normalised; at 60-100 GH3 skin shone like wet plastic); skin gets RB3's skin
rim (0.925, 0.157, 0.027) power 3, hair RB3's hair power with GH3's colours (or RB3's).

A/B in game (small_club_15 and arena_04, God of Rock, Judy 1, GH2 Johnny Napalm, Deluxe's
Casey and the stock filler band member): the lit side now falls off with the light's angle,
the far side goes dark as the stock characters' do, coloured stage lights tint them, leather
and vinyl get narrow highlights; God of Rock's white hair and the GH skin no longer glow.
The drop-ins grew 51 MB in all (spec maps at 512 a side at most, DXT5, one per material);
every other object is byte-identical. Still different from RB3's own: no AO in the vertex
colours (glTFMilo writes them white with a normal map; baked since, "Ambient occlusion" below).
The pore/hair detail and the chrome's environment map came next (below).

### Detail normal maps and environment maps (2026-11-21)

How RB3 does it: the skin Mats (char_shared's `head_naked`, `torso_naked`, `legs_skin`,
`feet_*_skin`: shader variation 1) name `poredetail_norm.tex` as their normal detail map,
tiling 9, strength 1; nearly every hair resource milo's hair Mat (variation 2) names
`hair_detail_normals.tex`, tiling 7, strength 0.3-0.4 (buzzcuts and dreads `fro_detail_norm.tex`,
which those milos carry themselves). Neither texture is in any outfit milo: both live in
`char/main/shared/gen/colorpalettes.milo` (a RndDir of shared textures and cubes) and the Mats
find them by name. Environment cubes are on the instruments only (no RB3 clothing Mat has one):
`instruments.cube` (colorpalettes too) with tail bytes 1, 0, i.e. environ_map_falloff on,
specmask off (RndMat +0x11f/+0x120; `milo.read_mat`'s `tail_unk0`); the trash kit's
`drum_shell.cube` (in its own milo) with 0, 0. The shader adds `cube.rgb x cube.a`, times
(1 - N.V) with the falloff, to the diffuse texture before lighting (out/research/m2_shader_ucode.md 6).

What `matlight.patch` now does (nothing copied: the Mats only name RB3's objects, +50 to +200
bytes a milo): every skin Mat (variation 1) and hair Mat (2) with a normal map gets RB3's detail
map, at a tiling that keeps the detail the size it is on RB3's: RB3's tiling times the Mat's own
inches of surface per UV unit (sqrt(world area / UV area) over its meshes) over RB3's (17.4 on
its heads, 33.1 on its hair). GH skins come out at 6-35 (the body atlases' UVs are coarser), GH
hair at 1-12 (its cards repeat a strip of texture). A hair Mat gets it only where its cards'
strands run down v, as RB3's hair and the detail map's do (area-weighted over the cards that
hang); GH2 rock1 hair2 and GH3 casey_2 m06, lars_2 m16, midori_2 m06/m07/m08 don't and are
left without. In all: 74 skin and 40 hair Mats over the 42 (GH2 Grim and GH3 Casey 1, Ripper
and Skeleton have no skin Mat). Metal
gets `instruments.cube` with RB3's instrument flags: GH2's Mats that have an environment cube
in the source and a mesh using them (punk1 chrome, glam1 spikes, metal1 spikes, alterna1 belt,
alterna2 chrome and chrome2, deathmetal1 chrome; rock2's belt mesh uses its body Mat, so its
`rocker2_belt.mat` isn't exported), and GH3's materials on the SkinShaderEnvMap
(96a8d9b5) and SkinShaderEnvMap_VertexColor (9c2d3c81) templates (Judy 1 and 2's m06, Slash's
m13). The symbols change a Mat's length, so the patch rebuilds the Mats and the block table;
every other object keeps its bytes (checked after writing).

In game (small_club_15 and arena_04, Johnny Napalm GH2, Judy 1, Slash, stock band members): the
game resolves every name (native view captures: NORM_DETAIL on the GH skin and hair draws with
c106 = strength, the computed tiling; ENVIRON_MAP and ENVIRON_FALLOFF on the chrome). Compared on
the same frame with the option bit cleared in a copy of the capture: the hair gets fine strand
striations in its highlights; the skin detail only bends the skin shader's specular, so it shows
only in highlights, and is as faint on the GH faces as on a stock RB3 face in the same frame.
**The native renderer doesn't draw environment cubes** (shade.hlsli leaves them out; stock
instruments don't reflect either), so the chrome looks as before there; with
`--renderer=emulated` punk1's studs and belt reflect, neither blown out nor missing.

### Ambient occlusion (2026-11-21)

How RB3 does it (rb3-xenon `rndobj/AmbientOcclusion.cpp`, `Shader.cpp`, `rnddx9/Mesh.cpp`;
`out/research/m2_shader_ucode.md` 3): the Milo tools bake each character mesh's occlusion into
its vertex colours as spherical harmonics of the cosine-weighted visibility: R the constant term
(0.886 where nothing is in the way), A, G, B the linear x, y, z terms as 0.5 + 0.5 t (in the
file's next-gen vertices the colour is a big-endian ARGB word, so the bytes are x, R, y, z).
Rays over the hemisphere (300 stratified directions over the sphere), a hit within 48 in counting
(d / 48)^2 of its light, front faces only, then each vertex averaged half and half with its
faces' centres. The shader's ENABLE_AO is on for a Mat that isn't prelit when the mesh's
`has_ao_calculation` (the Mesh's last byte, rev 38) is set and the venue's environment has AO
on: the ambient and point light 1 are dimmed by sat(1 + s (R / 0.886 - 1)), point light 0 by the
SH visibility toward it over a bare surface's (s = the environment's AO strength). No Mat setting
is involved. Stock meshes: every outfit, skin, hair and teeth mesh has it (hair is fairly dark,
R median 0.4-0.6; teeth 0.08, their fronts 0.66-0.86); the eyes and tongue are white with the
flag off.

glTFMilo set `has_ao_calculation` on every mesh with a normal map (all of ours) and wrote the
colours white, so A, G, B read as the direction (1, 1, 1): point light 0 was dimmed or not by
where it stood, which is what left some GH hands and faces black in the venue captures (same
frame with the colours white: `venue_closeups.py --white-vc`).

`tools/gh2/ao.py` (run by both drop-ins after matlight) bakes the same quantities for the whole
character in its bind pose: every mesh casts, rays pass the back of single-sided faces and the
texels an alpha-cut Mat cuts (the glb's alpha), a vertex's own faces are skipped (a coarse mesh
clips its own grazing rays), 1024 directions turned at random per point, welded across UV seams,
glTFMilo's splits and mesh boundaries, then RB3's face/vertex smoothing. The eyeballs stay white
with the flag off (GH3's by their eye weights, GH2's by name), eyeballs inside a head mesh
(Izzy 2, Morello) get the unoccluded values. The bind has the mouth shut, and baked that way
the lips left an open mouth black (the teeth and the mouth's insides that are part of the head
mesh, as in Axel's). So the character is baked a second time with the jaw open: every vertex
weighted to `bone_jaw` and the lower lip (`bone_lowlip_*` fully, the lip corners half) is turned
20 degrees down about the jaw joint, linear-blend by those weights, and after the bake the jaw
vertices' linear (direction) terms are turned back by the same blend so they read in the bind's
frame. Each vertex keeps the less occluded of the two bakes (R and direction terms together):
the open-jaw bake alone lit the teeth but creased what doesn't follow the jaw (God of Rock's
beard under the lip went from 0.67 to 0.45, a dark band in game; Axel's and Judy's chins
darkened by up to 0.3), so the second bake can only brighten. And the mouth's own
meshes (teeth and tongue by name, or meshes of at most 600 vertices and 7 in across whose
weights are on average at least 0.3 on the jaw and lip joints: GH3's teeth and mouth bags,
Rockabilly's; never a
moustache, beard or hair) only take occlusion from each other, so the back teeth are still shaded
by the front ones and the mouth bag but not by the lips. About 5-20 s a character (Embree through `embreex` in the venv). Only the
vertex colours and that flag change; ghcheck reads neither.

### Base colours (2026-11-21)

`ps[1]`, which matlight applies as each Mat's colour, checked against GH3 itself:

- **The shaders.** `DATA/COMPRESSED/FXFILES/MaterialLibrary.bin.xen` (raw deflate, 7.6 MB) holds
  GH3's compiled shaders with their D3DX constant tables. SkinShader's pixel shader: c1
  `m_psPass0MaterialColor`, c2 `m_psTansitionColor`, c3 `m_psDarkColor`, c4/c5 the transition's
  width and position, c6 `m_normalMapBumpinessPass0`, c7 `m_psSpecularPower`, c8
  `m_psPass0SpecularColor`, c9-c11 the edge colour, power and amount; HairShader's: c0
  `m_psLightWrapping`, c1 `m_psDiffuseColor`, c2/c4 `m_psRColor`/`m_psTRTColor`, c3/c5 their
  widths, c6 `m_psAmbientCutoff`, c7 `m_psMapInfluence`. Disassembled (Xenos microcode), both
  multiply the diffuse texture by c1 (rgb, and alpha) and use it nowhere else, with no x2 or other
  brightening: albedo = tex x c1, then a fresnel blend toward the edge colour, times the light
  (ambient + SH + directional light 0; the skin's lit/terminator/dark ramp multiplies the light,
  not the albedo). MapInfluence is the hair's normal-map strength, not a colour lerp. The
  VertexColor templates' pixel shader is the same; their vertex colour only shades light 0's
  shadow and the alpha.
- **GH3's pictures** (the paks' magazine photos, the portraits). God of Rock: hair texture 0.78
  mean x 0.36 = 0.28 albedo; the photo's hair is 0.72-0.86 (not clipped) while his skin (albedo
  0.34/0.23/0.17) is clipped at 0.96/0.92/0.87: the photo's light is about 2.8x, and hair and skin
  keep the ratio c1 gives (without it the hair would clip white like the skin). Slash's hat:
  a 0.5 grey texture x 0.10 = black, as in the photo; Lou's horns: 0.41-0.5 x 0.30, dark grey as
  in the photo; Axel's hair (0.44/0.81 on a dark brown texture) and Midori's purple hair
  (0.24-0.42) likewise read as in their photos.

So the multiply stays (no change to matlight's colours): God of Rock's hair is grey-white in
GH3's own model, made white in its pictures by GH3's brighter lights. What RB3 has no twin for:
the skin template's dark/transition ramp (`m_psDarkColor` 0.3-0.9 on the unlit side) and its
strong edge colour (`m_psEdgeColor` near white, amount up to 1.2: a white fresnel rim on skin and
clothes), which is part of why GH3's characters look brighter in their own game.

## Lou's hooves (2026-11-23)

Lou (`gh3_guitarist_satan`, Lou and Lou 2) stands on hooves: GH3's ankle bone is his hock, 14 in
up the leg, and his toe bone the pastern, 3.3 in above the hoof's sole with the hoof hanging
below it. On RB3's ankle and toe that 11.7 in hock-to-pastern lever swung the hoof 3-6 in under
the stage whenever a clip lifts the heel (stand_solo_norm clips; the lowest vertex over RB3's
standing clips spread -2.8..+1.2 in about the floor against the cast's -1.3..+0.2, the median
floored by `ownlen.py floor`). `gh3gltf.MAP_OVERRIDE` folds his hock into the knee (shin and
cannon bone rigid, the hock's angle as modelled), binds RB3's ankle at the pastern and leaves
RB3's toe at RB3's offset (nothing on it), so the hoof turns about the pastern, low as RB3's
ankle. Lowest vertex over the standing clips: p5/median/p95 -3.04/-0.04/+1.23 -> -1.01/-0.03/
+0.47 in, worst frame -6.3 -> -1.9 (`ownlen.py floor` raises the pelvis 1.7 in, not 6.2).
ghcheck (own lengths): Lou's score 206.6 -> 224.5 (new flagged regions at the pastern), area
flagged at rest 65.7 -> 36.9 in2; Lou 2 298.0 -> 295.4. Lou 2 shares the skeleton. In game
(after, native view captures, lowest hoof vertex against the stage): Lou -0.78..+0.45 in over
10 captures, Lou 2 -0.91..+0.03 but -2.56 in one.

## Drummers' kick foot (2026-11-23)

The drum seat stays RB3's (band3). In game (/execute, small_club_15, 20th Century Boy) the hi-hat
foot sits on its IK target, and the kick toe over its target by the toe joint's height in the shoe
on RB3-length legs (GH3 Casey 1.3 in), GH3 Judy 1 1.32 and Axel 1 -0.63; only GH3 Midori's
hovered (3.35-3.45 in), her leg at full reach. No offline FK model reproduced those heights, so
`tools/ghcheck/ownlen.py pedals` gates on the kick pedal's reach (calibrated on Midori) and lowers
only legs that can't reach it, by how much higher the FK kick toe sits than RB3's: the sidecar's
`drum_seat 0 <down>`, which band3 moves the seated pelvis by. Only Midori 1/2 (2.09/1.98 in): in
game Midori's kick toe +3.40 -> +1.35 in. Tried and dropped: lowering everyone whose FK toe sits
higher than RB3's (GH3 Judy 1 3.0 in and Axel 1 2.48 put their toes 1.7 and 3.1 in under the
pedal; GH2 Judy Nails 2 2.54 in, 0.7 under), and moving forward (Casey's toe 5.8 in past it).
Throne side views in game: no visible sinking at 2.1-3 in (the skirt or trousers cover the seat).

## Open

- Hair physics: the simulation runs one step per game frame at band3's frame rate (at 32 Hz
  in the harness; faster frame rates untested). Cards next to a strand's root flared out
  at the temples in hard swings (Axel): much reduced since GH3_SEG/GH3_SMOOTH_ITERS (above),
  not yet checked in game. Face-framing locks, pigtails, ponytails and Izzy 1
  stay rigid (above); simulating them would need face/neck collisions that hold a card's
  width, a ponytail-specific stiffness, or Izzy's body weights moved to the head. Slash's
  sides are asymmetric (left swings, right front curtain rigid). The back strands don't
  hook the face collides (as RB3's don't); with the roots below the eyes they don't reach it.
- Drummers: the kick foot's forward/back placement on the pedal (only its height is matched,
  "Drummers' kick foot"); the neck/collar band under Axel's chin
  still flags at the game's rest with own lengths (the neck's rest turn against the bind's).
- The lids: GH3's upper lid → `bone_X-lid-blink` at RB3's offset (Deluxe uses `bone_X-lid`);
  the new Axel's lids look low in the singing close-ups (squint or offset, unchecked).
- Jaw and lip joints stay at RB3's offsets, 0.3-2.4 in from GH3's (Lars 1 the most): the
  mouth's pivots are off; `gh2gltf --lip-damp` has no GH3 twin yet.
- Lip damping wasn't A/B tested on GH3 in game (on by default as for GH2; `--lip-damp 0` for
  the old weights).
- The character `.qb` compression, if names/portrait paths are wanted from it.

## Guitar Hero: Aerosmith (2026-11-23)

Same engine and formats; `tools/gh3/dropin.py --game gha` builds its six new characters
(gh3_meta.GHA: prefab_gha_*, names_gha.txt, "[GHA] Name"; work folder Desktop\rb-imports\gha-work,
extract extract\x_gha). Differences found:

- Skeletons: the u32 at 4 holds 0x3760 in its high half; the bone count is the low u16.
  New skeletons (by hashed name): gh3_guitarist_joep / _bradw / _dmc, gh3_bassist_tomh,
  gh3_singer_steventyler (128 bones), gh3_drummer_joeyk (127), gh3_singer_dmc. Unnamed: 0xcf40f9b9,
  0xd8b66aa0 (guitarist-sized).
- Paks can hold several skins: JoeP_1 adds his talk-box tube (mouth to floor; jaw/spine/pelvis
  weights), JoeP_2 is JoeP_1's body plus two guitars on the guitar bones. The exporter keeps the
  biggest skin and logs the rest.
- The band's colour/era paks (JoeP_1_color2..6, BradW_1_*, TomH_1_*, Aero_Singer_JPPlay / _MaxKC /
  _Nine_Lives / _Nipmuc / _Orpheum, Aero_Drummer_*) are the same mesh with other textures;
  Singer_DMC = DMC_1's mesh, Bassist_TomH = TomH's. Aero_Singer/Aero_Drummer have no .img photo
  (portraits rendered from the model).
- Material template 0xa0ce5538 (Joey Kramer x3, DMC x1) and 0x4ec03414 (Joe Perry x1) are not
  known; diffuse/normal guessed.
- GH3's rockers are on the disc again, repacked with colours 5-7 added: not rebuilt.

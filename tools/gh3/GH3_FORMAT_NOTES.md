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
| `gh3_meta.py` | portraits (from the pak's magazine photo), head-hidden BandCharDescs and names.txt for band3, via `tools/gh2/gh2_meta.py`'s writers |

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
| BoneMan_axel / _judy / _Lars / _Xavier | 7 / 2 / 6 / 7 | ~4000 | | ? | weighted to guitar and IK bones too: not the guitarist bone layout (open) |
| Skeleton_1 | 1 | 9912 | | ? (gh3_guitar fallback) | one mesh, bones ≤ 60 (unchecked) |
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
  SkinShaderEnvMap 96a8d9b5, ...) it is **normal, diffuse, specular**. Unknown: f650e1a3 (Judy).
  Axel's list holds one empty material (key 0).
- After the list: BA BE FA CE, u32 n, n pad bytes, then the CScene: bounds, sphere, mesh count
  at +0x4C, sMesh table offset at +0x80 (all scene offsets are from the CScene start).
- sMesh, 128 bytes: sphere, u16 2, u16 0x42, material key, u32, flags (0x2A05EE on every
  Axel mesh: weights, 1 tangent, 3 UV sets), u8 single bone (255 = skinned), u16 index count,
  u16 vertex count, u32 primitive (6 = strips split by 0x7FFF), +0x40 UV block, +0x4C its
  length, +0x5A UV stride, +0x5C index block, +0x60 vertex block.
- UV block: 32-byte header, then per vertex 3 × (u, v) **half floats** (12 bytes; the three
  sets are equal on Axel). No flip needed for glTF.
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

## Open

- Eye pivots (above); hair as `bone_hair_*` chains for glTFMilo's
  CharHair instead of rigid; eye pivots sit at RB3's eye positions while GH3's eyeballs are
  ~1.5 in higher/forward (eyes may orbit a little when RB3 turns them).
- BoneMan_* skins use guitar/IK bones (another bone layout?); Skeleton_1's skeleton; template
  f650e1a3 (Judy) and Judy's dark face; NaN UVs in some of Judy's vertices (render warning).
- The character `.qb` compression, if names/portrait paths are wanted from it.

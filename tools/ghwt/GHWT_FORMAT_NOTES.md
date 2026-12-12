# Guitar Hero World Tour (Xbox 360) characters: format notes

Survey of 2026-11-23 for the GHWT half of the Guitar Hero characters pipeline (milestone 1: the ten
whole-body "talent" models to glb; no milos, no install). GHWT is the engine generation after GH3
(GH3_FORMAT_NOTES.md in tools/gh3); most formats are GH3's with small changes, so the readers here
subclass or call tools/gh3's. Notes only: no GHWT data in this repo; bone names come from GHWT's
own debug pak at run time and are cached outside the repo.

## Tools (all `python -I`, venv `out/gh2venv`)

`<rb-imports>` is the folder in the `RB_IMPORTS` environment variable (tools/rb_imports.py): the
game copies, `extract\x_<game>` and the work folders.

| file | does |
|---|---|
| `extract.py` | talents, global.pak/.pab (skeletons), global_model_tex.pak (shared textures), qb.pak/.pab, dbg.pak, the shader library into `<rb-imports>\extract\x_ghwt` (`--car` adds the Create-A-Rocker paks) |
| `chnk.py` | the CHNK container (most files on the disc) |
| `wtpak.py` | paks: GH3's reader on CHNK data, with GHWT's .pak/.pab join |
| `names.py` | QB key -> name from dbg.pak, cached at `<rb-imports>\ghwt-work\ghwt_names.txt` |
| `wtskel.py` | skeletons (GH3's .ske), talent -> skeleton table |
| `wtskin.py` | skinned models (.skin.xen) |
| `wttex.py` | texture dictionaries / images; `load_global()` for global_model_tex |
| `bone_map.json` | GHWT -> RB3 bone map (keys and our descriptions; no names) |
| `ghwtgltf.py` | glb exporter (subclass of `gh3gltf.Exporter`; `--bind gh|rb3|retarget`) |
| `batch.py` | all ten talents: glb + render sheets + contact sheet + report |
| `ghwt_meta.py` | names (`[GHWT] Ozzy`, ...), genders, head-hidden BandCharDescs, portraits, `names_ghwt.txt` |
| `dropin.py` | band3 drop-in (tools/gh3/dropin.py's route): glb, glTFMilo (the main checkout's), matlight, AO, `.lengths`, portrait from the model, into `<rb-imports>\ghwt-work\dropin\game` (default Ozzy; `all` for the ten) |

| `games.py` | Guitar Hero: Metallica (`ghm`) and Van Halen (`ghvh`), Guitar Hero 5 (`gh5`), Warriors of Rock (`ghwor`), Band Hero (`bh`): disc, tag, roster (talent -> name, skeleton); `extract <game>` |
| `g5pak.py` | Guitar Hero 5's archive paks (DATA/PAK/ARCHIVE/cas_pieces: every character); GH5_FORMAT_NOTES.md has that engine's formats |
| `ingame_check.py` | play prefabs in a private profile (band3ctl, minimized, muted, own port) and save screenshots + native captures |

Module names carry a `wt` prefix so they don't shadow tools/gh3's `pak`/`skin`/`tex`/`skeleton`,
which gh3gltf imports by bare name.

```
python -I tools/ghwt/extract.py
python -I tools/ghwt/ghwtgltf.py ozzy <work>/ozzy/prefab_ghwt_ozzy.glb
python -I tools/ghwt/batch.py            # every talent into <rb-imports>\ghwt-work
python -I tools/gh2/render.py <glb> <png> --views front,side --focus bone_head.mesh:6 --bend bone_jaw.mesh:-20
```

## The disc

GoD `4156081A\00007000\C6748DA8162BF8D77AE7.data`, 6635 loose files. Every file is padded to a
multiple of 32 KB (the padding is zero). Talent models: `DATA/COMPRESSED/MODELS/TALENT/<name>.skin.xen`
+ `.tex.xen` for billy, hayleywilliams, jimi, ozzy, rockbot, skeleton, sting, tednugent,
travisbarker, zakkwylde. Create-A-Rocker parts: `MODELS/CAR/MALE|FEMALE/*` (1280 files) and the
part paks `DATA/PAK/CAS/*` (20-29 MB each).

## CHNK

Most files (skins, textures, paks) are a run of chunks, each 0x800-aligned in the file:
`"CHNK"`, u32 header size 0x80, u32 compressed size, u32 offset of the next chunk from this one
(0xFFFFFFFF on the last), u32 the next chunk's length in the file, u32 decompressed size (0x80000
for all but the last), u32 this chunk's offset in the output, zero to 0x80. Each chunk is an
independent raw-deflate stream (wbits -15) of at most 512 KB. Files without the magic are stored
plain: small paks, the .pak half of a .pak/.pab pair, a few textures. Found inside
`PAK/cas_globalpak.pak` too: `.tex` entries starting "GZ" (475A0000 ...), another wrapper, not
looked into.

## Paks

GH3's 32-byte entry table unchanged (tools/gh3/pak.py). With a .pab, the pab's bytes follow the
pak's *header* (the table, 0x1000-aligned: it runs to the first entry's data offset, 0x2000 for
global.pak), not the stored pak file (padded to 32 KB).

## Names (dbg.pak)

`PAK/dbg.pak.xen`: 2680 `.dbg` files, ~97,000 `0x<key> <name>` lines: file paths, QB symbols and,
unlike GH3's, every skeleton bone name (except the 10 finger tips). Some keys are also listed under
names that don't hash to them (`GH_Rocker_Male_Ozzy_original` for the key of
`c:/gh4/data/skeletons/gh_rocker_male_ozzy.ske.xen`); names.py prefers names that hash right.
Texture keys of the talents' own textures are not listed; the shared ones hash
`tex\...\name.dds` paths (`tex\_______Default_M_____.dds`).

## QB

GHWT's QB files (`PAK/qb.pak` + `.pab`, 1036 entries) are plain, not GH3's compressed character
qb: keys and strings read directly. `scripts\create_a_rocker\car_rocker_full_body.qb` defines each
talent: `desc_id`, `mesh 'models/Talent/Ozzy.skin'`, `skeleton GH_Rocker_Male_Ozzy`,
`ragdoll Rag_GH_Rocker_Male_Ozzy` (the .rag in global.pak: accessory-bone physics),
`accessory_bones Rocker_accessory_bones`, IK params per instrument, `is_female`, anim structs. The
Skeleton talent uses the plain `GH_Rocker_Male`. (Also there: `BoneMan_Female` and
`Debug_Face_Reskin`, the latter with `deform_mesh`, `deform_skel GH_Male_Deform` and child part
slots: hat, hair, facial hair, face/ear accessories.)

## Skeletons

In `ZONES/global.pak` (+ .pab): 54 .ske, found by their short name key (`e.name`): rocker
skeletons `GH_Rocker_Male`, `GH_Rocker_Female`, one per talent (`GH_Rocker_Male_Ozzy`, `_Billy`,
`_Jimi`, `_Ted`, `_Travis`, `_Zakk`, `_Sting`, `_Rockbot`, `GH_Rocker_Female_Hayley`), drummer
variants (`GH_Rocker_Male/Female_Drummer`, `_Travis_`, `_Billy_`, `_Rockbot_Drummer`), the CAR
slider rigs `Face_deform` / `GH_Male_Deform` (78 bones: Trans/Scale/Rot helpers over a body and
face subset), `gh3_ped(_skinny)`, a camera, a buffalo and encore props. Not in highway_skeleton.pak
(a texture) or perm_anims (animations only).

Format: GH3's (tools/gh3/skeleton.py reads it unchanged): u16 1, u16 0x30, **u16 file size**, u16
bone count (Guitar Hero: Aerosmith's "0x3760" high half is the same size field), then the eight
tables (names, parents, mirror keys/indices, flags, inverse binds, local translations, rotations).

Rocker skeletons: 128 bones, same keys and order in all. 0 Control_Root; 1-62 body: pelvis (no
pelvis master, unlike GH3), stomach lower/upper, chest, neck, head, collars, biceps, forearms,
palms, thighs, knees, ankles, toes, bicep twists (top, mid), wrist twists, buttocks, thigh twists,
fingers × 3 (tips unnamed); 63-92 face (30 bones, all parented to the head): jaw, eyes, upper and
lower lids, mouth corners, upper lip mid/L/R/corners, lower lip mid/L/R/corners, brows (outer
L/R, inner L/R, mid), cheeks and upper cheeks, nostrils, tongue; 93-94 foot IK; 95-111 accessories
(ACC_Head_01..09, ACC_Torso_01..04, ACC_Legs_01..04); 112-121 guitar (body, fret, hand IK, six
strings); 122-127 mic stand and hand IK. **The body joints are identical in every rocker
skeleton** (male and female; positions to 0.00 in); the face bones (0.7-1.2 in apart between
talents), the accessories' positions and parents differ per talent (Ozzy's ACC_Head_02..09 are
four hair strands of two bones off the head; his ACC_Torso_01..04 hang off the thighs: coat
tails). Space as GH3: metres, Y up, facing +Z, left at +X. Rest pose arms ~45° down.

## Skin (.skin.xen)

GH3's scene format (tools/gh3/skin.py) with three changes:

- **Material**: 0x30 bytes shorter before the template: u32 key, u32 name key, 104 zero bytes,
  +0x70 template, u32 0, +0x78 vs count/offset, ps count/offset, texture count/offset, u32 0,
  size; +0x9C flags, +0xA4 draw order, blend (3 = alpha blend), bloom; **+0xB8 u32: bit 31 =
  alpha test** (0x80020000 on hair cards and punch-through DXT1 parts, blend 0; the others
  0x00020000). wtskin reports alpha-test materials as blend 3 (raw value in `blend_raw`).
- **sMesh**: 0x70 bytes, not 0x80: sphere, +0x10 uv block, -1, -1, uv length (= vertex count ×
  stride, header excluded), 0, +0x24 flags, +0x2B u8 uv stride, +0x2C 0x00020040, 0, +0x34
  material, 0, +0x3C single bone (0xFF skinned), 0, +0x44 u16 index count, u16 vertex count,
  +0x50 unknown (0x1Exx00), +0x58 index block, +0x5C vertex block, +0x64 primitive.
- **Triangle lists** (primitive 4) on every talent mesh, no strips.

uv/index/vertex blocks are GH3's (32-byte headers; colour before the UVs with flag 0x10; flag
0x800000: a fourth UV set, stride 16, on the hands; CAFEBAB4 pieces of 1/2/3 weights with bone
indices into the skeleton; 32-byte vertices ending BAADF00D). Winding agrees with the normals on
99.6-100% of Ozzy's triangles. The talents: 8-16 meshes, 7.7-12.7 k vertices, 9.7-18.7 k triangles (Ozzy
15 meshes, 12,729 vertices, 18,686 triangles). No skeleton reference in the skin; the QB assigns it.

Templates (QB keys, GH3's names): SkinShader 852105c8 (72 materials over the ten), _VertexColor
acd09a98 (24), SkinShaderEnvMap 96a8d9b5 (18), its _VertexColor 9c2d3c81 (2, Rockbot), hair
6f3f03f3 (10), and 4ec03414 (2: Ozzy's and Jimi's hands; also Joe Perry's in GHA). All list
normal (DXN), diffuse, specular first (checked on Ozzy's decoded maps); EnvMap adds the env
texture 7a3dd394, the hands a 64x64 DXT5. The skin templates' pixel constants have 11 (EnvMap 14)
entries; from the values they look like GH3's registers starting at c1 (ps[0] the material
colour, ps[6] the specular power 5-100, ps[7] the specular colour): ghwtgltf shifts them for
matlight. Unverified against the shader library (DATA/FXFILES/MaterialLibrary.bin.xen holds the
effects' parameter names, no D3DX constant tables). The hair template's constants are GH3's.

## Textures

`.tex.xen` = GH3's dictionary in CHNK; tools/gh3/tex.py reads it (mip chains of small textures
sit before their mip 0; the reader's rule copes). Talent dictionaries hold their own textures
only: **the shared ones are in `PAK/global_model_tex.pak.xen`** (35 textures): the mouth/teeth set
(3fcc8b60 normal, 757c93c1 diffuse, d729d3b1 specular), lash/brow normal 0c927993 and specular
fd99221e / dec273cb, the eyes' normal 82ad1725 and specular 1add4416, the env "cube" 7a3dd394
(32x32 ARGB), and further skin/mouth sets (0d30597d/478041dc/95400a4e, 84a30674/ce131ed5/1cd35547).
One entry there (f82ce939) has a fetch constant GH3's reader can't size (a cube map): skipped.
Only Travis's 9fc3e78d (an env slot) isn't found anywhere searched.

## Bone map (bone_map.json)

85 of the 128 bones map (80 on weights per talent with faces; Rockbot 53, Skeleton 58): body
as GH3's (Stomach_Lower/Upper/Chest → spine1/2/3, Collar → clavicle, Bicep → upperArm, bicep
twists top/mid → upperTwist1/2, wrist twist → foreTwist2, Split_Ass → butt, fingers Base/Mid/tip
→ 01/02/03), thigh twists fold into the thighs. Face, by the user's rules (2026-11-23):

| GHWT | RB3 |
|---|---|
| Jaw, Eye L/R, Head, Neck | jaw, L/R-eye, head, neck |
| Eyelid_Upper / _Lower L/R | L/R-lid-blink / L/R-eyelid-low-blink (as GH3's map) |
| Mouth L/R | L/R-lipcorner |
| Lip_Upper_Corner L/R (fold) | L/R-lipcorner (nearest upper-lip neighbour: the mouth corner 0.42-0.47 in, the lip side 0.37-0.52; a near tie, the corner on 8 of 11 skeletons) |
| Lip_Upper L/R, Lip_Upper_Mid | liptop_left/right, liptop_mid |
| Lip_Lower_Corner L/R (fold) | lowlip_left/right (its lower-lip neighbour) |
| Lip_Lower L/R, Lip_Lower_Mid | lowlip_left/right, lowlip_mid |
| Brow L/R (outer) | L/R-brow3 |
| Brow_Mid L/R (inner) | L/R-brow1 |
| Brow_Mid | brow-mid |
| — | L/R-brow2 unweighted |
| Tongue (fold) | jaw |
| Cheek, Cheek_Upper L/R, Nostrils | not ported: folded into the head (RB3's cheek, cheek2, crease, nose stay unweighted) |

Brows by nearest position with the faces scaled to RB3's eye spacing (GHWT eyes are 2.1-2.75 in
apart, RB3's 2.78): outer → brow3 on 8 of 11 rocker skeletons (brow2 on the rest), inner → brow1
on 7 (brow2 on 4). `fold` bones don't place their RB3 joint (`Exporter.gh3_twin` skips them).
Accessory bones fold into their mapped ancestor (head hair into the head, Ozzy's coat tails into
the thighs); guitar, mic and IK bones carry no weight.

## Binds

`gh` (gh3gltf's "gh3" bind, its defaults): face fit eyes (head joint moves 0.13-1.13 in: Ozzy 0.62,
Hayley 1.13), eye weight 0.5, lip damp 0.5, hand fit (Ozzy's palm x1.04 long, x1.07 wide: GHWT
hands are close to RB3's). Gender rest: Hayley female, the rest male. Hair/cloth rigid.

## Create-A-Rocker / story characters

(Survey kept below; the assembly is in "Create-A-Rocker assembly".)

The GH3-era rockers (Axel, Judy, Lars, ...) are no longer whole-body models: they are presets in
`scripts\guitar\guitar_band_preset_profiles.qb` (`Preset_Musician_Profiles_*`): `cas_body
GH4_CAR_Male` (the shared CAR body/head, `MODELS/CAR/MALE/car_male_body.skin` + `_def.skin`), the
head-shape slider values (FaceFullness, JawScale, ChinSize, NoseTip, EyeDistance, BrowPosition,
...: applied through Face_deform / GH_Male_Deform's bones), `additional_bone_transforms` (scale
and translation of neck, chest, stomach, collars, biceps, forearms, palms, ankles), and parts by
`desc_id` (`M_Metl_Hair_Axel`, `M_Metl_Torso_Axel2`, `M_Metl_Legs_Axel2`, shoes, wrist accessories,
eye colour) from `DATA/PAK/CAS/cas_male_*pak` and `MODELS/CAR/*`. So a story character = CAR head +
face sliders + parts; there are no per-character heads. Porting one needs the deform rig applied
to the CAR body skin, the parts assembled, and the CAR texture layers (`cag_layers.qb`, tattoos)
composited.

## Ozzy in game (milestone 2, 2026-11-24)

`python -I tools/ghwt/dropin.py ozzy` (gh bind, reweight "hair", AO, matlight, own lengths, a
portrait rendered from the model, head-hidden description, `names_ghwt.txt` "[GHWT] Ozzy"):
5.8 MB milo, 15 meshes / 15 Mats / 45 Texs, no glTFMilo warnings, validator clean. The
`.lengths` sidecar has 28 joints; band3 logs "posed on its own bone lengths (28 joints)".

Checked in main's build (rebuilt for the drop-in hooks), a test profile of its own
(`out/ghwt_test_user_data`), small_club_15, ¡Olé! on guitar and on vocals (autoplay), 14 native
view captures each, `tools/ghvenue/venue_closeups.py` face/hand/upper close-ups
(`<rb-imports>\ghwt-work\ingame`):

- Eyes sit in the sockets with irises showing, the lids blink (ghcheck/blink.py: pivot 0.32-0.40
  in from the eyeball centre, slide 0.01-0.02 in, the closed lids hide 72% of the eyeball, no
  poke). The mouth opens straight with teeth and the mouth bag textured (the shared
  global_model_tex maps) on vocals. The jaw-open skew in `render.py --bend bone_jaw.mesh` sheets
  is the render tool's: it aims a bend at the first largest child, bone_lowlip_left, so its
  axis tilts ~8 degrees.
- Hands: on the neck and strings, round the mic and stand; rings follow the fingers.
- Coat tails: GHWT hangs them on accessory bones off the thighs, folded into the thighs here;
  when a knee lifts the panel follows the thigh and the cloth between the legs stretches
  (ghcheck's worst regions, ozzy_m09 [pelvis/spine1], [L-butt/L-thigh]; in game the jeans
  crotch and coat edges reach 12-22x). Moving that weight to the pelvis (`--coat-pelvis`) made
  it worse (ghcheck 286 -> 311 at 0.5, 451 at 1.0: the legs pass through the coat); left at 0.
  Needs the coat simulated (GHWT's own .rag ragdolls).
- Brows: outer3 (nearest position) and Deluxe's outer2 score the same in ghcheck (face 14.9);
  kept outer3. The brow card's alpha reads as speckle above the eyes, as in GHWT.
- The necklace (a chain card round the neck, alpha-cut, env-mapped) reads as a wide metal band
  in low close-ups.
- The first portrait (gh3_meta's 32-row top) stood out over the Characters list's frame; the
  head now starts at row ~130 (`dropin.PORTRAIT_TOP`).

## The ten in game (milestone 3, 2026-11-24)

`dropin.py all`: 46.8 MB game folder, every glTFMilo [SUCCESS]; Rockbot's and Skeleton's
big meshes split in two chunks (over 40 bones), Rockbot's pelvis raised 3.2 in by ownlen's floor
check, no drum_seat needed (Travis reaches the pedal). Four 3-player songs in small_club_15
(`<rb-imports>\ghwt-work\ingame\m3`): Hayley vocals / Travis drums / Zakk guitar; Sting
vocals / Ted bass / Jimi guitar; Billy vocals / Rockbot bass / Skeleton guitar; Jimi bass.
Song-start heaps: main 50.5 / 48.7 / 48.6 of 127.8 MB free, char 23.3-23.6 of 30.5 MB.

ghcheck (own lengths) scores: Skeleton 10, Ted 22, Jimi 38, Rockbot 39, Sting 50, Hayley 74,
Travis 159, Ozzy 286, Zakk 552, Billy 691: the high ones are all clothes between the legs
(Billy's skirt, Zakk's kilt/coat, Travis's shorts when seated, Ozzy's coat). blink.py: lids
close on every face (cover 0.82-1.0; Jimi's 0 is the metric: his eyeballs are in the head mesh,
the renders close); Hayley 0.92 on the female rest, no blink_scale needed. Rockbot and Skeleton
have no eyes or face weights and load and play normally.

## Hair and cloth physics (milestone 4, 2026-11-24)

`dropin.py` defaults (`--hair/--cloth auto`, `--leg-smooth -1`): `HAIR_AUTO` {Ozzy, Hayley, Ted},
`CLOTH_AUTO` {Ted}, `LEG_SMOOTH` {Billy 2, Ozzy 7, Travis 12, Zakk 7}. Everything else rigid.

- **Hair** reuses gh3gltf's `--hair physics` (strands re-rooted 1 in below the eyes, crown
  rigid, GH3_SEG / smoothing, face-framing locks rigid). Simulated back strands: Ozzy 2, Hayley 2,
  Ted 2; their side locks stay rigid (in front of the ears). Jimi (afro on skin-template meshes,
  never below the root), Sting/Travis (short, stands up), Rockbot (metal, skin-shaded),
  Zakk (beard and hair start below the root level: beard chains) stay rigid by the GH3 rules.
  clothsim (30 steps/s): strand vertices inside the body vs rigid Ozzy 70/99 (guitar), 93/109
  (drums); Hayley 31/29, 67/85; Ted 21/23, 23/30; stretch max 2-4x, faces > 3x 0-3, no
  hair ahead of the face beyond the rigid build's.
- **Cloth as CharHair strands** (`ghwtgltf.resample_cloth`: panel chains on the pelvis/legs,
  waist joints for knee-hung panels, strands on the pelvis, CLOTH_KIND_PHYSICS cape 0.15/0.45):
  tried on Billy, Zakk, Ozzy, Jimi, Sting. The panels hang by the thighs and knees in GHWT and
  their vertices are blended with the legs, so a pelvis-rooted strand pulls them off the leg:
  ghcheck Ozzy 286 -> 451, Billy 691 -> 1227, Zakk 552 -> 596. Off for all but Ted's
  loincloth/back panel (ACC_Legs chain on the pelvis: 22 -> 24, clothsim inside 21/23 vs rigid).
  Chest/stomach accessory chains (Jimi, Sting, Ted, Zakk necklaces and lapels) stay rigid
  (`CLOTH_ON`).
- **Leg smoothing** (`--leg-smooth N`, `_smooth_panels`): what fixed the tearing. The pelvis,
  spine1, thigh and knee weights spread over the panel vertices and 3 rings round them (N
  passes, half own, each vertex keeps its share on that set). ghcheck (rigid hair/cloth):
  Billy 691 -> 506 (2 passes), Ozzy 286 -> 182 (7), Travis 159 -> 79 (12), Zakk 552 -> 451
  (7). Travis's shorts needed only this, as asked.

In game (main's build, `out\ghwt_test_user_data`, small_club_15, three 3-player songs with
native captures, `<rb-imports>\ghwt-work\ingame\m4`): edges past 3x (venue_closeups,
all captures): Billy 402 -> 174 on drums / 47 on bass (worst 6.3x -> 3.9x/4.8x), Travis on
drums 693 -> 133, Ozzy 510 -> 207-446 (worst still 18-28x at the coat's thigh edge in a few
frames), Hayley 259 -> 324 (her mesh m07 at the pelvis, as before; hair fine), Ted 33 -> 22.
Zakk on drums 1092 (most on his hands mesh m07_skin holding sticks, and beard at the mouth; his
kilt edges were not the worst). Song-start heaps with physics characters: main 50.3/48.6 of
127.8 MB, char 23.2/22.9 of 30.5 MB (as rigid); window pacing 32 fps paint, mean 31.3 ms
(the harness's 32 Hz), same as milestone 3; no measurable frame cost.

## Per-thigh cloth (2026-11-24)

How Rock Band 3 rigs its own (read with tools/gh2/milo.py from `char/main`): the long coat
(`torso/male/longjacket_faceshirt`) has four CharHair strands on `exo_L/R-thigh` (stiffness 0.10,
torsion 0.10, inertia 0.70, hips hookups), but no mesh weights them: the skirt is skinned
rigidly, each half wholly on its own thigh from ~7 in below the pelvis joint, the pelvis only in
the waist band, split at a back vent. The kilt (`legs/male/kilt_plaid`) has no CharHair: sides on
their thigh, the front middle blended L/R over ~±4.5 in with 0.1-0.3 pelvis, the back 0.4-0.7
pelvis blending sideways; no knees. The trousers (`basictightpants_jeans`) hang the crotch on the
pelvis (0.7-1.0 within 3 in of the midline).

What tore: Ozzy's worst in-game edges were not the coat but his jeans' crotch seam (mesh m06:
R-thigh 0.83 next to L-thigh 0.79, 0.15 in apart; 19-34x on every frame). Zakk's were the kilt
front (m03) spanning the spread knees on drums.

`ghwtgltf --panels smooth|thigh|sim|hybrid` (+ `--panel-field`, `--crotch`; dropin `PANELS` per
talent, `--panels/--panel-field/--crotch/--cloth-bones/--cloth-physics` to override):
`thigh` = the RB3 field above (`PANEL_FIELD`: side blend W, pelvis share front/back/side, waist
band, knee share kept) on garments hung from the thighs/knees; `sim` = each leg-hung GHWT
accessory chain a CharHair strand parented to its thigh/knee (RB3 coat physics, hookup hips +
the other thigh; `gh3gltf.cloth_hookup` is the hook, GH3 exports byte-identical); `hybrid` =
sim rooted a third down, the top on the leg; `--crotch` (`CROTCH`) moves thigh weight to the
pelvis near the midline below it on non-garment meshes.

Scored with `tools/ghcheck/legcloth.py` (guitar fast_spazz/medium_rocker + kneel; seated drums
fast_banger/medium_rocker + cam_sit_raisefist_b; walk/kick dircuts; 30 steps/s; leg-region edges
past 3x, mean per sample, and coat/kilt vertices inside the legs):

| build | Ozzy gtr / drum / walk | inside | Zakk gtr / drum / walk | inside |
|---|---|---|---|---|
| milestone 4 (smooth 7) | 25.6 / 33.8 / 21.6 | 7 / 6 / 4 | 34.0 / 24.3 / 21.6 | 56 / 38 / 37 |
| + crotch | 2.9 / 4.4 / 1.1 | 6 / 6 / 5 | 31.3 / 19.1 / 19.0 | 55 / 35 / 33 |
| sim (per-thigh strands) | 3.0 / 5.2 / 1.3 | 7 / 6 / 6 | 32.4 / 18.6 / 20.5 | 56 / 36 / 34 |
| hybrid | 2.6 / 4.4 / 0.9 (inside max 166) | 7 / 6 / 6 | 32.5 / 18.7 / 20.5 | 56 / 36 / 34 |
| thigh field (RB3 coat/kilt) | 7.1 / 0.9 / 3.2 | 27 / 80 / 19 | 20.9 / 8.0 / 9.7 | 24 / 20 / 16 |
| **chosen** | **2.6 / 2.6 / 0.9** | 6 / 6 / 5 | **21.2 / 8.0 / 9.8** | 34 / 34 / 25 |

Per-thigh strands scored like the rigid build: CharHair pulls each point back to its bind
direction in the thigh's frame (sag ~0.7 in at 0.10), so a thigh-rooted panel is the rigid
thigh-folded panel plus lag. The RB3 field cut Ozzy's coat stretch but let his thighs through the
coat when seated (`--mark inside` pictures); kept the smoothed GHWT blend for him. Chosen
(`dropin.PANELS`): Ozzy smooth 7 + crotch (coat skipped by the crotch rule); Zakk thigh field
W 4.5, p_front 0.2, p_back 0.6, knee 0 (pelvis-hung accessories, his shirt hem, left out of the
field). Kilt variants with more front pelvis (0.4) stretched less but thighs came through the
kilt; narrower centre blends tore more. ghcheck: Ozzy 182 -> 178, Zakk 451 -> 559 (worse: drift,
compress and flip flags on the pelvis/thigh-blended kilt in mic dircuts, its torso-category
pelvis region; the in-game-style stretch is what fell).

In game (main's build, `out\ghwt_cloth_test_user_data`, small_club_15, two-player Quickplay,
12 captures per song, `venue_closeups --shots legs,legs_side` + `tools/ghvenue/venue_legs.py`):
leg-region edges past 3x per capture, before -> after: Ozzy guitar 17.4 (max 39, worst 29x) -> 1.0
(9, 3.9x); Ozzy drums 48.8 (70, 34x) -> 6.0 (26, 4.4x); Zakk drums 37.6 (58, 11x) -> 19.3 (34,
4.8x); Zakk guitar 1.9 (9, 4.2x) -> 1.5 (9, 4.1x). Open: Zakk's kilt still stretches 4-5x on
drums and in high kicks/kneels (offline walk/guitar worst frames 56/80 edges); the venue's dark
close-ups don't show whether his thighs clip the kilt front on drums (offline they don't).

## Second UV set (2026-11-24)

The skin shaders sample the diffuse and specular maps through UV set 1 and the normal map through
set 0. The sets are equal on every talent mesh but one: Travis Barker's torso (mesh 1, material
59a26744), whose set 0 is mirrored (one half of the body's normal map for both sides) and whose
set 1 lays out the tattoos (chest piece: "Can I Say" banner, Cadillac crest, boombox, "Lover";
back panels, sleeves). Read through set 0 (milestone 1-4 builds) his chest showed plain skin
from the mirrored layout and his back the chest piece, mirrored. There is no selector in the
material, sMesh or UV block; the role is fixed by the shader (the specular map's layout matches
set 1's, the normal map's set 0's). `wtskin.Mesh.uv_sets` keeps every set;
`ghwtgltf._second_uv_set` exports such a mesh with set 1 and rebakes its normal map from set 0
into set 1's layout (per triangle: tangent frames of both sets, the normal taken through object
space). Only Travis changes (checked all ten; the hands template's fourth set is for its fourth
texture, not exported). ghcheck 79.43 before and after. Meshes 0/2 of Travis are his two hands
(mirrored geometry, own materials), not layers.

## Create-A-Rocker assembly (story characters, 2026-11-24)

Tools: `wtqb.py` (QB reader; script bodies LZSS), `car.py` (presets, `survey` ->
`ghwt-work\story\presets.md`), `carbuild.py` (one preset -> glb), `carbatch.py` (all 18 + sheets,
contact sheet beside GHWT's preset photos `photo_<name>` from `PAK/cas_ui.pak`), `ghwt_meta.STORY`
(names from the presets' `fullname` strings in `PAK/qs.pak`), `dropin.py story|everyone`.

### QB

Root item `0x0020TT00`, name key, file key, value/offset, 0; struct header `0x100` + first item;
item `0x00FFTT00` (FF 01 in a struct), name key (0 = bare flag or included struct), value/offset,
next. Types: 01 int, 02 float, 03 string, 04 wide, 05/06 vec2/3 (offset to `0x00010000` + floats),
07 script (offset: u32 crc, u32 size, u32 stored size, bytes; LZSS when sizes differ), 0A struct,
0C array (type word, count, values or offset), 0D/1A/1B/1C keys. A bare key naming a global
struct includes it (`CAS_Male_Hair_Common_Settings`).

### Presets and parts

`guitar_band_preset_profiles.qb`: `Preset_Musician_Profiles_Modifiable` (Axel, Casey, Izzy, Judy,
Johnny, Lars, Midori, Clive, Pandora, Eddie, and the band members Matty Cannz, Shirley Crowley,
Marcus Fretshreder, Riki Lee) and `_Locked` (Nick the Best Buy kid, Aaron Steele, Rina, Johnny Viper
Thorne the contest winner; the talents; random/worst-case placeholders). No Xavier. Each slot's
`desc_id` names an option in the slot's global array (`CAS_Male_Hair`, ... in
car_male/female_rocker_*.qb, `cas_body`/`cas_physique`/`CAS_Eyes` in car_rocker_body.qb) with
`mesh`, `deform_mesh`, `materials`, swaps (`replace`/`with`, up to 5). Per-character heads are
hidden `cas_body` options (`GH4_CAR_Lars`: head D/N + body N swaps).

### Accessory skeletons

A part with accessory bones (hair strands, coat tails, skirt panels) names `acc_skeleton`
(`Skel_M_Metl_Hair_Axel`) and `acc_bones`: a full 128-bone .ske in `PAK/cas_acc_bones.pak`
(174 .ske + 174 .rag), wrapped "GZ\0\0", u32 size, u32, u32 0, then raw deflate (the same wrapper
as cas_globalpak's .tex). Those bones take its parents and binds; GH_Rocker_Male's own accessory
bones hang elsewhere, and folded through them Axel's hair followed his pelvis (ghcheck's first
run: hair meshes on [head, pelvis] for every character; fixed before the in-game songs).

### Polygon removal

Every CAR skin ends, right after its last vertex block, in a table: `02 14 00 FE`, u32 count, u32
0x14, u64 this skin's mask, then per removable triangle u64 mask, u32 mesh<<16 | v0, u32 v1<<16 | v2,
u32 index offset (checked: all 10,198 body triangles decode to real triangles). A triangle goes
when its mask meets another equipped part's mask: hair bit 0 takes the scalp; Axel's shorts (bits
10, 13, 14) take 1,616 body leg triangles; his vest (bit 24) takes the shorts' waistband (other
parts carry tables too); shoes take trouser hems. Body torsos under vests are not removed
(enclosed). Talent skins have empty tables.

### Face sliders (deform rig)

`CAR_Bones_<Sex>_Face` / `_Body` (car_rocker_bones.qb): groups of {bone, scaling/translation/
rotation {from, to, [min, max], [no_propagate]}}. cas_get_slider_linearmap_values: `from` at min,
`to` at max, min/max from the entry, the group, else **0..1** (cas_get_min/max_bone_slider's inline
defaults). Applied (cas_part_reskin) to GH_Male_Deform / Face_deform, whose `_def` meshes hold the
body/hair/face-part vertices (same positions, another order) weighted to it;
modelupdatemainrigforreskinning moves the main rig's face bones. Face helpers' frames: X = left,
Y = back, Z = up. Not settled (C side): translation frame, propagated non-uniform scale (plain
matrix inheritance here), Euler order, the `<deform_skel>_default` animation played first, values
past min..max (clamped here; presets hold e.g. -4). With all sliders the lip corners part
(Axel); `--face nomouth` (default) drops groups on Mouth/Lip bones and any other group that
changes distances round the mouth corners by more than 0.04 in beyond a uniform scale; Axel keeps
head size and the eye, nose, brow, cheekbone and chin-width groups (drops face fullness, jaw
scale, chin size and the mouth/lip ones) and his mouth closes and opens cleanly.

Mouth experiment (2026-11-24, time-boxed): cas_part_reskin_create_object plays
`<deform_skel>_default` (perm_anims.pak: `anims/gh_male_deform/gh_male_deform_default.ska`,
`face_deform_default.ska`) on the rig before the tweaks. Its layout: 78 rotations (x, y, z, w) at
0x100, then (after 32 bytes) 78 translations (x, y, z, w). It equals the bind: GH_Male_Deform's to
1e-6; Face_deform's within 0.023 in and 0.0034 quaternion (nose bridge, ear tips, cheeks, legs).
So it isn't the cause of the parted corners. Translations in model space vs the parent's frame
change the corner spread by 0.002 in (0.569 vs 0.571 in for Axel), and non-propagating scales by
nothing; the stretch comes from the scaling groups (FaceFullness, MouthScale, UpperLipThickness)
on the deform mesh's own weights. `nomouth` stays the default.

### Physique

`additional_bone_transforms` (+ Height/Physique sliders) on the main skeleton (cas_main_skel_scale),
baked in the bind: scale in the bone's frame (X along the bone), `no_propagate` = own vertices only,
else children inherit (matrix product: Axel's palm scale stretches his thumb ~1 in); translation
added to the local translation; the moved joints are the bind (RB3 joints follow via the gh bind).

### Colours, swaps, tattoos

`chosen_materials` (`material1..N` = the option's `materials` names, all of them with
`modify_all_materials`; on the body `skin`/`Eyes` = its `material_groups`) pick a
`color_lookup_table` entry (colorwheel_lookup.qb): `diffuse` (0-255 RGB) replaces the material's
diffuse colour register (car_shaders.qb: skin templates' m_psPass0MaterialColor = raw ps[0], hair's
m_psDiffuseColor = ps[1]); transition/dark/edge (the skin shader's ramp) aren't used. carbuild bakes
every material's colour (own or chosen) into its diffuse and sets the register white. CAR hair
textures are grey: Axel's brown comes from his hair material's own ps[1]. Tattoos: the body
materials' fourth texture (`CAR_female_*_tat_O_dnc`, A8R8G8B8, alpha = ink) is read through UV set
3; a swapped one (Johnny, Eddie, Casey) is composited over the diffuse (rasterised in the diffuse's
UV layout). `cap` layers (instrument art) aren't applied (no body cap in the story presets).

### The 18 in game (2026-11-24)

`dropin.py story` (gh bind, reweight "hair", --face nomouth, hair and cloth rigid, own lengths,
AO, portraits from the model, "[GHWT] <preset fullname>" in the one names_ghwt.txt with the
talents): 128 MB game folder, every glTFMilo [SUCCESS], 0 warnings; ownlen's floor check raised
most pelvises 1.7-3.1 in (feet under the floor on RB3's lengths). Main's build, profile
`out\ghwt_story_test_user_data`, small_club_15, six 3-player Quickplay songs (p1/p2 guitar, p3
drums; picks through the overshell with `favorite_characters` = the three, which the list shows
sorted by name, minus those taken), 6 native captures each, venue_closeups
(`ghwt-work\story\ingame\s1..s6`): every character on stage and animating, drummers on the kit
(Matty, Johnny, Lars, Nick, Rina, Shirley). Worst in-game edge stretch per character 7.4x (Izzy)
to 34x (Clive's left jacket cuff at the wrist); Casey's right glove 16.6x; the women's lash cards
8-14x; legs/crotch 8-16x as the talents'. ghcheck (own lengths) 16 (Clive) to 186 (Pandora);
blink.py covers 0.72-1.0 (Clive and Riki: glasses hide the eyeballs, not measured).

### Story characters' hair physics (2026-11-24)

`carbuild --hair physics` (dropin `--hair auto`: `ghwt_meta.STORY_HAIR`) runs gh3gltf's hair rules on
the assembled skin with each hair part's own accessory skeleton (cas_acc_bones.pak). Simulated
back/side strands: Axel (2 back), Marcus (2 back), Izzy (2 back), Viper (2 side), Riki (2 side),
Casey and Rina (the ponytail, 1). Face-framing locks in front of the ears stay rigid on all of
them. Rigid by the rules: Clive, Nick (strands hang under 3 in below the root), Shirley, Judy
(short, standing pieces), Midori (tied pigtails, 6.8 in rigid above 4.5 in that would swing),
Pandora (the long piece is skin-shaded and body-held: 0% hair-template weight), Aaron (no weighted
hair bones); Johnny, Eddie, Matty, Lars, Viper's/Riki's fronts as built. clothsim at 30 steps/s
(guitar, drum clips), mean strand vertices inside the body sim/rigid: Axel 32/45, 39/48; Marcus
10/37, 29/45; Izzy 50/69, 61/84; Casey 2.3/2.1, 3.3/22; Rina 1.7/1.5, 2.7/19; Viper 16/16, 21/21;
Riki 39/44, 56/59; stretch max 1.4-3.1x, jerk 14-21 in/step^2 (the talents' 18-20). Riki's
hair ahead of the face peaks at 259 vertices on guitar against 226 rigid (his side curtains;
not seen crossing the face in game). In game (three 3-player songs h1-h3, small_club_15) no hair
crossed the face beyond the rigid locks, folded, tore or jittered in the captures. Song start
with three physics characters (Axel, Casey, Marcus): main 50.2 of 127.8 MB free, char 23.2 of
30.5 MB (rigid story trio earlier: 49.6 / 22.6); game 59.3 fps, 16.84 ms mean, same as the song
with one (16.87).

### Colour and scalp pass (2026-11-24)

- Judy's "bare crown" was the sheets' renderer: `render.py --focus bone_head.mesh:6` cuts every
  triangle past 6 in from the head joint, and her hair cards reach further. At 10 in (carbatch
  now) and in game (s7) the hair is whole. Top-down coverage of the scalp by each hair's opaque
  texels matches the other CAR hairs.
- Shaders: MaterialLibrary.bin.xen names the templates (SkinShader 852105c8, SkinShader_Pass1
  4ec03414, SkinShader_VertexColor_Pass1 185e808f = the CAR female head, HairShader 6f3f03f3)
  with GH3's constant names; GHWT keeps no constant tables, so not disassembled. The female
  head's own colour register (185e808f wasn't in the exporter's skin set) and the option's
  default `chosen_materials` (F_Rock_Hair_Bass: purple; preset colours override them key by
  key) are now applied.
- Gains: `colourfit.py` measures albedo (texture x register) against GHWT's 17 preset photos:
  skin x1.12 (IQR 1.05-1.23), hair x1.9 (IQR 1.56-3.17): one median per kind, applied to all
  (carbuild HAIR_GAIN 1.9, SKIN_GAIN 1.12, hue kept past white). A fit to lit photos, not the
  shader's math. Pandora's blue and Rina's dark hair in their photos are the photos' light
  (skin_pandora is white; Rina's orange_1 reads brown in the venue's warm light).
- Wrists: `CarExporter._smooth_wrists` spreads forearm/twist/hand weights over non-skin cuff
  and glove vertices (4 passes): ghcheck Clive 16.3 -> 15.2, Casey 69.7 -> 56.1.
- Floor: feet/full venue_closeups shots (new `feet`, `full` shots) of Axel, Casey, Midori,
  Pandora, Marcus, Nick: feet on the stage, none floating or sunk; the raise stays.

## Metallica and Van Halen (2026-11-24)

Guitar Hero: Metallica (GoD 41560830) and Guitar Hero: Van Halen (4156083D) run World Tour's
engine; the same tools read them, switched with `--game ghm|ghvh` (games.py has the rosters):

```
python -I tools/ghwt/games.py extract ghm          # paks + talents into extract\x_ghm
python -I tools/ghwt/dropin.py --game ghm all      # <rb-imports>\ghm-work\dropin\game
python -I tools/ghwt/dropin.py --game ghvh all
```

Differences from World Tour:

- **No loose talent files.** The band members and guests are entries of
  `DATA/PAK/CAS/cas_full_parts.pak.xen` (named by full path in the pak, e.g.
  `c:/gh4_1_burn/data/models/talent/jameshetfield.skin.xen`). `games.extract` writes them to
  `MODELS/TALENT/` so the World Tour code paths find them.
- **"GZ" entries.** Each entry of those paks is `"GZ\0\0"`, u32 decompressed size, 8 zero bytes,
  raw deflate (chnk.gunzip; chnk.load handles CHNK, GZ and plain).
- **sMesh 0x90 bytes** (World Tour 0x70): an index-block descriptor (i32 offset, -1, -1, u32
  length, 0, 0x102) inserted at +0x2C moves the rest 0x18 on; the vertex block offset moves to
  +0x7C, the primitive to +0x84. wtskin tells them apart by where 0x00020040 sits.
- **New shader templates.** db49c07a (James Hetfield's head): normal, a second DXN normal,
  diffuse, specular (wtskin reorders to N, D, S, N2). 15dae507 (Wolfgang's alternate):
  SkinShaderEnvMap's four maps plus a DXT1. Three more on the drill outfits only (not built).
- **Skeletons** in ZONES/global.pak as World Tour's, one per talent (128 bones, same keys as
  bone_map.json); car_rocker_full_body.qb pairs each mesh with one. The `_2`/`AL2` skeletons are
  second-slot variants of the same rocker.

Rosters (one per mesh, the first skeleton the game pairs it with): Metallica 16 (James, Kirk,
Robert, Lars × modern / `_ALT` / `_ZomB`, Lemmy, King Diamond, Zach Harmon × 2); Van Halen 8
(Eddie, Alex, David Lee Roth, Wolfgang × 2). Left out: the drill outfits, GH_VH_David (bare
body) and BoneMan_Female.

Probe in game 2026-11-24 (main's band3 rebuilt 2026-11-24 14:38, profile
`ghm-work\ingame\p1`, port 21263, small_club_15, guitar, autoplay): James and Eddie listed under
OTHER with portraits and names, both play, both "posed on its own bone lengths (28 joints)". A
fresh save plays the career van cutscene after the first pick (ingame_check skips it).

### Metallica & Van Halen hair physics (2026-12-09)

Evaluated all hanging-hair candidates with `tools/ghcheck/clothsim.py` (30 steps/s, guitar + drum
`fast_spazz,fast_banger,medium_rocker`, `--clips 1 --every 12`). Enabled in `games.py` (`hair_auto`,
recipe version 2 in Content Import):

- **GHM (5):** `jameshetfield_alt` (2 back str, in 45.7/72.7 gtr, 48.5/58.2 drm, str 3.4/2.7, o3 2/0),
  `kirkhammett` (3 str, in 59.8/79.5 gtr, 63.6/71.3 drm, str 2.1/1.9, o3 0/0), `kirkhammett_alt`
  (3 str, in 55.0/67.5 gtr, 49.7/57.4 drm, str 2.2/1.8, o3 0/0), `kirkhammett_zomb` (1 str, str
  2.5/2.8, o3 0/0), `kingdiamond` (3 str, str 1.8/2.3, o3 0/0). Left rigid: `larsulrich_alt`
  (10.4-14.5x stretch tear at the side-lock seam, 8 faces > 3x) and `lemmykilmister` (6.3x stretch,
  14-18 faces > 3x).
- **GHVH (3):** `alex_van_halen_alt` (2 str, in 11.6/24.4 gtr, 18.0/27.6 drm, str 1.6/1.9, o3 0/0),
  `david_lee_roth_alt` (3 str, in 40.9/67.9 gtr, 48.2/48.0 drm, str 4.3/2.7, o3 3/0),
  `wolf_van_halen_alt` (1 str, str 1.3/1.3, o3 0/0).

In-game spot-check (2026-12-10, `ingame_check.py`, `small_club_15`, native captures + `venue_closeups.py`
+ `venue_hair.py`): `jameshetfield_alt` (cover 0/1670, swing max 4.16 in, hair stretch 2.05x, 0 faces > 3x;
only 12 stretched edges on the whole body at the singing mouth corners) and `david_lee_roth_alt` (loaded
with `console_hair_physics` 30 steps/s, 28 bone lengths, listed under `GUITAR HERO`, clean on stage).


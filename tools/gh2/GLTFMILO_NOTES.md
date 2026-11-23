# glTFMilo: notes for the GH2 characters pipeline

What glTFMilo does with `--type character`, read from its source and checked in band3
(2026-11-19). Notes only: glTFMilo has no license file, so none of its code, binaries or its
`char_hook.dta` go in this repo. Design: [2026-11-19-gh2-characters-design.md](../../docs/superpowers/specs/2026-11-19-gh2-characters-design.md).

## Version and where it is

- Release **Continuous Build 8** (tag `continuous-8`, 2026-07-09), asset `glTFMilo.zip`, built
  from commit `3c02a5497ede1a5d61023fb066cc8bfbe2e8a8e4` ("Add support for auto mesh splitting,
  hair bones"), which is also the repo's head on 2026-11-19. The exe reports
  `MiloGLTFUtils 1.0.0+3c02a5497ede1a5d61023fb066cc8bfbe2e8a8e4`.
- Kept outside the repo, in the checkout's `out/thirdparty/gltfmilo/` (git-ignored; the tools'
  default path), beside the glTF validator in `out/gltfval/` and the Python venv `out/gh2venv`
  (numpy, pillow, pygltflib, embreex):
  `release/` (the zip unpacked), `src/glTFMilo-3c02a54.../` (the source at that commit, for
  reading), and both zips.
- It's a framework-dependent .NET 8 app (`MiloGLTFUtils.runtimeconfig.json`: Microsoft.NETCore.App
  8.0.0); this PC has the 8.0.15 runtime, so no install was needed. Texture work goes through
  TeximpNet with native `FreeImage.dll` and `nvtt.dll` (in `release/runtimes/win-x64/native`).
- The exe is **`MiloGLTFUtils.exe`**, not `glTFMilo.exe` as its README says.

## Command line

The README's positional form (`glTFMilo.exe <in> <out> xbox`) **doesn't work** with this build:
the options are named and three are required, so it prints the help and errors. The form that
works:

```
MiloGLTFUtils.exe --input_path <model.glb> --output_path <prefab_name>.milo_xbox --platform xbox --type character [--ignore_tex_size_limits] [--report true]
```

- `--type` is compared case-sensitively in places: write `character` in lower case.
- `--game` defaults to `rb3` (others: `rb2`, `tbrb`).
- `--prelit` defaults to empty, which by its source makes every material **pre-lit** (`preLit`
  true); only `--prelit false` turns that off. Material extras can set it instead (below). But
  the Mats it writes read back `use_environ` true and `prelit` false (milo.py, in RB3's field
  order: blend, colour, use_environ, prelit, ...), as RB3's own character Mats do, and the game
  draws them without PRELIT (native view captures' option words, 2026-11-20). The dropins don't
  pass it.
- `--report true` prints the meshes, materials, textures and each mesh's influencing bones.
- `--outfit_config <json>` adds an OutfitConfig (not needed here). `--disable-splitting` is a
  hair debug flag.
- **The exit code is 0 even on errors.** Check the output file exists and the last line is
  `[SUCCESS] Milo scene created at ...`.
- Textures are written to `output_<n>.dds` in the **current directory** and deleted after, so
  run it from a scratch folder, one conversion at a time per folder.
- A `.milo_xbox` input runs the other direction (MiloglTF), which exports lights only.

## What the output contains

- A Milo **v28**, **uncompressed** container (magic `0xCABEDEAF`), the root a `Character`
  (rev 12 for RB3) named after the **input file's stem**: name the glb `prefab_<name>.glb`.
  RB3 and band3 load the uncompressed container as is.
- For RB3 characters the Character lists one subdir, `../../shared/char_shared.milo`. band3 loads
  a custom character from `char/main/custom/characters/<name>.milo`, so that resolves to
  `char/main/shared/char_shared.milo`. The skeleton itself isn't written: RB3's bones come from
  the game.
- Objects: one `Mesh` per glTF mesh primitive (more when it's split, below), one `Mat` per glTF
  material, and per material one `Tex` for the base colour (`<material>.tex`) plus
  `<material>_norm.tex`, `_emissive.tex`, `_spec.tex` when those maps are present. Then `Trans`
  objects for joints RB3 doesn't have, a `CharHair` (`hair.hair`) and `CharCollide`s for hair,
  `Group`s for glTF nodes that are neither mesh nor joint but have children (a node named
  `Armature` is skipped), `Light`s for punctual lights, `TransAnim`s (`<anim>.tnm`) for
  transform-only animations, and an `OutfitConfig` with `--outfit_config`. The GH2 exporter
  should write none of the extras: no lights, no animations, no wrapper nodes (or call the root
  `Armature`).
- The smoke test's output (3 boxes, one 64x64 texture): `Mesh gltf_gh2test_body.mesh`,
  `Mat gh2test.mat`, `Tex gh2test.tex`, 8.5 KB; with a 1024x1024 texture, 531 KB.

## Coordinates and bind pose

- **No coordinate conversion** for `--type character` (also `instrument`, `dancer`): positions,
  normals, tangents and node matrices are written as they are in the glTF. Write the glb in
  **Milo space: Z up, inches, RB3's axes** (RB3's characters stand about 70 in tall; the
  character's left is -X). Opened in Blender the model will lie on its back; that's expected.
  (Venues and `other` convert glTF's Y-up to Milo's Z-up: x, -z, y.)
- Matrices: glTFMilo copies SharpGLTF's `Matrix4x4` (row-vector convention) straight into Milo's
  3x4 transform, so a glTF node `matrix` (column-major) holds Milo's rows in order: x axis, y
  axis, z axis, position.
- **Bind pose = the glTF's node rest pose.** Each mesh bone's offset is the inverse of the
  joint node's *world* matrix times the mesh node's world matrix, both from the scene graph.
  `inverseBindMatrices` are **not read**. So the exporter must put every joint node where the
  mesh was skinned (its bind pose), and should leave skinned mesh nodes at identity (the smoke
  test did; a non-identity mesh node is untested).
- Joints named exactly like an RB3 bone get **no object of their own**: the mesh's bone list
  names them, and the game's skeleton drives them. glTFMilo's list of those names is exactly the
  492 `Trans` objects in RB3's `char/main/gen/skeleton.milo_xbox` (its inlined
  `skeleton_unshared.milo`), all with the `.mesh` suffix (`bone_spine3.mesh`, `bone_head.mesh`,
  `bone_L-foreArm.mesh`, ... including `bone_hair.mesh` and the instrument bones).
- Since the offset is taken against the glTF joint's world matrix, a vertex stays where it was
  relative to its bone, and the bone then moves to RB3's skeleton. Where GH2's joints aren't at
  RB3's rest positions, parts move apart or overlap at the joints: that's the design's
  proportions question. To bind exactly, put the RB3-named joints at RB3's rest pose
  (`smoke/rb3skel.py` writes it as JSON) and the mesh posed to match.
- Any other joint becomes a `Trans` named exactly like the joint (no `.mesh` added), parented
  to its parent joint (or to the Character if it has none), with the glTF local and world
  matrices. Nothing animates it, so it follows its parent rigidly: GH2-only bones (lips,
  eyelids, guitar bones) can stay as such children, or their weights can be folded into a
  parent before export.
- A joint named exactly **`neutral_bone`** gets no Trans, and influences on it are **dropped**
  (with one warning per mesh); the rest are renormalised. A vertex weighted only to it ends up
  with no bones at all. Don't use it.
- Only joints listed in a glTF skin count as bones; a node with children that's in no skin
  becomes a `Group`.

## Skinning limits

- JOINTS_0/WEIGHTS_0 and JOINTS_1/WEIGHTS_1 are read (up to 8 influences); per vertex they're
  sorted by weight, the **top 4 kept** and renormalised (a warning once per mesh).
- At most **40 bones per mesh** and 65535 vertices: a bigger mesh is split greedily into
  chunks, named `<mesh>.01.mesh`, `<mesh>.02.mesh` ... after the first (a warning says why). A
  single triangle touching more than 40 bones stops the export.
- Xbox meshes are written in RB3's compressed 36-byte vertex format (compression type 1).
- Needs NORMAL (an error if missing or all zero: "will likely appear black") and TEXCOORD_0
  (an error if missing or all zero). TANGENT is copied if present. COLOR_0 is copied unless the
  material has a normal map, which forces vertex colours to white and sets the Mesh's
  `has_ao_calculation`: the game then reads the white as baked occlusion (spherical harmonics,
  direction (1, 1, 1)). `ao.py` writes real occlusion there after glTFMilo
  (GH3_FORMAT_NOTES.md, "Ambient occlusion").

## Meshes and the `gltf_` prefix

- A mesh is named `<node name>.mesh` (a second primitive of the same node gets `_1`, `_2`...).
  **glTFMilo adds no `gltf_` prefix** (the design doc's note was wrong): the GH2 exporter must
  name its mesh nodes `gltf_...` itself if anything is to tell them apart (char_hook.dta
  matches `gltf_` anywhere in the name).
- Its Trans parent is the Character (the glb's stem). Its bounding sphere radius is written as 0
  (it still drew in every shot of the smoke test).
- Node **extras** on a mesh node change things: with any extras, `showing` becomes
  `milo_is_showing == 1` (so it's hidden unless that's set), plus `milo_draw_order`,
  `milo_sphere_radius`, `milo_sphere_center`, `milo_filename` (renames the object),
  `milo_obj_type`, `milo_note`. Write no extras on mesh nodes, or all of them.

## Materials and textures

- One Mat per glTF material, named `<material name>.mat`; its textures are named after the
  material too, so **each material gets its own copy** of its texture even when glTF materials
  share an image. Name materials uniquely per character (e.g. `gh2_<dir>_<mat>`).
- Base colour texture only from `pbrMetallicRoughness.baseColorTexture` (no factor-only
  materials: a material without one gets no texture and an error "will likely appear black").
- Mat settings: per-pixel lit, point and projected lights on, fog off, pre-lit (see
  `--prelit`), `cull` = not `doubleSided`, wrap from the sampler (clamp / mirror / repeat).
  A material whose name contains `_skin` gets the skin shader variation, `_hair` the hair one.
- **Specular: (1, 1, 1) at power 0**, specular2 (1, 1, 1) at 0, no specular map, rim black.
  RB3 floors the power at 0.5 (PS c2.w), so every point light adds about 0.4 of its colour
  over the whole side of the mesh facing it, nearly regardless of angle: in the venues the
  converted characters looked flat and evenly lit next to RB3's own (whose clothes have
  specular maps and powers 10-50, skin a rim). glTF can't carry a power over 1
  (`KHR_materials_specular`'s `specularFactor`, which glTFMilo takes as the power; SharpGLTF
  rejects more), so `matlight.py` writes the specular colour and power, rim and hair sheen into
  the milo after glTFMilo, from a `<prefab>.light.json` the exporters write; the specular map
  goes through glTF (`KHR_materials_specular`'s `specularColorTexture`, written as
  `<material>_spec.tex`, DXT5, alpha kept: RB3 multiplies the power by it). `milo.read_mat`
  reads rev 68's whole Mat (the tail's order inferred from RB3's, glTFMilo's and Deluxe's Mats).
  The same patch names RB3's skin/hair detail normal maps and its instruments' environment cube
  (on metal) in the Mats; those live in RB3's `colorpalettes.milo` and resolve by name, nothing
  is copied (GH3_FORMAT_NOTES.md, "Detail normal maps and environment maps"). glTFMilo's own
  `milo_normal_detail_map` extra isn't used: any material extra resets all the others.
  Deluxe's own GH3 Casey and Grim Ripper have the same kind of broad specular (Casey white at
  power 0-1, half her Mats with a map; Grim 0.63 at power 2, mostly without): Casey's sheen
  shows in the same venues.
- Alpha: `alphaMode MASK` gives an alpha cut at `alphaCutoff`; otherwise a texture with any
  transparency becomes DXT5 with alpha blending and alpha write; an opaque one DXT1. Hair cards
  probably want MASK (untested; blended alpha may sort badly).
- Normal map (`normalTexture`): BC5/ATI2 on Xbox, and it turns on the AO flag (vertex colours
  white; see Skinning limits). Emissive (`emissiveTexture`, DXT1) and specular (KHR_materials_specular's colour
  texture, DXT5; colour and factor too) are handled in this commit's code: untested here.
- **Material extras** (`milo_z_mode`, `milo_blend_mode`, `milo_alpha_cut`,
  `milo_alpha_threshold`, `milo_alpha_write`, `milo_use_environ`, `milo_emissive_multiplier`,
  `milo_cull`, `milo_point_lights`, `milo_normal_detail_map`, `milo_shader_variation`,
  `milo_prelit`): if a material has any extras, **all** of these are set from them, missing ones
  as 0 (z mode 0, blend 0, cull off, point lights off). Write no material extras, or all.
- Texture sizes: width and height must be multiples of 4 (else the export fails). Anything over
  512 on a side is **scaled down to fit 512x512** (Lanczos) unless `--ignore_tex_size_limits`.
  No mipmaps are made. The image is flipped vertically (glTF's top-left UV origin), compressed
  with nvtt, and stored linear (not tiled) with 16-bit words swapped for the Xbox.
- Checked in band3: a 1024x1024 quadrant/grid test pattern with `--ignore_tex_size_limits`
  draws intact on the character (no tiling scramble), and the heaps at the song's start were
  the same as with a 64x64 texture.

## Hair

- Joints whose names start with `bone_hair_` (any case) and that weight a mesh become strands of
  one `CharHair` named `hair.hair` (rev 11, simulated, wind `world.wind`). Strands split at
  branch points (each bone in one strand); `--disable-splitting` makes full root-to-leaf chains
  instead. Points taper; lengths come from world distances between bones.
- Physics from extras on a hair joint: `milo_hair_stiffness` (default 0.04), `_torsion` (0.1),
  `_inertia` (0.7), `_gravity` (1.0), `_friction` (0.3), `_weight` (0.5), `_wind`.
- Hair also adds an empty sphere `CharCollide` (`<mesh>.coll`, flags 0, radius 0) for each
  mesh marked as a collision mesh: extras `milo_obj_type` `CharCollide`, or a name ending
  `.coll` / `.collide` or containing `hair_collide`. No real collision shapes: none are
  needed for the hair to simulate (it does without any).
- The hair joints themselves are ordinary extra Trans objects; parent the chain's root to
  `bone_head.mesh` (or RB3's `bone_hair.mesh`, which RB3's own hair milos use; it sits on the
  head joint, unturned, in both genders' rests).
- What glTFMilo leaves out (read from its source and band3's recompiled
  `CharHair::Hookup`, 0x823A6B00): every strand's **hookup flags are 0**, and the game only
  hooks a collide to a strand when `collide.flags & strand.hookup_flags`, so its hair
  collides with nothing; point radii taper to 0 at the tip; a chain's last point lies along
  the last joint's local Y at the previous segment's length (a single-joint chain: the
  distance from its parent joint). `tools/gh2/hairphys.py` (`--hair physics` in the GH3
  converter) rewrites the CharHair and adds real CharCollides after glTFMilo: see
  [GH3_FORMAT_NOTES.md](../gh3/GH3_FORMAT_NOTES.md), "Hair physics".
- CharHair::Simulate sets each hair bone's world with **Y along its segment** (to the next
  point), Z carried down the strand from the root's X (CharHair::DoReset), so the joints must
  be bound that way or the mesh turns when the simulation takes over.

## char_hook.dta

glTFMilo's repo ships `Source/char_hook.dta` (not in the release zip). Once per boot (guarded by
`$char_exec`) it appends a script to the `start_shot` of `BandCamShot` types `band`, `band3`
and `closet` in `$syscfg`. At each such camera shot the script walks every screen's panels'
loaded dirs, their `BandCharacter`s and each character's `RndDir`s; in any dir holding a mesh
whose name contains `gltf_`, it hides every mesh whose name doesn't.

What it hides in practice (smoke test, mesh probe): a custom character's `BandCharacter`
(`player0`) has an `outfit` RndDir holding the custom scene's meshes **and RB3's stock head**:
`head.mesh`, `eyes.mesh`, `upperteeth.mesh`, `lowerteeth.mesh`, `tongue.mesh`. Without the hook,
with no saved description, the stock face poked through the test character's head box in song.
With the hook all five were hidden.

**band3 has no way to install it from files**: there's no boot-script folder, and the script
isn't one RB3 or Rock Band 3 Deluxe reads. In the smoke test it was run through band3's own web
server (`--http_enabled=true --http_allow_scripts=true`, `/execute`), test only.

**It isn't needed**: a saved BandCharDesc at `char/main/custom/characters/gen/<name>` with the
head hidden (as `gh2_meta.py` writes it) keeps the stock head from loading at all. With it, the
probe found the `outfit` dir held only `gltf_gh2test_body.mesh`. One catch: band3 gives prefabs
that hide their head `char/main/head/<male|female>/gen/head_custom.milo_xbox` if the user has
one, which would then sit on every GH2 character.

## Portraits (what the smoke test showed)

- With Rock Band 3 Deluxe, the overshell's Characters list draws
  `char/prefab/images/gen/<name>_keep.bmp_xbox`; band3's own `gen/<name>.bmp_xbox` isn't used
  there (without the Deluxe copy the list shows the silhouette).
- Deluxe draws it into a 1:2 (width:height) plane taller than the visible frame: a 256x256 test
  image was stretched to about 300x600 screen pixels from the top of the screen, and the frame
  shows roughly its 27%-88% band. Make portraits 256x512 like RB3's prefab ones (`gh2_meta.py`
  does).
- A `.bmp_xbox` with a little-endian 32-byte RndBitmap header and DXT blocks in linear order
  (16-bit words swapped) drew correctly: no tiling needed.
- Without a display name (main's build), the list shows the prefab name (`prefab_gh2test`),
  sorted after Deluxe's characters and before RB3's own.

## Smoke test recipe

Helpers in `tools/gh2/smoke/` (no GH2 or glTFMilo content):
`rb3skel.py` (RB3's rest pose as JSON), `make_test_glb.py` (three boxes on `bone_spine3`,
`bone_head`, `bone_L-foreArm`, joints at RB3's rest pose; a solid colour or a quadrant test
pattern), `make_portrait.py` (a test `.bmp_xbox`), `run_dta.py` (runs a DTA file through the
web server's `/execute`), `probe_meshes.dta` / `probe_names.dta` (log each BandCharacter's
RndDirs and their meshes' `showing` via `print_debug`), `pick_gh2test.b3t` (Characters list to
the test character), `song.b3t` (20th Century Boy on autoplay with screenshots).

From the worktree, with `W` = the worktree and `M` = the main checkout:

```
# 1. RB3's rest pose and the test glb, in Milo space
python -I tools/gh2/smoke/rb3skel.py C:/Users/Virtual/Desktop/rb-imports/extract/x_rb3/char/main/gen/skeleton.milo_xbox out/gh2_smoke/rb3_skeleton.json M/out/rb12_probe/tools
python -I tools/gh2/smoke/make_test_glb.py out/gh2_smoke/rb3_skeleton.json out/gh2_smoke/prefab_gh2test.glb pattern1024

# 2. Convert (from a scratch folder: it writes output_<n>.dds to the current directory)
cd out/gh2_smoke
../thirdparty/gltfmilo/release/MiloGLTFUtils.exe --input_path prefab_gh2test.glb --output_path prefab_gh2test.milo_xbox --platform xbox --type character --ignore_tex_size_limits --report true

# 3. Install into the test user data's game folder
#    <ud>/game/char/main/custom/characters/gen/prefab_gh2test.milo_xbox   the scene
#    <ud>/game/char/main/custom/characters/gen/prefab_gh2test.bmp_xbox    band3's portrait
#    <ud>/game/char/prefab/images/gen/prefab_gh2test_keep.bmp_xbox        Deluxe's portrait
#    <ud>/game/char/main/custom/characters/gen/prefab_gh2test             BandCharDesc, head hidden
#  with <ud> = W/out/gh2_test_user_data; portraits from make_portrait.py (<out> pattern 256 256),
#  the BandCharDesc from gh2_meta.py's chardesc("prefab_gh2test", "male")

# 4. Launch (main's build, minimized and muted) and boot; first run on a new user data folder
python -I M/tools/band3ctl.py --port 21231 launch --user-data W/out/gh2_test_user_data -- --test_random_seed=21 --http_enabled=true --http_port=21232 --http_address=127.0.0.1 --http_allow_scripts=true
python -I M/tools/band3ctl.py --port 21231 run M/tests/game/boot.b3t      # first boot only
#   later boots: "wait screen=splash_screen timeout=120s", then "press start until screen=main_hub_screen"

# 5. Main menu, overshell menu open (press start; check RETURN is highlighted), then
python -I M/tools/band3ctl.py --port 21231 run tools/gh2/smoke/pick_gh2test.b3t
python -I M/tools/band3ctl.py --port 21231 "press green; sleep 5s"            # pick it
python -I M/tools/band3ctl.py --port 21231 run tools/gh2/smoke/song.b3t
python -I tools/gh2/smoke/run_dta.py tools/gh2/smoke/probe_names.dta 21232   # what the outfit holds
python -I M/tools/band3ctl.py --port 21231 quit
```

Check in the log (`M/out/build/win-amd64-release/logs/band3_<n>.log`, the one naming the test
user data): `Custom character: prefab_gh2test (with its saved description)`, `NewFile:
char/main/custom/characters/gen/prefab_gh2test.milo_xbox` when it goes on stage, the
`print_debug: probe_name ...` lines, and `Memory (a song starting): main ... char ...`.
Screenshots land in `M/out/build/win-amd64-release/screenshots/`. `pick_gh2test.b3t` counts 19
up from the end of the list, which holds only while the custom characters sort right after
Deluxe's and RB3's 19 come last; with display names (names.txt) or more custom characters the
count changes.

## Smoke test results (2026-11-19, main's build `nightly-20261119-545bbb8-4-g9ea34736f-dirty`)

- Loaded and listed: `Custom character: prefab_gh2test`; in the Characters list as
  `prefab_gh2test`, pickable; the character then stood in the main menu's band.
- Played 20th Century Boy to the end on guitar (autoplay, full combo), the boxes following RB3's
  animation (head, chest and forearm in place, guitar in hand).
- Stock head: shows (face through the head box) without the hook or a description; hidden by
  `char_hook.dta`; not loaded at all with a head-hidden BandCharDesc.
- Heaps at the song's start: main 59.1 of 127.8 MB free, char 24.1 of 30.5 MB free, the same
  with the 1024x1024 texture (59.2 / 24.1) and with the description (59.1 / 24.2).

## Face and hands in game (2026-11-19)

What the game does with a custom character's face and finger joints, and what `gh2gltf.py`
does about it (the GH3 side: [GH3_FORMAT_NOTES.md](../gh3/GH3_FORMAT_NOTES.md), "Deluxe's GH3
characters as references" and "Fixes").

- In game every RB3-named joint is put where RB3's skeleton and animations put it: the face
  joints at RB3's offsets from `bone_head`, the finger joints at RB3's offsets from
  `bone_X-hand`. A vertex is carried rigidly by its joints from where it was bound, so a joint
  bound anywhere else displaces its vertices by the difference, at rest already.
- Hands: GH2's finger roots sit 1.4-2.4 in farther from the hand joint than RB3's (GH2's palms
  measure 4.8-6.0 in to the knuckles, RB3's 2.3-3.4; the knuckle spread 4.0 vs 2.9). Bound at
  GH2's own knuckles, every finger landed inside the palm in game: the stubby, creased,
  folded fingers (the mic poking through the hand). `hand_fit_transforms` now scales the hand
  about the hand joint to RB3's palm (Lars: x0.60 long, x0.72 wide), moves each finger segment
  onto RB3's hand-relative joint, scales it along the bone to RB3's length, and binds the finger
  joints there (default for `--bind gh2`; `--no-hand-fit` for the old). The hands come out
  smaller, with RB3's finger proportions.
- Face: GH2's lip and lid bones sit 1.5-3 in (metal1) and 2-4.4 in (deathmetal1) from where
  RB3's offsets put their RB3 twins (GH2's faces are bigger and higher on the head joint).
  The face joints stay at RB3's offsets (exact at rest: `--face rb3`, the default). The two other
  placements were tried and dropped, on RB3's rest skeleton (`render.py --rb3-rest --rest-only
  --focus bone_neck.mesh:12`): `--face gh2` (each RB3 face joint at its GH2 bone, as asked)
  tears the face at rest (lids pulled into the eyes, the mouth hanging open on its teeth),
  since the game moves those joints back to RB3's offsets; `--face fit` (the head joint moved
  so the offsets best match GH2's bones) keeps the face whole but sinks the head 2.6 in
  (Lars) into the shoulders and still leaves the face joints 0.5-3.2 in off.
- What does help: `--lip-damp 0.5` (default; 0 = old) moves half of each lip joint's weight to
  its RB3 parent (upper lip and corners to `bone_head`, lower lip to `bone_jaw`), so the lip
  joints' motion about pivots that are inches off moves the lips half as far. GH2's eyes are
  rigid meshes on the head (no eye joints), so the eyes need nothing.
- In game (2026-11-19, `[GH2] Lars`/`[GH2] Axel` new beside old, 20th Century Boy on vocals,
  `--test_random_seed=21`): the old mic hands are stubby folded fists, the mic poking through;
  the new ones close around the mic with separate fingers. Old Axel's mouth tore in some
  frames (the lower lip folded in, the gums showing beside the teeth); the new mouths opened as
  clean shapes in every close-up. Lars's old mouth showed only a crease along the upper lip.

## Blinks (2026-11-23)

GH2's upper lids are weighted to `bone_X-upperlid`, which sits at the eyeball's centre (0.1-0.3 in
from a sphere fitted to `eye-L`/`eye-R`; alterna1's 0.7 in behind it) and GH2 turns the lid
about it. The converter gives that weight to `bone_X-lid-blink`, and the game turns the lid
(the Blink viseme: male 27°, female 16°, plus CharEyes' lid tracking) about `bone_X-lid` on
`bone_X-eye-base`, at RB3's offset from the head joint and the gender's head shape: 0.4 in
(glam) to 3.5 in (deathmetal) from GH2's eyeballs (metal 1.6, goth 2.2, rock 1.4, punk 1.3,
funk 1.4, classic 1.5, alterna 0.6-0.8, rockabill 0.5; mostly GH2's eyes sitting higher on the
head). So the lids swung off the eyeball (beaked out in front of it, 0.3-1.0 in) and the
females' and deathmetal's hardly closed (16-35% of the eyeball hidden).

- `--eye-pivot lid` (the drop-in's default; `gh2gltf.py` keeps `rb3`): `bone_X-lid` (and with it
  the eye-base, eye and lid-blink joints) is bound at GH2's upperlid bone, and the
  `<prefab>.lengths` sidecar carries `bone_X-eye-base`'s offset from the head joint. band3 sets
  the sidecar's joints in CharIKScale::CaptureAfter, after the head shape (BandHeadShaper's
  `base` sets the eye-base once; no viseme or clip touches it): checked in game, the eye-base sat
  at the sidecar's offset in the hub and in a song. Nothing else of the face moves: the head
  joint, jaw, lips, brows and the lower lid stay at RB3's offsets, so the head stays on the neck
  (no drop) and the mouth is as before. Needs the sidecar: `--lengths none` keeps `rb3`, and a
  band3 without the own-lengths hook would show the lids an inch or more off.
- The blink angle is the game's and too small for GH2's wide-open lids turning about the eyeball
  (goth2 22% hidden, rock1 52%, deathmetal1 56%, metal1 80%). `EYE_BACK` moves each outfit's pivot
  back along the head's forward axis (0.25-1.5 eyeball radii) so the lid travels further on a
  longer lever while still sliding over the eyeball, picked by `tools/ghcheck/blink.py --sweep`.
  The lever turns CharEyes' lid tracking up just as much, and GH2's eyeballs (rigid on the
  head) don't look down with the lid: at 2 radii back the open lids hid up to 59% of the
  eyeball looking down at the look-at's limit, and in game goth2 sang with sleepy half-shut
  eyes. So the pick is the least offset that hides 95% of the eyeball, else the most hidden,
  within a 0.1 in eyeball poke and 30% tracking either way (the old drop-in's worst, rock1 32%).
  The men shut (deathmetal 1.00, metal 0.98, punk 1.00, glam 1.00, funk 0.97, rockabill
  0.9-0.99); the women's 16° blink still only half-closes (50-64%, against 22-67% before, the
  old rock lids getting there by swinging out in front of the eye).
- **Women (2026-11-23, second pass): band3 scales their blink.** Blink and CharEyes' lid tracking
  both turn the same joint, `bone_X-lid`, about the same pivot (the Blink viseme's only upper
  lid channels are `bone_X-lid.quat`; tracking rotates `bone_X-lid` too), so no converter-only
  split of the blink's lever from tracking's exists, and weights can't help (a lever is a
  pivot). The sidecar's `blink_scale <s>` (lengths.py) makes band3 add the Blink viseme at s
  times the blink weight (hook on `CharFaceServo::ApplyProceduralWeights`; quaternions add as
  w x q and `CharBones::ScaleAddIdentity` fills 1 - w unclamped, so s x 16° about; the lower
  lid rises s times as far too, on a joint no GH2 vertex follows). A long turn needs the lid's
  arc on the eyeball: about goth2's pivot 1.5 radii back the closing lid sank into the eyeball
  and the iris showed through (scale 2: 33% hidden), and about a pivot 0.23 in above its centre
  likewise. So:
  - `EYE_DOWN` (goths): pivot at GH2's upperlid bone (no `EYE_BACK`), 0.6/0.65 eyeball radii
    down, about the eyeball's centre; tracking falls from 0.27/0.30 to 0.13/0.10.
  - `LID_STOP` (alternas): CharEyes closes the lids to their midpoint once the upper `-blink`
    joint passes the lower one, which sits at RB3's offset, high on their big eyeballs
    (alterna2 stalled at 72% hidden; 99% with the clamp off). The sidecar puts
    `bone_X-eyelid-low-blink` (no vertices on it in any outfit) at the eyeball's centre +
    r * (-1 up, 0.3 forward), so the clamp only stops a shut lid.
  - `BLINK_SCALE`: alterna1 2, alterna2 3, goth1/goth2 3.5, rock1/rock2 2.5, the middle of the
    range hiding >= 95% (`blink.py --sweep ... --scales --down --stop`).
  Covers (blink.py, old -> new): alterna1 0.64 -> 0.97, alterna2 0.50 -> 1.00, goth1 0.55 ->
  0.99, goth2 0.57 -> 1.00, rock1 0.52 -> 1.00, rock2 0.50 -> 0.99; tracking and poke the same
  or lower; the men's files byte-identical. Needs a band3 with the hook: an older one skips
  the line with a warning and the women blink as before (the goths' pivot is then near the
  eyeball's centre, so they close less than the previous drop-in: goth1 0.28, goth2 0.25).
- `--eye-pivot eyeball` (the fitted centre) hid less than GH2's own pivot everywhere (alterna1
  21% against 42%, metal1 68% against 80%).
- Grim (a skull: lid bones, no eyeballs, nothing on the lids) keeps RB3's offsets; classic's eyes
  are behind his sunglasses.

## Own bone lengths (2026-11-20)

glTFMilo's milo can't say how long the bones are (RB3-named joints get no object; the game's
skeleton and deform rest decide). The converters write the bind's joint offsets beside it as
`gen/<prefab>.lengths` (`lengths.py`), which band3 gives the skeleton after the deform, so the
mesh isn't pulled to RB3's proportions. Details and results: [GH3_FORMAT_NOTES.md](../gh3/GH3_FORMAT_NOTES.md),
"Own bone lengths".

## GH2's own hair and cloth physics (2026-11-21)

Every GH2 outfit ships its own `CharHair` objects; `gh2gltf.py --hair physics` (the drop-in's
default since 2026-11-21; `dropin.py --hair rigid` for the build before) keeps their bones as
strands and `hairphys.py patch` writes one RB3 CharHair (rev 11) per GH2 object.

- **GH2's CharHair** (rev 2, `hairphys.read_gh2_hair`): Object fields, stiffness, torsion,
  inertia, gravity, weight, friction (RB3 reads the same six first, then slack), strands laid
  out as RB3's (root, angle, points, base and root matrices; no hookup), simulate; no wind. A
  point is RB3's pos (where GH2's simulation left it: stale in the outfits saved with a moved
  root), bone, length (to the next point; the last one's past its bone, 5 = never measured),
  then GH2's own collision where RB3 has radii: a shape number (0 none, 1-3), the Trans it's on
  (a bone or a `spot_*.trans` placed for it) and two distances. RB3's loader skips the number
  and name of a rev < 3 point. GH2's strand bones point their **Y down the strand**, as RB3's
  CharHair sets them. GH2 milos hold no CharCollide.
- **Inventory** (object: strands, root's parent; GH2 stiffness/torsion/inertia/weight):
  metal1 pony (hair01-03, head; .06/.3/.6/1), bangs (bangL, bangR); metal2 the same plus chain
  (chain01-02, spine3); punk1 hair (its bone_hair: the mohawk), chain, CharHair.hair (patches on
  the L thigh); punk2 hair (mohawk); glam1 hair (bangL01-02, bangR01-02, hair01-02); glam2 hair
  (hair01, bangL, bangR); goth1 bangs, wings (wing-L/R, spine3), pony_tail (hair01-04); goth2
  hair_bangs, coat_front (spine3), hair_long (hair01-03), coat_tail (coat-L01-02, coat-R01-02,
  pelvis), collar (collarL/R, spine3); rock1 chain, hair_front (L/R-hair01-03), hair_back
  (hair01-04); rock2 chain, hair_front (hair-front, R/L-hair01-02), jacket (jacket-L/R,
  spine2), hair_back (hair01-04), earrings (earring-L/R, head); alterna1 ponytail (its
  bone_hair), bangs (hair-L, bangs, hair-R); alterna2 chain, skirt (skirt-BL/BR/sideL/sideR,
  pelvis; FL/FC/FR exist but lead nothing), pony (hair-R01-03, hair-L01-03); deathmetal1
  hair_front (hair-L/R01-02), hair_back (hair01-03); deathmetal2 hair_back; funk1 hair (afro),
  CharHair.hair (chain01-02, leads nothing), coat_LR (coat-L/R, pelvis), coat_C (pelvis);
  rockabill1 hair (quiff); rockabill2 chain (chain01-03 on the pelvis: the wallet chain), hair;
  classic pants (R/L-bell on the knees), sleeves (L/R-sleeve on the forearms), hair (hair01-03),
  necklace (necklace01-02, scarf01-02, spine3); grim lantern (spine3; his robe has no bones and
  his wings are wings.drv's, neither a CharHair).
- **Physics** (`hairphys.physics_from_gh2`): RB3's CharHair is GH2's grown up (the same values,
  order, inches and frames), so stiffness, torsion, inertia, gravity and weight carry over as
  GH2 has them (weight isn't read by RB3's simulation at all). Friction goes to 0: RB3 damps the
  force change by it, and none of RB3's ~700 CharHairs (hair, coats, skirts, chains, earrings:
  scanned in x_rb3) sets it. No slack, wind as RB3's hair. GH2's values sit inside RB3's own
  ranges (hair 0.04-0.33 stiffness, cloth 0.04-0.12; RB3's coats and skirts 0.04-0.25).
- **Which bones**: a strand's GH2 bones are named `gh2hair_*` while the skin is read, then
  `Exporter.resample_strands` decides. Hair (hair/bang bones on the head) is re-rooted as the
  GH3 converter does (below the lids, GH2 having no eye bones; ~3 in points; weights projected
  and smoothed) into `bone_hair_<tag>-NN` under RB3's `bone_hair.mesh`, unless its root already
  sits at the nape behind the ears (Lars's back hair): then GH2's joints and weights stand.
  Cloth keeps GH2's joints and weights as `bone_hair_cloth_<tag>-NN` under the RB3 bone GH2
  hangs it from (pelvis, spine3, head, a knee, a forearm). A strand's last point lies past its
  last joint along the bone's Y, as far as the vertices it leads reach.
- **What stays rigid** (the GH3 rules, `_hair_plan`, plus): hair that hangs beside or in front
  of the face, stands up (mohawks, quiffs, the afro, Judy's high ponytail, fringes), leads
  little weight, is a tied pigtail (Judy 2's), sits on vertices the body holds too
  (reweight's "hair" moves to the head first), has a third or more of its weight on hair in
  front of the ears (Axel 2's and Izzy 2's side hair: Axel 2's tore against the back strand
  behind his ear in game), leads mostly vertices outside hair-named meshes (GH3's skin-shaded
  rule; Clive's hair is in his head and body meshes and swung in chunks over his shoulders in
  game) or hangs more than 15 in below
  the root (Pandora 2's 21 in ponytail: re-rooted lower so only 13.4 in swung, it still swung
  22 in in game, over her shoulder and in front of her chest, torn at the neck). Cloth that falls less than a fifth of its
  length (collars, wings, lapels), is longer than 18 in or barely leads the mesh. A cloth object
  simulates whole or not at all, and a strand whose mirror twin stays rigid stays rigid (metal1's
  bangs). Rigid strands fold where the rigid build puts them; an outfit left with nothing is
  the rigid build byte for byte. GH2 objects whose strands lead the same vertices (10 or more
  at >= 10% each) become one CharHair with the physics of the one leading the most weight
  (`merge_shared`): Xavier's coat is one mesh on coat_LR (0.12 stiffness, 0.4 torsion) and
  coat_C (0.04, 0.1), and simulated apart its pieces parted in game and the coat's inside
  showed through its back; Axel 2's pony and bangs and Casey's front and back hair merge too.
- **Hookups and collides**: hair as the GH3 converter's (RB3's long hair by where it hangs).
  Skirts and coat tails hook RB3's legs collides (0xF00: hips 0x400/0x800 on the pelvis, thigh
  cigars 0x100/0x200, from a plain pair of RB3 trousers per gender on their exo_ bones, which
  sit on the pelvis and thighs; fitted like the head's and torso's), point radius 1; chest
  chains and the lantern the chest and shoulders/arms (0x32; with the legs' too when they hang
  within a foot of the pelvis: Grim's hourglass sank into his lap on drums), radius 0.5 (1.5 / 2.5 and 0.75 /
  1 with the neck hooked were tried: `fit_to_rest` shrank the thigh and chest collides so the
  cloth could rest, and Judy 2's skirt and chain sank into her thighs and chest in every
  capture, 1043 vertices against 166); earrings neck, face, head and their shoulder; sleeves and trouser bells nothing (RB3 has no
  forearm or shin collides). `patch` renames glTFMilo's `hair.hair` after the first object and
  adds the others (`band3-hair-2` specs; GH3's single-object specs patch as before).
- **Simulated in the drop-in** (14 outfits change; goth1, punk2, alterna1, rockabill1 and grim
  are the rigid build byte for byte): metal1 pony; metal2 pony, chain; punk1 chain; glam1 back
  hair; glam2 back hair; goth2 coat tails, coat front; rock1 back hair, chain; rock2 back and
  side hair (one CharHair), chain, earrings; alterna2 skirt (4 strands); deathmetal1/2 back
  hair (on GH2's own nape joints); funk1 coat (3 strands, one CharHair); rockabill2 wallet
  chain; classic trouser bells, sleeves, necklace and scarf.
- **Worse than rigid stays rigid** (`RIGID_IN_GAME`, from the in-game counts below): Judy 2's
  chain (213 vertices into her neck and chest against the rigid build's 126) and Grim's
  hourglass (399 into his lap on drums against 197). Checked in game after (Grim guitar,
  Judy 2 drums, Pandora bass, all three on stage): Judy 2's skirt 124 vertices inside against
  the rigid build's 125 (seated, its sides lie in her thighs in both), swing 1.2 in; Pandora's
  coat tails 3 against 6, swinging up to 12.4 in in her turns, stretch 2.6x (rigid 1.7x).
- **In game** (2026-11-21; the worktree's build, small_club_15, 20th Century Boy, seed 21,
  players 1-3 on guitar, drums and bass picking the GH2 characters, 6 points x 3 captures 5
  frames apart; `tools/ghvenue/venue_hair.py` in the head's frame and the new
  `venue_cloth.py`, whose `inside` counts cloth vertices gone into the body against where the
  rigid build has them in the same frame; sheets in `Desktop\rb-imports\gh2-work\phys_ab`):
  hair over the face 0-3 vertices a capture (rock2's side locks touch her jaw in some, as GH3
  Casey 1's), swing 3-11 in, hair stretch under 2.6x but metal2 3.4x (one draw); skirts and
  coats into the legs about as the rigid build (funk1 16 / 16, goth2 6 / 10, classic 249 /
  261, rockabill2 215 / 238), Judy 2 213 / 126 (her chain sinks into her neck in big kicks:
  142 vertices in one capture), Grim's hourglass better standing (243 / 402) and worse on
  drums (399 / 197: it hangs into his lap; hooking the thigh collides didn't change it). What
  the captures showed and the rules above came from: first tries with bigger cloth radii and
  the neck hooked (Judy 2 1043 / 166), Pandora 2's ponytail capped at 13.4 in, Clive's and
  Axel 2's side hair, Xavier's coat as two CharHairs.
- **Cost** (Casey, Clive and Judy 2 on stage: the most strands, 15; physics, rigid,
  physics, rigid, the same song and seed, `venue_run.py --stats`, an RDP session): game frame
  mean 31.45 / 31.46 / 31.47 / 31.45 ms, p95 32.71 / 32.76 / 32.81 / 32.77 (the session's
  display cap holds it at ~31.7 fps, so a small cost wouldn't show); heaps at the song's
  start main 59.1 / 58.9 / 58.9 / 59.1 MB free, char 23.3 / 23.5 / 23.4 / 23.3: none
  measurable.
- **At the console's rate** (2026-11-23): band3's `console_hair_physics` steps every CharHair
  at the console's 30 a second (f = 30) at any frame rate; before, the in-game checks above ran
  at up to 210 steps a second, which swings more. tools/ghcheck/clothsim.py at 30 against 60
  for the 14 simulated outfits (`Desktop\rb-imports\physics_fix\gh_rate_table.txt`): inside,
  ahead, swing and stretch within a few percent, faces past 3x 0-12 either way (glam1, goth2
  and metal1 drums one or two more, glam2 and rockabill2 half as many). No outfit gets worse
  than the rigid build where it wasn't already at 60, so the rules and physics stand.
- **ghcheck** (own lengths, the 19, before = the rigid drop-in): scores change only where
  cloth got its own joints (glTFMilo's influence trimming with one more bone): alterna2 61.09
  -> 62.36, classic 22.24 -> 22.22, goth2 14.15 -> 14.14; total 1332.13 -> 1333.38. Classic's,
  funk1's and goth2's meshes went over 40 bones and glTFMilo cut them into chunks differently
  (the same vertices; ao.py's colours differ at the new seams).

## Head shape (2026-11-20)

The game shapes a character's head (`BandCharacter::DeformHead`, BandHeadShaper) only when its
outfit has a `head.mesh`: a prefab that hides its head kept the face bones (the eyes' and
lids' pivots, brows, teeth) of whatever head its pooled BandCharacter last had, the other
gender's too. band3 gives such a character its gender's neutral head shape
(`src/Hooks/custom_characters.cpp`), and the converters bind against it (tools/ghcheck/rig.py;
[GH3_FORMAT_NOTES.md](../gh3/GH3_FORMAT_NOTES.md), "Head shape and the eyes"). `gh2_meta.py`'s
descriptions set the head sliders to 0.5, BandHeadShaper's neutral.

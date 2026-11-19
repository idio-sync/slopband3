# Guitar Hero II characters in band3: design

Date: 2026-11-19. Status: draft for approval.

## Intent

The user wants Guitar Hero II's characters as band members in band3, built from their own
Xbox 360 disc copy. It's handled like the Rock Band 1/2 import: tools turn the disc's files into a private test
folder of assets that the user drops into the recomp's game folder. Nothing from the disc goes into
band3's repo or releases. GH2 is first because its engine (Harmonix's Milo) is RB3's ancestor;
Guitar Hero III (Neversoft's engine) is a later, separate design that will reuse this pipeline's
back half.

## Goals

- Each GH2 character outfit becomes a ready-made session musician the player can pick in RB3's
  Characters list and play a full song with, on any instrument, using RB3's animations.
- One entry per outfit model in its default colour: 19 characters (user's choice). The other
  colours are a later addition.
- Each has its GH2 select-screen photo as its portrait and a readable name that tells the
  outfits apart (for example "Axel Steel (GH2) Outfit 1").
- Everything is rebuilt from the GoD by one tool run, like `buildall.py` for the venues.
- The output lands in the existing private drop-in folder
  `C:\Users\Virtual\Desktop\rb-imports\band3-assets\game\...`, beside the RB1/RB2 assets
  (my call: one folder installs everything).

## Non-goals

- Guitar Hero III or later games (next design).
- Mixing GH2 pieces in the character creator. Each GH2 outfit is one whole-body model.
- GH2's own animations, moves or guitars; characters move like RB3 band members.
- GH2's backing-band models (metal_bass, metal_drummer, metal_keyboard, metal_singer,
  female_singer) and its 13 crowd models. They can come later.
- An importer inside band3; GH2 venues.

## Anti-goals

- Overwriting any RB3 or Deluxe file. New paths only.
- Committing GH2 assets, or anything converted from them, to the repo.
- Committing or redistributing glTFMilo or its `char_hook.dta`: the repo has no license.
- Any change in how band3 behaves when the drop-in files are absent.

## What's there today

**The disc** (surveyed 2026-11-19 with `out/rb12_probe/tools` godfs.py / godark.py):
`Desktop\rb-imports\Guitar Hero II (GOD)\Guitar Hero II\415607E7\00007000\D9AFCCCEC6CB9CE6B84C.data`.
One ARK v3 (`gen/main.hdr` + `main_0.ark`, 7912 entries). godark.py extracts from it as is.

- Characters: `char/<dir>/ng/gen/<dir>.milo_xbox`, plus `<dir>_ui.milo_xbox` (the select-screen
  model). Textures under `char/<dir>/ng/textures/gen/`. Anims under `char/<dir>/anims/gen/`
  (not needed). Dirs: metal1/2, punk1/2, glam1/2, goth1/2, rock1/2, alterna1/2,
  deathmetal1/2, funk1, rockabill1/2, classic, grim: 19 outfit models. Each comes in 4
  colours: photos `photo_<dir><n>` with n = 0..3 (76 photos). Colours are presumably applied
  by `OutfitLoader` or a colour palette rather than separate models (Axel's outfit 1 has one
  body texture); the builder confirms how. Probable cast (confirm
  from GH2's `ui/eng` text): Axel Steel (metal), Johnny Napalm (punk), Izzy Sparks (glam),
  Pandora (goth), Casey Lynch (rock), Judy Nails (alterna), Lars Ümlaüt (deathmetal),
  Xavier Stone (funk), Eddie Knox (rockabill), Clive Winston (classic), Grim Ripper (grim).
- Portraits: `ui/image/ng/gen/photo_<dir><n>_keep.bmp_xbox`: `photo_metal10..13` are outfit
  metal1's four colours, `photo_metal20..23` are metal2's, `photo_grim0..3` are grim's.
- Format: Milo v25 (magic 0xCBBEDEAF, raw deflate blocks) like RB1/RB2, but the decompressed
  stream is **little-endian** (RB1/RB2 are big-endian). The root dir type is `BandCharacter`.
  Axel (metal1): 283 objects: 128 Mesh, 111 Trans, 8 Tex, 6 Mat, 5 RndDir, 3 Group, plus
  character helpers (CharHair, CharEyes, CharLookAt, CharIKHand, FaceFxLipSyncServo,
  OutfitLoader, ...).
- Bones: 67 of Axel's 88 `bone_*.mesh` names are in RB3's `char/main/gen/skeleton.milo_xbox`
  (spine, clavicles, arms, twists, fingers, legs, toes, head, neck, jaw, brows, cheeks).
  GH2-only bones: face (`upperlip-*`, `lowerlip-*`, `lip-L/R-corner`, `L/R-upperlid`), hair
  (`hair01-03`, `bangL/R`), and guitar/prop bones (`fret`, `strum`, `fret_hand`,
  `strum_hand`, `pos_guitar`, `door`). Whether GH2's proportions match RB3's rest pose is
  **unknown**.

**glTFMilo** (github.com/ihatecompvir/glTFMilo, C#, latest "Continuous Build 8", 2026-07;
no license file). Read from its source, not yet run here:

- `--type character` writes a `Character` that lists `../../shared/char_shared.milo` as a
  subdir. RB3's skeleton comes from there; glTFMilo doesn't write it.
- glTF joints named exactly like an RB3 bone, with the `.mesh` suffix, get no object of their
  own: the mesh is skinned to the game's bone. Other joints become extra `Trans` objects
  parented to their parent joint.
- Bind pose comes from the joints' and mesh's world matrices in the glTF; glTF's
  inverseBindMatrices aren't used. At most 4 influences per vertex and 40 bones per mesh
  chunk (it splits bigger meshes).
- `bone_hair_*` joint chains become a `CharHair`.
- Materials: base colour and normal maps only (specular is open issue #3). A normal map
  forces vertex colours to white. Textures are scaled down to 512x512 unless
  `--ignore_tex_size_limits` is passed. GH2's body textures are 1024x1024.
- Mesh names get a `gltf_` prefix. Its `char_hook.dta` hides a character's non-`gltf_` meshes
  at the start of each band camera shot.
- The Milo→glTF direction (MiloglTF) exports lights only, so no help reading GH2.

**band3**:

- `src/Hooks/custom_characters.cpp` (RB3E's custom characters) adds every
  `char/main/custom/characters/gen/prefab_<name>.milo_xbox` as a session musician.
  - Portrait: `gen/<name>.bmp_xbox`. With Deluxe, also `char/prefab/images/gen/<name>_keep.bmp_xbox`.
  - An optional BandCharDesc can sit at `gen/<name>`.
  - Checked in game with a Deluxe scene; **never with real glTFMilo output**.
  - Docs: `docs/integrations.md`, "Custom characters".
- Classic characters show translated names through a Localize fallback
  (`ClassicCharacterName`). The Characters list is now about 317 entries;
  `hidden_characters.cpp` already handles the slot array's 256 cap.
- Reusable tools: out/rb12_probe/tools (godark, miloinfo, miloedit, outfitmilo, the Tex
  rev 10→11 note), tools/chardesc.py (BandCharDesc read/write), tools/classic_chars.py.

## Approaches

1. **Milo → Milo.** Write RB3 v28 whole-body outfit milos ourselves, the way Deluxe does
   Casey and Ozzy. Most faithful (original textures, no 512 cap, specular kept), but it needs a
   skinned-mesh writer we don't have. Proportion fixes would be numeric only.
2. **Milo → glTF → glTFMilo (chosen by the user).** We write only the GH2 reader and a glTF
   writer. glTFMilo does the RB3 side, and band3 already loads its output. Each character
   passes through a file that can be opened in Blender, and GH3 can reuse the back half.
   Costs: an outside tool, base colour and normal maps only, and the 512 cap unless
   overridden.
3. **Load GH2's character scene almost as is.** Dropped: RB3 lacks GH2 classes (OutfitLoader,
   CharDriverMidi, FaceFxLipSyncServo, ...). The RB2 parent-scene probe crashed the same way
   (call to junk 0x3F000000).

## Design

### Pipeline (one rebuild script, Python, `-I`)

1. **Extract** `char/<dir>/**` for the 22 outfits, `char/shared/**` and `ui/image/ng/gen/photo_*`
   from the GoD with godark.py.
2. **Read** each `<dir>.milo_xbox`, little-endian v25. Needed classes: Trans (names,
   parents, local transforms), Mesh (vertices, normals, UVs, faces, bone list, weights),
   Mat (texture links), Tex (Xbox texture data: untile and byte-swap to plain DXT, then
   PNG or DDS), Group/RndDir only as far as needed to find what's visible. Skip the Char*
   helper classes.
3. **Write a .glb** per outfit. Joints keep GH2's names, so the 67 shared bones bind to
   RB3's. GH2-only bones are handled like this (the probe settles the details):
   - Lip and eyelid bones map to RB3's nearest face bones (`liptop_*`, `lowlip_*`,
     `lipcorner`, `lid`) where one exists, or else fold into `bone_jaw` / `bone_head`.
   - Hair bones become a `bone_hair_*` chain so glTFMilo makes a CharHair, or fold into
     `bone_head` if that misbehaves.
   - Guitar and prop bones are dropped; no GH2 mesh should be weighted to them.
   Write textures at full size and pass `--ignore_tex_size_limits` unless the probe shows
   problems.
4. **Convert** with `glTFMilo.exe --type character` to `prefab_gh2_<dir>.milo_xbox`.
   glTFMilo comes from its GitHub release (or a `dotnet` build of a pinned commit), kept in
   its own folder under `out/`, never committed.
5. **Package** the outfit: portrait `gen/prefab_gh2_<dir>.bmp_xbox` (the loader's
   `gen/<name>.bmp_xbox`; plus Deluxe's
   `char/prefab/images/gen/prefab_gh2_<dir>_keep.bmp_xbox`), a BandCharDesc at `gen/prefab_gh2_<dir>`
   (gender, stock RB3 instruments, via tools/chardesc.py) and the display name.
6. **Install** into the drop-in folder. `char_hook.dta` goes into the private drop-in only,
   unless band3 hides the stock meshes itself (step 7).

### band3 changes (small, committed)

- Display names: a Localize fallback for `prefab_gh2_*`, read from a text file the tools
  write into the drop-in (like `clothes.txt`), so the repo holds no GH2 text.
- Possibly: hide non-`gltf_` meshes for band3's own custom characters in code, so the user
  doesn't need glTFMilo's unlicensed `char_hook.dta`. Only if the probe shows it's needed.
- Nothing else is expected: the custom character loader already covers the rest.

### Probe first: Axel Steel (metal1), one outfit

Before building the rest, one outfit goes end to end. The probe answers:

1. Does real glTFMilo output load in band3, and get listed and picked in the Characters list?
2. Proportions: does the body hold together when RB3's skeleton animates it (arms on the
   guitar neck, hands on drumsticks, head on the neck)? If not, stop and show the user
   screenshots with the options before going further. The likely fix is rebinding the
   mesh to RB3's rest pose.
3. Face: does the mouth move or stay shut? Is it acceptable?
4. Looks: textures, normal maps, transparency (hair cards), full-size textures.
5. Memory: the heap logs with one and with four GH2 characters on stage.

Rule for probe results (my call): a problem the tools can fix without changing what the user
sees, like a texture format, a bone mapping or a material setting, gets fixed and the probe
carries on. Anything that changes how the characters look or behave in a way the user
would notice comes back to the user with screenshots before the batch:
- proportions,
- a mouth that stays shut,
- textures shrunk to fit memory,
- fewer characters on stage at once.

### Verification

- Launch only through tools/band3ctl.py, minimized and muted, on the session's own port, and
  stop only that PID. The user gave standing approval for test launches during this GH2 work
  (2026-11-19); no need to ask before each one.
- Screenshots need the user's RDP session active (`query user`); ask before relying on them.
- Per outfit: listed in Characters with portrait and name; picked; a full song played on
  guitar, bass, drums, vocals and keys (5 songs total, or one per instrument across outfits);
  closet/character view checked once.
- Regression: boot and play a song without the drop-in; log has no new lines; `tests.cmd`
  passes, with unit tests for any pure helper (name parsing, the name file).

## Left to the builder

- Where the tools live (out/gh2_probe/tools during the probe; move to `tools/` once stable,
  like chardesc.py), and how they share code with the RB1/RB2 tools.
- GH2 class revisions and field layouts (MiloLib / MiloEditor source can be read as a
  format reference; not copied).
- Outfit-to-photo and dir-to-name mapping from GH2's own data.
- Gender per outfit (from the BandCharacter or obvious from the model).
- Exact face/hair bone mapping, settled by the probe.

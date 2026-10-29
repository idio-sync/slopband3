# RB3Enhanced's Milo scene mods in band3: design

Date: 2026-10-29. Status: implemented the same day (branch `milo-mods`); see
[Outcome](#outcome) at the end for what changed from this design and the answers to the open
questions.

## Goal

Port the three RB3Enhanced (RB3E) features band3 still lacks, all from RB3E's
`source/MiloSceneHooks.c`:

| | Feature | What a player or modder gets |
|---|---|---|
| A | Scene object replacement | One object inside a `.milo` scene (a mesh, a texture, a material...) replaced by a loose file, without rebuilding the scene or the ARK |
| B | Version 34 meshes | Meshes from Guitar Hero II (360), Rock Band 1 and 2 load with the right shape in RB3 |
| C | Dynamic custom characters | Character `.milo` files dropped in a folder appear as extra prefab characters, with their own portraits, and a custom head for prefabs that hide theirs |

Out of scope: RB3E's Wii and PS3 paths, its `DirLoaderOpenFile` speed-up (commented
out in RB3E itself), and anything for converting models (that's glTFMilo's job,
below).

## Background

### What RB3E does

All of these are RB3E Xbox 360 TU5 hooks, written by ihatecompvir:

| RB3E commit | Date | Change |
|---|---|---|
| 3d6f3537 | 2022-12-07 | Milo file replacer, endian detection (A) |
| bfcd5dee | 2024-04-16 | Patch to fix reading version 34 meshes (B) |
| e01b4966, 7bfe844a | 2025-10-18 | Custom head milo when a prefab hides its head (C) |
| 79b11d9b | 2025-11-28 | Dynamic character loader: "automatically generates prefabs in-game for every character milo in /char/main/custom/characters/gen/" (C) |
| 82885572 | 2026-10-11 | Rawfile fixes |

How RB3E wires them up (`source/rb3enhanced.c`, `include/ports_xbox360.h`):

| Hook | Address | Kind |
|---|---|---|
| `LoadObj` (A) | 0x827562E4, the `bctrl` to `Object::PreLoad` in `DirLoader::LoadObjs` | call site replaced (`POKE_BL`) |
| `VertexReadHook` (B) | 0x82418704 and 0x82418748, the two `Vector3` reads of a mesh vertex | call sites replaced (`POKE_BL`) |
| `MakeOutfitPathHook` (C) | 0x82335220 `BandCharDesc::MakeOutfitPath` | whole-function hook |
| `DirLoaderLoadObjectsHook` (C) | 0x82757B00 `DirLoader::LoadObjects` | whole-function hook |
| `GetPrefabPortraitPathHook` (C) | 0x825D8078 `GetPortraitPath` | whole-function hook |

Data addresses it reads: `RndMesh::gRev` 0x82CC2638, `gNullSymbol` 0x82C71838,
`gPrefabs` 0x82CBE1B8. Functions it calls: `FileStream::FileStream(path, type, ...)`
0x827C3340, `BandCharDesc::NewObject` 0x823399C0, `FileExists` 0x825175B0.

The custom characters are made with **glTFMilo** (github.com/ihatecompvir/glTFMilo,
last updated 2026-07): `glTFMilo.exe <file.gltf/glb> <output.milo> xbox --type
character`. It turns a glTF character into an RB3 Milo scene whose meshes are named
`gltf_*`, and ships a `char_hook.dta` script that hides a character's own meshes
when it has `gltf_` ones.

### What band3 has today

- **Loose files** ([src/Hooks/file.cpp](../../../src/Hooks/file.cpp),
  [loose_name.h](../../../src/Hooks/loose_name.h), [settings.md, Loose
  files](../../settings.md#loose-files-mods)): a file in the game data folder or the
  user data root's `game` folder replaces the ARK file at the same path. band3 lists
  those folders at startup, `(..)` folders work as in RB3E's packages, and names are
  capped at 250 characters. This covers RB3E's whole-file `NewFile` redirect, not A,
  which replaces an object *inside* a scene.
- **Hooks** are whole-function overrides: a `REX_FUNC(Name)` in `src/` takes over the
  generated weak function, which stays callable as `__imp__Name`. Generated function
  names for every address above are in `band3_functions.toml`:
  `DirLoader__LoadObjs` (0x82756260, holds A's call site), `op_shr_824186F0` (B's
  vertex reader), `BinStream__ReadVector3` (0x822741B0), `BinStream__ReadEndian`
  (0x827C5058), `BandCharDesc__MakeOutfitPath`, `DirLoader__LoadObjects`,
  `GetPrefabPortraitPath`, `BandCharDesc__NewObject`, `FileStream____ct`, `FileExists`.
- **Mid-function hooks**: the recompiler SDK supports them (`[[midasm_hook]]` in the
  manifest; keys seen in `rexglue.exe`: `name`, `registers`, `jump_address`,
  `jump_address_on_true`, `jump_address_on_false`, `return_on_true`,
  `return_on_false`, `after_instruction`; struct `MidAsmHook` in
  `.rexglue-sdk/include/rex/codegen/config.h`). **band3 has never used one**, and a new
  hook means running `rexglue codegen` again.

## Design

### B: version 34 meshes (smallest; do first)

**Facts checked in band3's generated code.** `op_shr_824186F0` (0x824186F0, size
0x16C) is `operator>>(BinStream&, RndMesh::Vert&)`. It calls
`BinStream__ReadVector3` exactly twice: the position (call at 0x82418704) and the
normal (0x82418748). Between them and after, it reads other fields depending on
`RndMesh::gRev` (`lis r29,-32052; lwz r11,9784(r29)` = 0x82CC2638).

**The bug.** RB3's reader takes revision 34 vertices as three floats, but GH2-360,
RB1 and RB2 meshes at revision 34 store four (x, y, z, w). Every vertex after the
first is then read 4 bytes off.

**Fix, without a mid-function hook:**

- Override `op_shr_824186F0`: set a `thread_local` flag, call `__imp__`, clear the flag.
- Override `BinStream__ReadVector3`: call `__imp__`. If the flag is set and `gRev == 34`,
  read and drop 4 more bytes with `BinStream__ReadEndian(stream, scratch, 4)`, the call
  RB3E makes. The scratch buffer goes on the guest stack below the caller's frame, as
  `origin_icons.cpp`'s `CallContext` does.

Only that one function's two `Vector3`s are affected, as with RB3E's two patched
calls. `ReadVector3` is called elsewhere, which costs one `thread_local` test per call.

### A: scene object replacement

**Behaviour (RB3E's).** As `DirLoader::LoadObjs` pre-loads each object of a scene,
the replacement path is built as:

- take the stream's name (`BinStream` vtable `Name()`, for example
  `char/main/foo/gen/bar.milo_xbox`);
- drop its last 10 characters (`.milo_xbox`);
- add `/` and the object's name: `char/main/foo/gen/bar/<object name>`.

If a loose file exists at that path:

1. RB3E opens it with `FileStream(path, 2, 0)` (type 2 = outside the ARK).
2. It reads the first 4 bytes. A value over 100 means a little-endian file (GH2 and
   earlier), and the stream's `littleEndian` flag is set to match.
3. It seeks back to the start.
4. It calls `object->PreLoad(fileStream)` instead of `PreLoad(sceneStream)`.
5. It destroys the stream.

**Call site (checked).** In band3's `DirLoader__LoadObjs`, at 0x827562E4:

    lwz r11,0(r29); mr r3,r29; lwz r4,56(r30); lwz r11,72(r11); mtctr r11; bctrl
    → REX_CALL_INDIRECT_FUNC(ctx.ctr.u32)

`r3` is the object and `r4` the scene's stream. Vtable offset 72 is slot 18,
`preLoad` in RB3E's `Object_vtable`. A virtual call can't be taken over by a function
override, so there are two options:

- **A1, a mid-function hook (recommended).** Add a `[[midasm_hook]]` at 0x827562E4
  that takes `r29` (object) and `r30` (loader), or `r3`/`r4`. It returns true when it
  pre-loaded from a loose file itself, with `jump_address_on_true = 0x827562E8` to skip
  the original `bctrl`; otherwise the game's call runs. This is band3's first
  mid-function hook. Step one is a throwaway hook that only logs, to settle the TOML
  syntax, the generated hook's signature (registers passed by reference?) and whether
  a codegen run changes anything else in `generated/`.
- **A2, fallback: rewrite `DirLoader__LoadObjs`** (0x1DC bytes, about 119
  instructions) in C++ from the generated code, with the replacement at the `PreLoad`
  call. There's no codegen, but it's a copy of game logic to keep right by hand. Use
  it only if A1's codegen turns out to be a problem.

**band3 specifics:**

- *Looking the file up.* Use band3's loose-file index: the `LooseName()` of the built
  path, checked with `band3::GameFileExists`. Don't use a filesystem call for every
  object of every scene; RB3E's per-object `GetFileAttributes` is the slow part it
  meant to optimize. That keeps the cost at one hash lookup per object.
- *Opening it.* Construct the guest `FileStream` (`FileStream____ct`) on the guest
  stack or heap with the ARK-style path. band3's `NewFile` hook already serves loose
  files for ARK paths (`file.cpp`), so the type-0 (ARK) open reaches the loose file. If
  it doesn't for a path that isn't in the ARK, use type 2 with the `game:\` path, as
  RB3E does. Find out which in the first test.
- *Endianness.* Copy RB3E's test (first word > 100 means little-endian), and get
  `FileStream`'s `littleEndian` offset from RB3E's `include/rb3/BinStream.h`. Check it
  against the generated `FileStream____ct`.
- *The stream's name* comes from the `BinStream` vtable's `Name()` slot (RB3E's
  `stream->vtable->name`). Check the slot against the generated code, and guard the
  "drop 10 characters" against names that don't end `.milo_xbox` (RB3E doesn't).
- *Logging.* Log each replacement at info level, like the loose-file `NewFile: <path>`
  lines: `Scene object: <object> in <scene> from <file>`.

### C: dynamic custom characters

**User-facing layout** (RB3E's, with band3's loose-file roots: the game data folder
and the user data `game` folder):

| File | What it is |
|---|---|
| `char/main/custom/characters/gen/<name>.milo_xbox` | the character, from glTFMilo |
| `char/main/custom/characters/gen/<name>` (no extension, optional) | a saved `BandCharDesc` (the prefab's description) to load as is |
| `char/main/custom/characters/<name>.bmp`, so `gen/<name>.bmp_xbox` on disk | its portrait (RB3E returns the `.bmp` path; the game adds `gen/` and `_xbox`; check this in the first test) |
| `char/main/head/<male\|female>/gen/head_custom.milo_xbox` | head used when a prefab hides its own |

**Hooks (all whole-function overrides):**

1. **`DirLoader__LoadObjects(FilePath*, callback, BinStream*)`.** When the path is
   `char/main/shared/prefabs.milo`, call `__imp__` first. If that returns null, log RB3E's
   "Failed to load original prefabs.milo" and return. Then, for each `<name>.milo_xbox`
   in the folder above (band3's loose-file index, both roots, de-duplicated):
   - Remember `<name>` (RB3E caps it at 128 names of up to 63 characters; band3 can
     use a `std::vector<std::string>` with a sane cap and a warning past it).
   - `BandCharDesc__NewObject()` returns the `Hmx::Object*`; the `BandCharDesc` is at
     object − 0x238 on Xbox.
   - If the raw `<name>` file exists, open a `FileStream` on it, detect endianness
     (first word > 0xFFFF means little-endian), and call vtable `load` (slot 10,
     +40). Otherwise set `prefab` (+0x0C) to the `<name>` symbol.
   - Set all 12 outfit parts' `mName` to `gNullSymbol`, then part 0's to `<name>`,
     the marker hook 2 looks for.
   - Call vtable `setName` (slot 16, +64) with `(<name>, prefabDir)` to add it to the
     prefab directory.
2. **`BandCharDesc__MakeOutfitPath(BandCharDesc*, Symbol part, FilePath* out)`.**
   - If `head.hideHead` (+0x20) is 1, the part is `head`, and
     `char/main/head/<gender>/head_custom.milo` exists (`FileExists` with flags 0 or
     0x10002), set `out` to that path (gender is the symbol at +0x10).
   - If the part is `eyebrows` and outfit part 0's name contains `prefab_`, set `out`
     to `char/main/custom/characters/<part 0 name>.milo`.

   So the first outfit part loads the whole glTFMilo scene. Otherwise call `__imp__`.
3. **`GetPrefabPortraitPath(PrefabChar*) -> const char*`.** Call `__imp__`. If the result
   contains a registered `<name>`, return `char/main/custom/characters/<name>.bmp`.

**band3 specifics:**

- *Guest memory.* RB3E `malloc`s the path it puts in `out`'s `buf` and returns a
  `static char[]` for the portrait. Both work on the console because RB3E runs inside
  the game's address space; in band3 those strings must live in guest memory.
  - For `out`, assign through the game's own `String`/`FilePath` setter. Find which
    one in the generated `MakeOutfitPath` and in `src/Game` (`String_ct` is already
    used by some hooks). Don't write a host pointer into `buf`.
  - For the portrait, keep a small guest buffer per registered name, allocated once
    with the game's allocator (`operator_new`, as `origin_icons.cpp` does).
- *Layouts to verify before trusting RB3E's numbers.* RB3E's
  `include/rb3/BandCharDesc.h` puts `prefab` at +0x0C, `gender` at +0x10, `head` at
  +0x18 (`hideHead` at +0x20), `outfit` at +0x70, with parts 0x18 bytes each from
  +0x78 and `mName` at +0x8 in a part. The object-to-`BandCharDesc` delta is 0x238.
  Check each against the generated `MakeOutfitPath`, `BandCharDesc__NewObject` and the
  RB3 decomp (github.com/ihatecompvir/rb3).
- *Memory.* Each extra character costs scene memory when shown. band3's main heap
  was the limit before (memory: the Take On Me crash, the console OOM at 827BCBC4), and
  characters may use the char heap (`char_heap_size`). With several custom characters,
  watch `heap_report`'s logs and note the limit in the docs.
- *Deluxe.* Rock Band 3 Deluxe already adds its own characters (Fry, He-Man, Zelda
  appeared in test runs) inside its ARK's `prefabs.milo`. Custom prefabs append to the
  same directory, so check for name clashes: a custom file named like a Deluxe prefab
  should warn and be skipped, not replace it silently. Also check whether Deluxe already
  ships a `head_custom.milo` (the ARK headers weren't greppable; run once with
  `log_level = debug` and look for it among the `(ARK)` reads).
- *glTFMilo's `char_hook.dta`* is a separate script mod (it hides a character's own
  meshes when `gltf_` meshes are present). It isn't part of RB3E's loader. Say in the
  docs that it's needed for glTFMilo characters, and test with it.

### No new settings

As in RB3E, all three follow the loose files: nothing changes unless such files exist.
RB3E's `DisableRawfiles` has no band3 equivalent today, and this doesn't add one.

## Build order and commits

One worktree, a commit per step, each built and tested before the next:

1. **B, version 34 meshes:** two overrides, no codegen.
2. **Mid-function hook spike:** a logging-only `[[midasm_hook]]` at 0x827562E4; record
   the TOML form and the generated signature in a short note in `docs/dev/`.
   Drop or keep it as the base for step 3.
3. **A, scene object replacement**, on the hook from step 2 (or A2 if step 2 fails).
4. **C, custom heads:** the `MakeOutfitPath` head branch alone (small, testable on its own).
5. **C, custom prefabs:** the `LoadObjects`, `MakeOutfitPath` eyebrows branch, and
   portrait hooks.
6. **Docs:** `docs/integrations.md` (RB3E section) and `docs/settings.md` (Loose files):
   folder layout, glTFMilo, `char_hook.dta`, the memory note.

## Test plan

Launch through `tools/band3ctl.py` as usual (minimized, muted).

- **B:** needs a mesh at revision 34. Take one from an RB2 or GH2-360 scene: MiloEditor
  (github.com/ihatecompvir/MiloEditor) can export a single object. Drop it in with A
  (step 3), or as a whole loose `.milo_xbox` replacing a scene. Screenshot the object
  before and after: an unfixed mesh shows torn, spiky geometry. Without such an asset,
  B is code-checked only: the two reads, the gRev test and the 4-byte skip.
- **A:** replace one texture or mesh in a menu scene you can see (a main menu milo
  object, found with MiloEditor). Check the `Scene object:` log line and a screenshot.
  Also check a little-endian (GH2) object if one is at hand.
- **C, heads:** a prefab with `hideHead` set, plus `head_custom.milo_xbox`; check the
  character on the character select or closet screen.
- **C, prefabs:** convert a free rigged glTF (for example a Khronos sample character)
  with glTFMilo, `--type character`. Install it with `char_hook.dta`, open the
  prefab/character list and screenshot it with its portrait. Check the log and that a
  song plays with it in the band. Check the heap logs with 1 and with 5 characters.
- **Regression:** boot to the main menu and play a song with no loose files; the log
  should have no new lines. Run the unit tests (`tests.cmd`); hooks have no unit tests,
  but any pure helpers added (name parsing, path building) should get some.

## Open questions

1. The `[[midasm_hook]]` TOML syntax and generated signature (step 2 settles it).
2. Does `FileStream` type 0 reach band3's loose files for a path that isn't in the ARK,
   or is type 2 with `game:\` needed? (step 3)
3. The portrait's on-disk name: `gen/<name>.bmp_xbox`, or `.png_xbox`? (step 5)
4. Do RB3E's `BandCharDesc` offsets and the 0x238 delta hold for the TU5 build band3
   runs (Deluxe's xex)? (step 4)
5. Which of the three do players actually want? Nothing here measures it. C is the
   newest and the one glTFMilo is built around; A is how RB3E rawfile mods swap single
   objects; B only matters with old-game assets. If time is short, ask before doing all
   three.

## Outcome

Built in the order above, one commit each, all but B checked in game:

- **B** as designed. No revision 34 asset was at hand, so it's code-checked only; a song played
  normally with it.
- **A** on mid-function hooks (A1). Differences from the design:
  - Two hooks, not one: the object's `PostLoad` (vtable +76, the `bctrl` at 0x82756328) reads
    from the stream as well, sometimes on a later frame than `PreLoad`. Both read the loose file,
    which stays open between them, and the game's own `ReadDead` after `PostLoad` skips the
    scene's copy up to its ADDEADDE. RB3E only swaps the stream for `PreLoad`.
  - A scene inlined in another has its objects under the outer file's folder (the overshell
    player panel's are in `ui/overshell/gen/overshell/`), so each scene's folder is logged once
    at debug level.
  - Checked by replacing the overshell's `connect_controller.tex`. The little-endian path is
    untested.
- **C, heads** as designed, through the game's `FilePath::Set` rather than a malloc'd buffer.
  Checked with Deluxe's Big Smoke and Isaac, which hide their heads.
- **C, prefabs.** Differences:
  - The game lists a prefab only if its name's first `_` part is `prefab`
    (`PrefabMgr::PrefabMgr`), so names must start with `prefab_`; others are skipped with a
    warning.
  - Only characters band3 added get the eyebrows path, where RB3E redirects any part 0 name
    containing `prefab_`.
  - Checked with Deluxe's Isaac scene as `prefab_band3test`: listed, picked and played in a
    song. The list sorts by translated name, so an untranslated one sits after Deluxe's group.
- **Docs**: `docs/integrations.md` (Scene objects, old meshes and custom characters) and a
  pointer from `docs/settings.md`.

Answers to the open questions:

1. The hooks are in `band3_midasm_hooks.toml`. Codegen declares each as
   `extern bool Name(PPCRegister& r1, ...)` with C++ linkage, the listed registers by reference,
   and no ctx or base. The build reruns codegen when a TOML changes, and only the two generated
   files with the hooked code changed. `sub_82756258`, which starts 8 bytes before
   `DirLoader::LoadObjs`, gets the hooks too.
2. Type 0 does reach loose files, through band3's `NewFile` hook.
3. `gen/<name>.bmp_xbox`. Deluxe's overshell list doesn't use `GetPortraitPath`: its
   `slot_states` script loads `char/prefab/images/gen/<name>_keep.bmp_xbox` itself.
4. Yes: the offsets were checked in the generated code (`MakeOutfitPath`, `Outfit::GetPiece`,
   `BandCharDesc::NewObject`) and in game.
5. Still open; all three were done.

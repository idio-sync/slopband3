# Content Import: design

Date: 2026-11-22 (updated 2026-11-24: songs-first rollout). Status: approved design.

## Intent

Let a player bring content from their **own** Xbox 360 copies of Rock Band 1, Rock Band 2,
Guitar Hero II and Guitar Hero III (and GH:A) into band3 from a new **Content Import** settings
section, instead of the developer-only Python pipelines used today. band3 never ships, hosts or
shares converted game data: every file is built on the player's machine from the player's copies,
and the game reads it from there.

The RB1/RB2 scripts already live in `tools/rb12/` (including `song_import.py`, `song_stfs.py`,
`buildall.py`, `theaters.py`, `sfxgraft.py`, `clothes.py`, `classic_chars.py`, `shotfix.py`) and
GH scripts in `tools/gh2/`, `tools/gh3/`. Today the asset pipelines still rely on a hand-made
venv, pre-extracted trees, and developer listings (`out\rb12_probe\listings`), while the RB1/RB2
disc-song importer (`tools/rb12/song_import.py`) is pure Python stdlib and reads GoD dumps
directly. band3's game side already reads all imported assets (imported venues + venue era,
theater hook, band-name signs, game movies, classic in-game sounds, classic clothes + characters,
`names_*.txt`, `.lengths` sidecars, neutral head shape, drummer seat) and already supports
live-adding STFS song packages (`src/Content/live_content.h: AddLivePackages`). The work is the
unified importer framework, runtime management, mount/scan wiring, and Settings UI.

## Goals

- A settings category, usable from the launcher **and** in game, that imports, rebuilds and
  removes each game's content, with a toggle per content type.
- **Roll out in vertical slices:** ship **RB1/RB2 disc songs first** (self-contained, pure stdlib
  Python, no RB3/Deluxe ARK dependency, hot-addable in game), then **RB1/RB2 game assets**
  (venues, movies, sounds, clothes, characters), then **GH2/GH3 (and GH:A) characters**.
- The player picks a GoD root or `.data` folder, a disc image (`.iso`), or an extracted disc
  folder; band3 works out which game(s) it holds. A picked folder holding several copies imports
  them all at once.
- Asset output matching the content verified in the drop-in folder (same recipes). Target is
  byte-identical; differences are allowed only when explained (e.g. a newer pinned numpy or
  replacing `scipy.spatial.cKDTree` in `patchbake.py`) and then checked in game. Reference output
  and inputs for comparison: `Desktop\rb-imports\band3-assets` and `Desktop\rb-imports\extract`
  (x_rb1, x_rb2, x_rb3, x_rb1disc, x_rb2disc, x_gh2, x_gh3).
- Clean Remove, safe rebuild (never a half-built import in the game), clear progress, cancel and
  per-item errors.
- Know when an install is stale (the tools improved) and rebuild just what changed.
- One importer framework for all four games; the developer command lines (`tools/rb12/import_rb*_songs.py`,
  `tools/gh2/dropin.py`, `tools/gh3/dropin.py`, etc.) keep working as thin wrappers over it.

## Non-goals (v1)

- **GH2 / GH3 songs.** Deferred (GH2 MIDI/multitrack unchecked; GH3 `.qb` charts + XMA/Ogg
  needs chart converter + audio transcode). RB1/RB2 disc songs **are** in scope and ship first.
- Auto-detection / drive searches for these games: picker only (the player's decision).
- PS3 / Wii copies (other formats; nothing we have reads them).
- The unshipped research threads: RB2 camera shots, moving EQ displays, menu themes and shell
  sounds, attract/extra videos, GH colours, Grim Ripper wings, Deluxe's own Casey/Grim fixes.
- macOS (the ARM/Mac port is a spike; nothing here should block it, nothing is built for it).

## Anti-goals (a failure even if it works)

- Any game data, any file derived from game data (including the `out\rb12_probe\listings`
  files: `rb3_ark.txt`, `dx_ark.txt`, `rb3_assets.dta`, `dx_new_assets.dta`, `rb2_ui_objects.dta`,
  `rb1_ark.txt`, `rb2_ark.txt`, `rb3_skeleton.txt`), glTFMilo, `char_hook.dta`, or anything from
  unlicensed tools in the repo, a release, or a download band3 hosts.
- Overwriting or shadowing RB3 / Deluxe content: imports stay additive (new paths only), as the
  game-side code already assumes.
- An import that leaves the game broken or half-installed when it fails or is cancelled.
- Searching the player's drives without being asked.
- Killing processes by image name (cancel stops band3's own child by PID).

## Constraints

- band3 is GPL-2.0-or-later. Nothing GPL-3/LGPL-3 (Onyx, YARG.Core) is copied; formats are
  written from our own notes and public CC0/MIT docs.
- glTFMilo has no licence and isn't used by the shipped importer (see Approaches).
- Windows and Linux builds both ship (nightly.yml builds both).
- The game mounts `game:\` at start (`src/game_writes.h`: the writes folder over the game data,
  listed once at mount), so new imports appear after a restart.
- Memory: content counts already sit inside RB3's heap budget (GH: 42 characters played with
  three players; venues/clothes as in the drop-in). Nothing here adds content beyond the drop-in.

## Approaches

Decided with the user, one question at a time:

1. **Running the converters**
   - A. *Chosen:* our Python as is, on a pinned Python runtime **downloaded on first import**
     (not in the band3 zip). Keeps the verified code path and small zips. The lockfile grows by
     phase (automatically upgrading via `<lock hash>`): bare CPython 3.11 (~15–25 MB) for
     Phase 1–4 RB1/RB2 songs (100% stdlib), adding `numpy` (~53 MB unpacked; replacing
     `scipy.spatial.cKDTree` in `patchbake.py`) for RB1/RB2 game assets, then `Pillow`/`pygltflib`/
     `embreex` for GH2/GH3 characters.
   - B. Same runtime inside every band3 zip: offline from day one, +~60 MB per release for a
     feature most players won't use.
   - C. Port to C++: no Python, but >400 KB of tuned Python (AO bake, hair physics, patch bake,
     graft rules) to rewrite and re-verify; weeks to months.
2. **glTFMilo** (GH characters)
   - A. Download on consent + .NET 8 check: fastest, exact, but the `continuous-8` tag can vanish,
     it's Windows-only in practice (FreeImage/nvtt natives), and it's unlicensed.
   - B. *Chosen:* write RB3 character milos ourselves in Python beside `tools/gh2/milo.py`,
     verified against glTFMilo's output for all 42 characters. RB1/RB2 songs ship first, then
     RB1/RB2 game assets; GH2/GH3 (and GH:A) rows arrive when the writer matches.
   - C. A now, B later: builds consent/.NET plumbing only to throw it away.
3. **Where the player's copies come from**: *chosen* a picker only (GoD root or `.data`, `.iso`,
   extracted folder, identified automatically; a folder with several copies imports them all).
   Rejected: auto-detect from the drive search (the user didn't want it).
4. **Where output goes**
   - *Chosen:* a per-game directory under `<user data>\imports\<game>\`:
     - `songs\`: single-song STFS packages (`rb1-<short>.stfs`, `rb2-<short>.stfs`), appended to
       `live_content`'s scan **after** `content_folders` (so any official export DLC the player
       already owns wins automatically, and Remove = delete one folder).
     - `game\`: read-only `game:\` layer mounted between the writes folder and the game data.
     Remove = delete one folder; rebuilds swap in atomically.
   - Rejected: merging into `<user data>\game\` or mutating `content_folders` (mixes with Deluxe's
     writes or user DLC folders, riskier Remove, half-built states visible).
5. **Where it can run**: *chosen* launcher and in game (user's decision). In game, newly imported
   songs are announced immediately via `content::AddLivePackages` (playable in Quickplay without
   a restart); game-layer assets and any rebuild/removal of existing imports stage via
   `pending.json` and apply after a restart, which band3 offers.

## What the player sees

A new settings category **Content Import** (Category `kImport`, after Other apps, before
Advanced; label as in the sketch). Rows:

```
Content Import
  Add a copy…                     pick a GoD, .iso or folder
  ── Rock Band 2 ── D:\Xbox\45410869          Imported 2026-11-22 · up to date
     Songs                  ✔   84 disc songs (skips exports you already have)
     Venues                 ✔   56 venues (clubs, arenas, theaters) + their crowd   (Phase 5)
     Characters             ✔   103 classic characters (needs Clothes)              (Phase 5)
     Clothes                ✔   241 tops, hair, hats, gloves                        (Phase 5)
     In-game sounds         ✔   classic misses, overdrive, count-in…                (Phase 5)
     Intro & credits movies ✔                                                       (Phase 5)
     Import / Rebuild / Remove
  ── Rock Band 1 ── E:\RB1.iso                Not imported
     Songs ✔   Venues ✔   Intro & credits movies ✔   In-game sounds (from RB2 when both)
     Import
  ── Guitar Hero II ──  Characters (19)   (shown once the milo writer lands)
  Import all                      runs every copy that has changes
```

- **Add a copy…** opens an in-app picker derived from Find Rock Band 3's browser (drives, folders,
  disc images already listed as `kDiscImage`) plus two system-dialog rows for mouse users ("Choose
  a folder…" and "Choose an .iso…", since `FolderPicker` separates folder vs file dialogs). A
  picked file must be an `.iso`; a picked folder is searched **only inside itself, a few levels
  down** (GoD roots like `<titleid>\00007000\<hash>`, `.data` folders, folders of `.iso`s,
  extracted discs) and every identified copy gets its own group. Remembered paths live in the
  manifest (below); a copy that's gone shows "Not found at …: pick it again" and still allows
  Remove.
- **Content per game** (each only what it really has):

  | Game | Content types | Built from (today's tools) |
  |---|---|---|
  | RB1 | Songs (disc STFS packages), Venues (41: 32 club/arena + 9 theaters, crowd), Movies (intro, credits), In-game sounds (only when no RB2) | `song_import`/`song_stfs`; then `buildall`, `theaters`, `crowd`, `lightmats`, `labelfix`/`labelfonts`/`fontconv`, `sfxgraft` |
  | RB2 | Songs (disc STFS packages), Venues (56: 45 + 11 theaters, crowd), Movies, In-game sounds, Clothes (241), Characters (103) | the same + `clothes`, `garment`, `outfitmilo`, `patchbake`, `classic_chars`, `chardesc` |
  | GH2 | Characters (19) | `tools/gh2` (after the milo writer) |
  | GH3 / GH:A | Characters (23 / GH:A) | `tools/gh3` (after the milo writer) |

- **RB1/RB2 disc songs (Phase 1–4)**: built directly from the disc ARK into
  `<user data>\imports\<game>\songs\rb<N>-<shortname>.stfs` via `song_import`/`song_stfs`
  (band3 already decrypts disc moggs in `src/Video/mogg_crypt.cpp`). Because RB2 disc entries omit
  numeric `song_id`s (and get deterministic CRC32 IDs), duplicate skipping against the player's
  existing `content_folders` matches **both `song_id` and `shortname`** so official export DLC
  isn't duplicated under a second ID.
- **RB1 on its own is supported** (user's decision). An RB1-only import builds songs, venues,
  crowd and movies from RB1's disc alone, and in-game sounds from RB1's bank. Band-name signs use
  RB1's own fonts when its disc has them (converted as labelfonts does RB2's), otherwise those
  signs stay hidden as the host's are. When RB2 is also imported, RB1's build may read RB2's copy
  (shared fonts, sounds as today); the RB1 manifest records which RB2 fingerprint it used, so
  adding or removing RB2 later marks just those RB1 types stale. Similarly, **RB2 on its own**
  must not require RB1's `characters.dtb` in `classic_chars.py` (label `[RB1]` vs `[RB2]` when RB1
  is present, or use a clean fallback when RB2 is alone). Classic character portraits
  (`classic_portraits.py` requires a live game closet capture) are omitted in v1 unless added
  later—verify RB3 and `CharactersScreen` fall back cleanly when absent. The build reads only the
  copies the player has added; nothing searches for the other game.
- **Plain Rock Band 3 (no Deluxe) is supported for every type** (user's decision): with no
  Deluxe patch ark the Deluxe-derived lists are empty and the builders take their RB3-only
  paths. A full import onto plain RB3 is part of the test plan (below), not flagged to players.
- **Dependencies switch on for you**: Characters turns Clothes on; turning Clothes off while
  Characters is on asks first. Venues always carry their crowd sounds, sign fonts and the old
  sets' shared files. RB1's in-game sounds are 51/52 RB2's, so with both copies RB2 supplies
  them and RB1's toggle reads "from Rock Band 2".
- **Status per game**: Not imported · Imported <date> · up to date · Newer build available
  (<content types>) · Copy not found · Last import failed (<when>, see log).
- **Import / Rebuild / Remove** per game, and **Import all** for every group with pending work.
  Remove asks, then deletes that game's layer.
- **Copy identity**: title ID, then a fingerprint (SHA-256 of the ARK header for RB1/RB2/GH2; of a
  fixed set of paks for GH3). Fingerprints of the copies these recipes were verified on are
  listed in the repo (hashes only); others import with "untested version" in the confirm box
  and the log.
- **Settings docs**: a "Content Import" section in docs/settings.md (what each type adds, where
  the settings that use it are: Venue / Venues from, Game movies, In-game sounds, the creator's
  shops, Characters), replacing the drop-in README for players.

### Progress, cancel, errors

- Starting an import opens a progress box: current game and content type, item counter
  ("venues 23/56"), a bar, elapsed and an estimate (from per-type durations recorded in the
  recipe table, then from this run), and **Cancel**. Leaving the box keeps the import running;
  the section's status rows show progress, and the launcher's Play / leaving Settings while one
  runs asks: wait, cancel, or (in game) keep it running.
- Before starting: a disk-space check against each type's recorded output size plus scratch
  (venues ~1.6 GB) on the user-data drive; the runtime download (~60 MB) asks once with its size
  and source.
- Per-item failures don't sink the import: "55 of 56 venues built: theater_04_rb2 failed (see
  log)". The manifest records what was built. Fatal problems (runtime download, unreadable copy,
  no RB3 game data, out of space) stop with one plain sentence.
- Log: `<user data>\logs\import_<game>_<yyyymmdd-hhmmss>.log` (the child's full output + the
  runner's lines). The result box has "Open log".
- In game: the child runs at below-normal priority with a capped worker count (the game keeps
  its frame rate); when it finishes, a note says it applies after a restart and offers it
  (the in-game settings' existing `restart` host).

## How it's built

### Framework (Python, in the repo)

`tools/content_import/` package:

- `sources/`: readers for the player's copies: GoD (Data parts → disc filesystem, from
  godfs.py/godark.py), .iso and extracted folders (XDVDFS), ARK v3/v5 (RB1/RB2/GH2) and v6
  (RB3, matching `src/Content/ark_archive`), GH3 paks (tools/gh3/pak.py), DTB decrypt. A `Copy`
  object answers `identify()`, `list()`, `read(path)` with no extraction step. RB3 inputs come
  from band3's game data folder (main ark + patch ark where the verified builds used them; the
  builder confirms which the verified x_rb3 tree was taken from and matches it).
- `games/rb1.py`, `rb2.py`, `gh2.py`, `gh3.py`: each declares its content types, their recipe
  version, dependencies, recorded size/duration, and a build function. The current scripts'
  logic moves in as modules (venue graft, theaters, crowd, lightmats, labels/fonts, sfxgraft,
  clothes/garment/outfitmilo/patchbake, classic_chars/chardesc, gh2/gh3 converters, matlight,
  ao, hairphys, lengths). Curated knowledge we wrote (host choices, DROP class lists, STAND_INS,
  garment ITEMS, RIGID_IN_GAME, names, bone_map.json) is ours and lives in the repo.
- **Listings derived from game data are computed at import time** from the player's RB3 (and
  Deluxe's patch ark if present) instead of reading `out\rb12_probe\listings`. Since some
  recipes depend on whether Deluxe is installed (classic_chars reads dx_ark, clothes reads
  dx_new_assets), the RB3/Deluxe fingerprint is part of the manifest and a change marks the
  affected types stale.
- `runner.py`: `python -I -m content_import build --copy <path> --game rb2 --types songs
  [--rb3 <game data>] --out <imports\rb2.new> [--skip-songs <json>] --jobs N`, printing
  **prefixed** JSON lines (`@@IMPORT {"stage":..,"type":..,"done":n,"total":m,"item":..,"error":..}`)
  so stray library warnings or tracebacks on merged stdout/stderr go cleanly to the log without
  breaking progress parsing, plus a final summary; and `identify <path>` (lists copies found in a
  file/folder) for the picker.
- The developer entry points (`tools/rb12/import_rb1_songs.py`, `import_rb2_songs.py`,
  `tools/gh2/dropin.py`, `tools/gh3/dropin.py`, a `buildall` equivalent) stay working as thin
  wrappers over the framework, taking extracted trees or copies.
- Research/diagnostics scripts under `tools/rb12/` stay out of `tools/content_import/` (see
  Developer-only).

### Our character milo writer (replaces glTFMilo)

A Python module writing what glTFMilo's `--type character` writes for our glbs (object set,
classes and revisions as documented in `tools/gh2/GLTFMILO_NOTES.md`: meshes incl. auto split,
Mats, Tex with Xbox DXT encoding and mips, the hair CharHair from `bone_hair_*`, CharCollides,
the head-hidden BandCharDesc path), so matlight/ao/hairphys/lengths keep patching the same
objects (or are folded into the writer). Acceptance: for all 42 characters, an object-by-object
comparison against glTFMilo's output (developer-only script; it needs glTFMilo locally) shows
only explained differences, ghcheck scores are no worse, and an in-game pass of all 42 (load,
play, three-player memory) is clean. Until then the GH rows are hidden.

### Runtime

- Pinned lock file in the repo: CPython 3.11.x (python.org embeddable zip on Windows,
  python-build-standalone on Linux) plus platform wheels from PyPI, each with URL + SHA-256.
  - **Phase 1–4 (RB1/RB2 songs):** bare CPython 3.11 only (zero third-party wheels; ~15–25 MB).
  - **Phase 5 (RB1/RB2 assets):** add pinned `numpy` wheel (replacing `scipy.spatial.cKDTree` in
    `patchbake.py` with vectorized NumPy nearest-centroid search so `scipy` ~40 MB isn't needed).
  - **Phase 6 (GH2/GH3 characters):** add `Pillow`, `pygltflib` (+ deps), and `embreex`.
  Fetched by band3 (its existing `src/Net` HTTP/SHA-256/zip helpers), verified, unpacked to
  `<user data>\runtime\python-<lock hash>\`; a band3 build with a new lock fetches the new set
  and deletes old ones it owns. Nothing is hosted by us.
- Licences (we don't redistribute them, but for the record): CPython PSF; numpy BSD-3 (OpenBLAS
  BSD, gfortran runtime GPL + runtime exception); Pillow MIT-CMU; pygltflib MIT (+ its MIT deps);
  embreex BSD-2 with Embree and TBB Apache-2.0. All run in a separate process.
- Our `.py` files ship in the band3 zip (`tools/content_import` → `<band3>/content_import/`),
  so the code always matches the band3 build that reads its output.
- band3 launches the child with `src/Video/child_process` (`RunProcess`: no shell, line-by-line
  output, cancel, plus an optional `below_normal_priority` flag for in-game runs), always
  `python -I`.

### band3 side (C++)

- **Imported songs (`live_content`)**: `src/Content/live_content.cpp` (`RunScan`) appends
  `ImportedSongFolders(user_data_root)` (`<user data>\imports\<game>\songs\` for each valid
  manifest) **after** `content_folders`. When songs are newly imported while the game is running,
  band3 calls `content::AddLivePackages` so they appear in Quickplay without restarting; in-game
  rebuild/removal of existing songs stages via `pending.json` and applies on restart.
- **Imports layer (`game:\`, Phase 5)**: introduce a single `GameImportLayers(user_data_root)`
  helper returning `<user data>\imports\<game>\game` in precedence order (rb2 → rb1 → gh3 → gh2,
  plus legacy `assets\imports` if present) and wire it into **all four** readers:
  `MountGameWrites` (`src/game_writes.cpp`), `launcher_cvars.cpp` / `imported_content::Scan`,
  `CharactersScreen::PortraitThread` (`src/Launcher/ui/characters_screen.cpp`), and
  `src/Net/http_server.cpp` (`ReadGameFile`). Layers never receive writes.
- **Shadowing check (Phase 5)**: if `<user data>\game\` or legacy `assets\imports` holds files
  an import also provides (an older hand-copied drop-in), the section says so and offers to move
  exactly those files to a backup folder.
- `src/Content/content_import.{h,cpp}` (model, testable without UI): manifest read/write,
  status per game, staleness, pending work, dependency rules, `ApplyPending` (called in
  `src/band3_app.h: OnPostSetup` beside `ApplyImportedSave` and on launcher startup),
  `ImportedSongFolders`, and `GameImportLayers`.
- `src/Launcher/ui/content_import_flow.{h,cpp}`: the rows, picker, confirm boxes and live
  progress overlay, on the `SaveImportFlow` pattern (host callbacks for boxes, notes, pickers,
  restart).
- Runtime fetch + verify + unpack: alongside the existing `src/Net` download code.

### Output, manifest, versioning

- **Staged when the game is running** *(my call)*: in game a layer is mounted and its files may
  be open, so an in-game Rebuild builds into `imports\<game>.new\` and an in-game Remove only
  marks the layer; the manifest (`imports\pending.json`) records the pending swap/removal and
  band3 applies it at the next start, before `MountGameWrites`. A failed apply leaves the old
  layer mounted and says so in the section. From the launcher (no game running) it applies at
  once.
- Build into `imports\<game>.new\`, then swap: rename the old layer to `<game>.old`, the new
  one into place, delete the old. A content-type-only rebuild copies the untouched types' files
  from the current layer (hash-checked against the manifest) so the swap stays whole.
- `imports\<game>\manifest.json`: schema version, game, copy path + fingerprint + tested flag,
  RB3 (+Deluxe) fingerprint, band3 build, runtime lock hash, per content type {enabled, recipe
  version, built time, items built/failed, file list with SHA-256 and size}.
- **Recipe versions** live in each game module; bump one whenever its output changes. Stale =
  enabled type with an older recipe version, or a changed RB3/Deluxe fingerprint for types that
  read it. The player decides when to rebuild; nothing runs on its own.
- **Determinism**: same copy + RB3 + recipe + runtime → byte-identical files (no timestamps,
  sorted listings, fixed zlib level, seeded anything random, stable worker merge order). A
  developer test builds twice and compares; the GH pipelines already rebuild byte-identically.

## Developer-only (not in the shipped package or the runtime)

ghcheck, the glTF validator (Node), glTFMilo comparison script, venue_tour / era_check /
contact_sheet / brightscan, render and A/B tools (tools/gh2/render.py, ghvenue,
native_view_replay options), surveys (charsurvey, clothes_survey, nontorso_survey, hostsurvey,
survey_media, classaudit, ...), listening tools (findsound, samplecmp, bankcmp, mogg2wav,
xmadecode), camshots/shotsfile, the EQ hook draft, live/ helpers. They may move into the repo
under `tools/` but not into `tools/content_import`.

## Testing

- Unit tests (C++, tests/): manifest parsing, staleness, dependency rules, layer order and the
  union listing, the progress-line parser, the shadowing check.
- Python tests with synthetic fixtures only (no game bytes in the repo): readers (GoD/XDVDFS/ARK
  built in the test), runner protocol, determinism of writer modules on synthetic inputs.
- Real-copy tests skipped by default (like the disc mogg test's `--no-skip`): full import of the
  developer's RB1/RB2 (and later GH2/GH3) and a byte comparison with the verified drop-in.
- In-game checks via band3ctl (minimized, muted, own port, after the user approves launches):
  the layers load (the log's "Imported venues: 41 from Rock Band 1, 56 from Rock Band 2",
  "Classic clothes: … items added"), a venue tour sample, characters listed, Remove leaves the
  game as before.
- Matrix for RB1/RB2 before they ship: RB1 alone, RB2 alone, both (compared with the drop-in);
  each on Deluxe and on plain RB3 (vanilla TU5 data). Checked in game: venues load and play
  (sample of each class + theaters), signs, sounds, movies, clothes in the shops, classic
  characters selectable and playing. RB1-alone and plain-RB3 have no drop-in to compare with,
  so they're judged in game and against the two-copy build's unaffected files.

## Order of work

1. **Phase 1 — Sources, Copy Identification & Song Builder (Python):** `tools/content_import/`
   (`GodStream` root/`.data`, `IsoStream`, `DirSource`, `ArkSource` v3/v5, `Copy.identify`,
   RB1/RB2 `songs` type with `song_id`+`shortname` skip, `runner.py` with `@@IMPORT` JSON
   progress, thin wrappers for `tools/rb12/import_rb*_songs.py`, synthetic tests + real-copy test).
2. **Phase 2 — C++ Import Model, `live_content` & Staged Apply:** `src/Content/content_import.{h,cpp}`,
   `ApplyPending` in `OnPostSetup` and launcher startup, `ImportedSongFolders` in
   `live_content.cpp`, C++ unit tests.
3. **Phase 3 — Pinned Python Runtime (Stdlib-Only) & Runner Bridge (C++):** bare CPython 3.11
   lockfile, fetch/verify/unpack, `below_normal_priority` in `RunProcess`, child runner + log.
4. **Phase 4 — Content Import Settings UI (Songs Shippable Milestone):** `Category::kImport`,
   `ContentImportFlow`, copy picker, runtime consent box, live progress/cancel, in-game
   `AddLivePackages` hot-add + staged rebuild/remove, end-to-end RB1/RB2 song verification.
5. **Phase 5 — RB1 & RB2 Game Assets:** `GameImportLayers` wired into `MountGameWrites` +
   `launcher_cvars`/`CharactersScreen`/`http_server`, shadowing check, lockfile bump (`+numpy`,
   replacing `cKDTree` in `patchbake.py`), RB3/Deluxe ARK v6 reader, `movies` / `sounds` /
   `venues` / `clothes` / `characters` without `listings/`, full 6-cell test matrix
   ({RB1 alone, RB2 alone, both} × {Deluxe, plain RB3}) + byte comparison with drop-in,
   `docs/settings.md` updates.
6. **Phase 6 — GH2 / GH3 (and GH:A) Characters:** pure-Python RB3 character milo writer verified
   against `glTFMilo`, lockfile bump (`+Pillow, pygltflib, embreex`), enable GH rows.

## Left to the builder

Exact row labels and help text (in band3's settings voice), the progress box layout, how deep
the picked-folder search goes, the worker count, where in band3 the runtime download code sits,
how GH3's fingerprint set is chosen, and the module boundaries inside `tools/content_import`.

## Later: GH2 / GH3 songs (v2, not in this design)

- RB1/RB2 disc songs are now Phase 1–4 above.
- GH2: Harmonix MIDI charts + multitrack audio; guitar/bass(rhythm) only, no drums/vocals, no
  venue track. Likely feasible, unchecked.
- GH3: `.qb` charts in paks + XMA in FSB: needs a chart converter written from CC0 docs, XMA
  decode, Ogg Vorbis encode (libvorbis, BSD). The biggest of the two.

# Rock Band 1/2 importer tools

These scripts turn your own Rock Band 1 and Rock Band 2 (Xbox 360) files into add-ons
that band3 loads from a `game` folder: venues, crowd audio, classic in-game sounds,
clothes, the 103 stock characters and their portraits. The repository holds code only.
Nothing taken from the games is committed here, and the output is never to be shared.

band3's side of each feature lives in `src/` (theater venues, venue_era, classic
clothes, classic characters, band-name labels, classic sounds). Every script's own
docstring gives its usage.

## Disc songs

Run the script for your Xbox 360 game. The source can be its Games on Demand
`.data` directory or an extracted ARK root containing `songs/gen/songs.dtb`
and the song files. The destination is a folder under band3's
[`content_folders`](../../docs/settings.md#dlc-and-custom-songs).

```text
python tools/rb12/import_rb1_songs.py "<RB1 .data directory>" --list
python tools/rb12/import_rb1_songs.py "<RB1 .data directory>" "songs/rb1-imports" --song maps
python tools/rb12/import_rb2_songs.py "<RB2 .data directory>" "songs/rb2-imports" --song hellothere
```

Repeat `--song` to pick several songs or omit it to import all songs with MIDI
and audio in the source. Each song gets its own STFS package, and reruns skip
existing output files. Start band3 with the destination in its song folders and
look for the imports in Quickplay.

The scripts copy the original song assets, including the MIDI venue cues, audio,
and vocal animation files. They generate `songs.dta` from the disc catalog. For
RB2, the importer can derive missing durations from the MIDI and assign stable
IDs to songs without a numeric ID on disc. If you already have
an export package and want its catalog metadata and IDs for matching songs, pass
`--reference "<package>"`. A matching reference entry supplies metadata when
its audio and chart paths agree with the disc. The disc supplies the chart,
audio, and other assets. Choose the reference before importing if you want
scores to use the export's song ID.

## Folders

- **Extract root:** the files pulled from each game's archive into `x_rb1`, `x_rb2` and
  `x_rb3` (same paths as inside the ARK). Most tools take it as their first argument.
- **Listings dir:** text listings of each archive (`rb1_ark.txt`, `rb2_ark.txt`,
  `rb3_ark.txt`, `dx_ark.txt` for Deluxe's patch archive), made with `arklist.py list`.
- **Game dir:** where the output goes. Its contents go into band3's user-data `game`
  folder or into `assets\imports` next to band3.exe.
- **Work folder:** the probe and test scripts expect `out/rb12_probe` (set `RB12_PROBE`
  to change it) and the extract root in `RB12_EXTRACT`.

## Build order

1. **Extract.** `godfs.py` / `godark.py` read a Games on Demand copy. `arkhdr.py` and
   `arklist.py` decrypt and list or extract the archive.
2. **Venues.** `buildall.py <extract root> <game dir>` grafts every RB1/RB2 small club,
   big club and arena onto an RB3 host venue. `theaters.py` does the theaters on host
   `arena_01`. Both call `graft.py`, which:
   - drops the classes RB3 can't load (`labelpass.py`, `dropobjs.py`);
   - copies in missing materials (`lightmats.py`) and band-name label fonts
     (`labelfix.py`);
   - switches off the host camera shots listed in `shotfix.py`.

   Then run `labelfonts.py` for the label fonts and `crowd.py` for the old crowd audio.
3. **Sounds.** `sfxgraft.py` builds the classic in-game sound bank
   (`sfx/classic/gen/ingame_bank.milo_xbox`).
4. **Clothes.** `clothes.py <extract root> <listings dir> build <game dir> --garments`
   builds the tops (exact, full-print, baked patches) plus the new models from
   `garment.py`, and writes `char/main/classic/clothes.txt`.
5. **Characters.** `classic_chars.py <listings dir> <extract root> <game dir> --clothes
   <clothes.txt>` turns RB2's prefab recipes into BandCharDesc saves.
   `classic_portraits.py take` then `convert` makes their portraits with the game
   running.

## Checking in game

All of these drive band3 through `tools/band3ctl.py`, minimized and muted:

- `venue_tour.py` plays a song per venue and takes screenshots.
- `contact_sheet.py` and `brightscan.py` review those screenshots.
- `era_check.py` checks venue_era.
- `camfix/` is the forced-shot camera kit that produced `shotfix.py`'s lists.
  `camsession.py` forces shots through `$banddirector`. Querying `$venue current_shot`
  crashes the game.
  - `camfix/cc/` holds the batch runner used for the clubs and arenas: `plan.py` (shot lists),
    `ccrun.py` (two games in parallel, waits out remote-desktop disconnects), `ccana.py` and
    `review.py` (compare against the RB3 host at the same song moment), `build7.py`,
    `ccverify.py` (a full song per changed venue). It writes its working files (status,
    scores, JPEGs) next to itself, so run it from a copy under `out/rb12_probe/camfix/cc`.
- `live/` holds older one-off live-script probes: band-name labels and the RB2
  camera-shot experiments.

## Format notes

- `miloedit.py` keeps the original compressed blocks. Retail RB3 asserts that no read
  crosses a block.
- `outfitmilo.py`, `camshots.py` and `chardesc.py` document the object layouts they
  read.
- `imported_venue_eq.cpp.txt` is the unfinished band3 hook for the old sets' EQ
  displays. Old CharServoBone rigs give no bones, so it crashes.

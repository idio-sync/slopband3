# Clone Hero and YARG songs: design

Date: 2026-11-27. Status: approved design; the choices made with the user are under
Decisions at the end.

## Intent

Let a player put songs made for Clone Hero and YARG in the folders `content_folders` already
names, beside their DLC and Rock Band customs, and play them in band3 with nothing else to do.
Those songs are a folder (or one `.sng` file) of loose files in another layout than Rock Band 3
reads, so band3 converts each one, once, on the player's machine, into a single-song package of
the kind it already serves, and the game takes it in as it takes in a downloaded custom.

Today none of them load: the content scan (`src/Content/package_scan.h`) only reads Xbox 360
`CON`/`LIVE`/`PIRS` packages, and the web page's RhythmVerse tab (`src/Net/rhythmverse.h`) only
searches Rock Band 3 Xbox uploads (`/api/rb3xbox/...`). Open and tap notes, which these charts
use and Rock Band 3 doesn't have, are already played by band3 (`open_and_tap_notes`,
`src/Hooks/open_tap_notes.cpp`) once a chart's MIDI reaches the game with them in it.

## Goals

- A Clone Hero or YARG song in a content folder shows up in the Music Library, with no tool
  for the player to run. A folder holding `song.ini` and `notes.mid` or `notes.chart`, or a
  `.sng` file, is a song.
- Guitar, bass, drums (4-lane and pro), 5-lane keys, vocals and harmonies play as they do in
  those games, as far as Rock Band 3 can: their own difficulties, their own HOPOs, solos,
  Star Power as Overdrive, and the audio muting a part when its player misses.
- Open and tap notes kept, in the forms `open_tap_model.h` reads (`[ENHANCED_OPENS]` with notes
  95/83/71, Phase Shift's sysex, note 104).
- Each song converted once: a song already converted is used as it is until its files change.
  Scores, history and leaderboards keep to it, through a `song_id` that doesn't change.
- A song that can't be converted is left out with a reason the player can read (the log, and
  Content Import's list), never a crash or a half-built package in the game.
- Later, in its own slice: the RhythmVerse tab finds and downloads Clone Hero and YARG uploads
  too, into the same pipeline.

## Non-goals (v1)

- Guitar Hero Live's 6-fret tracks, 5-lane drums beyond mapping their fifth lane, Pro Guitar,
  and Pro Keys (Clone Hero charts don't have them).
- `PART RHYTHM` and `PART GUITAR COOP`: Rock Band 3 has no part for them.
- Song videos (`video.mp4`, `video.webm`); band3's music video feature already finds videos.
- Lip sync from vocals: the song milo is a default one (open mouth on sung notes is a later
  improvement).
- Writing songs back out in Clone Hero's format.
- Archives other than zip (`.rar`, `.7z`) in v1; see the RhythmVerse slice.

## Anti-goals (a failure even if it works)

- A Rock Band song playing differently. Nothing here touches a package that isn't one band3
  built from a Clone Hero song.
- Changing, moving or deleting anything in the player's content folders: the source songs stay
  as they are, and band3's packages go in the user data folder.
- Copying code from Onyx (GPL-3) or YARG.Core (LGPL-3): band3 is GPL-2.0-or-later. Formats are
  written from our own notes, the files themselves, and public docs whose licences allow it.
- A download nobody asked for: the converter's runtime comes as Content Import's does, after
  the player says yes.

## Constraints

- **MIDI as Rock Band 3 reads it.** `MidiReader` refuses a file that isn't format 1 at 480 ticks
  per quarter (rb3-xenon `MidiReader.cpp`); Clone Hero's are often 192 or 480, and `.chart` files
  are usually 192. The game also wants a `BEAT` track and `EVENTS` with `[music_start]` and
  `[end]`, and warns per difficulty without drum mix events.
- **Audio as one mogg.** The game plays one multichannel Ogg Vorbis stream behind a mogg header
  (version 10, unencrypted, with a seek table). Clone Hero songs have a file per part (`song`,
  `guitar`, `bass`, `rhythm`, `keys`, `vocals`, `vocals_1`, `vocals_2`, `drums` or `drums_1` to
  `drums_4`, `crowd`), in `.ogg`, `.opus`, `.mp3` or `.wav`. They're decoded, put in Rock Band 3's
  channel layout and encoded again: there's no copying Vorbis packets into one stream. band3 ships
  no Vorbis encoder today (its FFmpeg build has decoders only, and `src/ThirdParty/libvorbis` is
  the licence its decoder work came with).
- **Song ids.** Rock Band 3 keys a song's scores, unlocks and leaderboards by its numeric
  `song_id`, so it must not change between conversions or collide with the player's other songs.
- **Windows and Linux** both ship. Content Import's Python runtime (`runtime_lock.json`: Python
  3.11 with pinned NumPy and Pillow wheels) exists for both.

## Approaches

**Where conversion happens.**

1. *Content Import's Python pipeline (chosen).* It already writes single-song STFS packages
   (`tools/content_import/stfs.py`, used by the Rock Band 1/2 disc songs), Xbox DXT textures
   (`gh/milo_writer.py`'s NumPy compressors), milos (`gh/milo_writer.py`), DTA text and MIDI
   timing (`games/songs.py`), and has runtime management, progress, cancel, per-item errors,
   versioned rebuilds and a manifest. A Clone Hero song becomes one more kind of import, whose
   "copy" is a song folder rather than a disc. Cost: the player accepts the runtime download
   once, and the audio needs an encoder in that runtime (below).
2. *Native C++ in band3.* MIDI and `song.ini` are easy natively; it would need an STFS writer, a
   DXT encoder (stb_dxt) and libvorbis built into band3, and its own progress and error UI.
   Faster to start and no runtime, but most of it duplicates what approach 1 has.
3. *Serving the folder as a virtual package*, converting files on demand when the game opens
   them. The game streams the mogg and reads the MIDI and DTA at its own times, so a lazy
   conversion would stall loading; it still needs every converter above.

**The audio encoder (approach 1).**

- *`soundfile` (libsndfile) wheels (decided, subject to the spike):* one pinned dependency that
  decodes Ogg Vorbis, Opus, MP3, WAV and FLAC, and encodes Ogg Vorbis. libsndfile is
  LGPL-2.1, downloaded into the runtime, not in the repository. To confirm in a spike: that it
  writes a single Vorbis stream with Rock Band's channel counts (up to 16), and its speed.
- *A small native helper* built with band3 (libvorbis encode, FFmpeg decode), which the Python
  pipeline runs: no new wheel, but a new binary and libvorbis in band3's build. The fallback if
  the spike finds `soundfile` can't write Rock Band 3's channel counts, or is too slow.

## What the player sees

- Songs appear in the Music Library after the conversion, which runs in the background after
  the content scan finds new or changed songs; the game takes each package in as it does a
  downloaded song (`AddLivePackages`), at the Music Library's next refresh.
- **Settings > Content Import** gets a **Clone Hero and YARG songs** entry: how many were found,
  converted, and left out (each with its reason), with Rebuild all and Pause (for a library of
  thousands dropped in at once; paused, found songs wait, and the entry says how many).
- The first time a Clone Hero song is found and the runtime isn't there, band3 asks once (as
  Content Import does) before downloading it. Saying no leaves the songs out, says so on that
  entry, and asks again only from there.
- **Settings > Gameplay > Clone Hero and YARG charts** already has *Open and tap notes*; it
  stays a separate choice, as it changes how the notes play.
- A Clone Hero song that is the same song as one the player has (same name and artist, or a
  conversion of an official song) is converted and listed by the web page's Duplicates as any
  other copy, where the player can set either aside. Neither is left out on its own.

## How it's built

### Finding songs (C++)

- The content scan also notes, per content folder, the folders that hold `song.ini` and
  `notes.mid` or `notes.chart`, and the `.sng` files, with their size and time. Folders in a
  package's place (`.part`, `.setaside`...) are skipped as packages are.
- It hands that list to the converter; songs whose size and time match the manifest's are not
  converted again. Their packages are already in `<user data>/imports/clonehero/songs/`, which
  the scan reads like the Rock Band 1/2 imports.

### Converting one song (Python, `tools/content_import/games/clonehero.py`)

1. **Read.** `song.ini` (`[song]` or `[Song]`; keys case-insensitive), or a `.sng` file's
   metadata and files. The `.sng` layout to be written from its public specification once its
   licence is confirmed.
2. **Chart.** `notes.mid` as it is, or `notes.chart` converted to MIDI:
   - `[SyncTrack]` tempos (`B`, milli-BPM) and time signatures (`TS`), `[Events]` sections and
     lyrics.
   - Each `[<Difficulty><Instrument>]` track's notes. Guitar and bass frets 0-4 become the
     difficulty's gem pitches, and open (`N 7`) becomes 95/83/71 with `[ENHANCED_OPENS]`. Forced
     (`N 5`) becomes the difficulty's force HOPO or force strum marker, worked out against Rock
     Band's own HOPO rule. Tap (`N 6`) becomes note 104.
   - Drums: kick, pads, `N 32` double kick (95), and cymbal flags (`N 66`-`68`) as tom markers
     (110-112).
   - Star Power (`S 2`) becomes 116, and solos become 103.
3. **Fix the MIDI for Rock Band 3.**
   - Rescale to 480 ticks per quarter, and make the file format 1.
   - Add `BEAT` from the time signatures (12 on each bar's first beat, 13 on the others).
   - Add `EVENTS` with `[music_start]`, `[end]`, and Clone Hero's `[section ...]` as Rock Band's
     practice sections.
   - Add `[mix <difficulty> drums0]` to `PART DRUMS`.
   - With `multiplier_note = 103`, move 103 to 116.
   - With `five_lane_drums`, fold the fifth lane into its neighbour.
   - Drop tracks Rock Band 3 can't use.
   - Keep everything open and tap notes need, sysex included.
4. **DTA.** Fill a `songs.dta` entry from `song.ini`:
   - `name`, `artist`, `album_name`, `year_released`, `genre`, `album_track_number`.
   - Ranks from `diff_*` through a table per instrument.
   - `preview` from `preview_start_time`, and `song_length` from the chart.
   - `hopo_threshold` from `hopo_frequency` or `eighthnote_hopo`, rescaled to 480.
   - The `song` block's `tracks`, `pans`, `vols` and `cores`, and `crowd_channels`, from the
     channel layout below.
   - `vocal_parts`, `drum_bank`, `game_origin` `clonehero`, and `encoding utf8`.

   The shortname is `ch_` plus 12 hex digits of the song's hash, and the `song_id` a number
   folded from the same hash into 2,100,000,000-2,147,483,647, the top of the positive range.
   The hash is of the chart and the metadata, so a rebuild gives the same id. Before a package
   is written its id is checked against the player's library (the inventory's ids). Should it
   meet another song's, or another converted song's, the later one is left out with a reason,
   and never takes over the other's scores.
5. **Audio.** Decode every stem and resample to 44.1 kHz. Lay the channels out as Rock Band does:
   - drums (one stereo pair, `drums_1`-`_4` mixed into it, with `[mix <d> drums0]`), then bass, guitar (with
     `rhythm` mixed in when there's no bass track to give it to), vocals, keys, the rest (`song`),
     and crowd.
   - pad every stem to the longest, apply `delay`, and encode to one Ogg Vorbis stream.
   - write the mogg header (version 10, data offset, a seek table of page offsets and sample
     positions).
6. **Art.** `album.png` or `.jpg` to a 256×256 DXT1 `_keep.png_xbox`.
7. **Milo.** A default song milo, with an empty lip sync.
8. **Package.** One STFS package (`stfs.write_package`), named after the shortname, in
   `<user data>/imports/clonehero/songs/`, recorded in the manifest with the source's size,
   time and hash and the recipe version.

### Taking songs in (C++)

The converter reports each package as it finishes; band3 adds it with `AddLivePackages`, so
nothing needs a restart. A failed or cancelled conversion leaves no package (written as
`.part`, renamed when complete).

### RhythmVerse (a later slice)

- Search RhythmVerse's Clone Hero/YARG uploads beside the Rock Band 3 ones (its API for them to
  be found from its own pages, as for Rock Band 3's).
- Download into a content folder, then convert as above. Downloads are often zip, rar or 7z,
  on hosts `file_hosts.h` may not handle. Archives are read with libarchive (BSD), added to
  band3's build for this slice: zip (zip64 included), rar (RAR5 too) and 7z, rather than
  stretching `src/Net/zip_reader.h`, which reads only what band3's own packages use.

## Testing

- **Python unit tests** (`tools/content_import/tests/test_clonehero.py`), on files built in the
  tests:
  - `.chart` to MIDI per instrument, including opens, taps and forced notes.
  - The 480-tick rescale keeping times.
  - BEAT and EVENTS generation.
  - `song.ini` to DTA, including ranks, HOPO threshold and preview.
  - The id hash's stability.
  - The mogg header and seek table.
  - The channel layout for each combination of stems.
- **C++ unit tests** for the scan's song-folder detection and the manifest's up-to-date check.
- **Round trip:** every converted MIDI goes through `open_tap_model.h`'s `Scan` (opens and taps
  kept), and through a checker that applies `MidiReader`'s rules.
- **In game** (needs the game, not CI), on a handful of real songs: one `.chart`, one
  `notes.mid` at 192 ticks, one with opens, one with taps, one with pro drums, one with
  harmonies, one with only `song.ogg`, one `.sng`. Each loads, plays every part, mutes on a miss,
  seeks in practice, and keeps its score after a rebuild.

## Order of work

1. **Spike:** encode one song's stems to a mogg with the chosen encoder, by hand, and play it in
   the game, together with a hand-fixed MIDI and DTA. This settles the encoder, the channel
   layout, the default milo, and whether a missing `VENUE` track is a problem.
2. MIDI fixing for `notes.mid`, and `song.ini` to DTA, with tests.
3. Audio, art, milo and packaging; the Content Import entry; the scan hook and `AddLivePackages`.
   First playable release: `notes.mid` folders.
4. `notes.chart`.
5. `.sng`.
6. RhythmVerse: search, then downloads and archives (libarchive).

## Decisions

Made with the user on 2026-11-27:

1. **Encoder:** the `soundfile` (libsndfile) wheel in Content Import's runtime, which decodes
   every format these songs use and encodes Ogg Vorbis, with no change to band3's build. The
   spike checks one stream of up to 16 channels and its speed; if it fails, a native helper
   (libvorbis and band3's FFmpeg) takes its place.
2. **Automatic:** songs are converted as soon as the scan finds them, once the player has said
   yes to the runtime download, so a song dropped in a content folder simply appears. The
   Content Import entry can pause it and rebuild everything.
3. **Drums audio:** one stereo pair, `drums_1`-`_4` mixed into it. Rock Band 3's split drum mixes
   mostly change the sound around fills, and a miss mutes the whole kit either way; separate
   channels can come later without changing anything else.
4. **Song ids:** a hash folded into 2,100,000,000-2,147,483,647 (about 47 million ids), stable
   across rebuilds, checked against the player's library before a package is written; a song
   whose id is taken is left out with a reason.
5. **RhythmVerse archives:** libarchive from the start of that slice, for zip, rar and 7z, since
   zip alone would leave many uploads unopenable.
6. **Duplicates:** a Clone Hero copy of a song the player has is converted and listed by the
   Duplicates view, where either copy can be set aside; nothing is left out silently.

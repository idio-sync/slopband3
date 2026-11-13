# Several players on one part: design

Date: 2026-11-13. Status: decisions agreed the same day ([Decisions](#decisions)); steps 1
to 6 built ([Progress](#progress)).

## Goal

Let any mix of instruments play a song together in local play: two guitarists, two
drummers, guitar and pro guitar on the same part, and so on, up to the four players RB3
already allows. Rock Band 3 gives each part to one player only: once someone has Guitar,
the part leaves everyone else's list.

| | What a player gets |
|---|---|
| A | Two or more players pick the same part in the lobby, each at their own difficulty |
| B | Each hits their own notes, builds their own streak and overdrive, and gets their own results |
| C | Band score and stars that stay fair, and saves, career and leaderboards that a doubled band can't game |

Out of scope: online play (refused while a doubled part is in the band, below), vocals
(three mics with harmonies already cover it), drop-in mid-song to a doubled part, and more
than four players.

## Background

### What RB3Enhanced does

RB3E's own work is unmerged: four commits on the `instrument-duplication-new` branch
(ihatecompvir, 2025-10-24 to 10-30) and [issue #11](https://github.com/RBEnhanced/RB3Enhanced/issues/11).
It builds for the Wii only: its addresses are in `ports_wii.h` and its struct offsets are
the Wii's (vectors are 8 bytes there, 12 on the 360; SongData's gem DBs are at +0x84 on
the Wii, +0xB0 here). It does:

| RB3E change | Wii build | Here (TU5 360) |
|---|---|---|
| Any controller in any overshell slot | `OvershellSlot::IsValidControllerType` returns true | 0x825DA2E0 |
| A part someone has stays selectable | `OvershellPartSelectProvider::IsActive` returns true ("has side effects") | 0x826684C0 |
| Skip waiting for the band's parts | `ShowChoosePartWait`'s state 11 made 12 | `li r4,11` at 0x825D8A1C |
| A second player of a part shares its track | the occupied check in `ProcessConfig` removed | `PlayerTrackConfigList::TrackNumOfExactType` 0x8276F960 |
| One strikeline (smasher plate) for both | `GetFreeSmasherPlate`'s `bne` removed | 0x82356290 |
| Each player gets a copy of the note chart | hook on `GemPlayer::PostLoad`, `GameGemDB::Duplicate` | see the spike |
| Overdrive for duplicates | patch at Wii 0x8016fca0, commented out as "buggy" | |

It doesn't touch difficulty, audio, overdrive phrases, scoring, saves or online. Its copy
map is never created (no `ptr_map_create`), so every copy is made again and leaked.

### What the spike showed

The spike ports RB3E's approach to the 360 behind a `duplicate_parts` cvar, with one
change: the copy of the note chart is made in `NewTrackWatcherImpl` (mid-function hook at
0x8279DA98), where the game first hands a player's note tracker its list.
`TrackWatcherImpl::RecalcGemList`, where RB3E's copy lives, never ran on song start or
restart. Harness runs with two virtual guitars on Guitar/Expert, autoplay, 20th Century
Boy:

| Run | Player 1 | Player 2 |
|---|---|---|
| Lobby and track sharing only | 4x, 100% | no streak: player 1's hits took every note |
| With the per-player copy | 4x, 100% | 4x, 100%; results screen fine; Restart fine |

Sharing one track number between players then breaks everything else the game keeps per
track. Read from the decomp and checked against the 360 code:

| Kept per track | Effect with two players on one track |
|---|---|
| Difficulty (`SongData` +0x50, `PlayerTrackConfigList::mTrackDiffs`) | the last player's pick wins for both; SongDB, audio and the gem display index by gem number, so different difficulties read the wrong gems |
| Part audio (`MasterAudio` `TrackData`, by audio track) | either player's miss mutes the stem; whammy and Ignore follow whichever player set the track last; one player failing mutes it for the other |
| Overdrive and unison phrases (`CommonPhraseCapturer`, `1 << track` masks) | one player's miss fails the phrase for both; `OneTrackCompletedPhrase` gives the overdrive to `Game::GetPlayerFromTrack`, the first player; unison bonuses reach only the first |
| Star thresholds (`MultiplayerAnalyzer` through `TrackPlayer(track)`) | the second player adds no base points: band stars come out too high (the spike's run saved an inflated band high score) |
| Gem display (`GemManager::SetupGems` via `SongDB::GetGems(track)`) | built from the track's list: fine only at the same difficulty |

The direct `SongData::GetGemList` reads in `BeatMatcher::Swing`, `FretButtonDown`/`Up`,
`NonStrumSwing` and `RGFretButtonDown` only check that the list isn't empty, so they're
harmless.

## Design

### Approach: a cloned track per extra player

Instead of sharing a track number, give each extra player a track of their own: a clone of
the part's track, appended to the song after it loads. Everything the game keeps per track
is then per player by the game's own code, including difficulty, phrases, star thresholds
and the gem display. This replaces the spike's per-player chart copies and their leak.

**Where:** the start of `SongData::PostLoad` (0x82777748), a whole-function override. By
then every MIDI file is parsed (upgrades included), and PostLoad's first call,
`FixUpTrackConfig`, is what builds `PlayerTrackConfigList`'s tracks and gives each player
one. Nothing has been sized per track yet. The player configs arrive in r4.

For each config other than none or vocals, mirror `TrackNumOfType` (first unoccupied track
of the type, 22-fret pro falling back to 17-fret) on a local copy of the types. When none
is left, clone the track it would have taken:

1. Call the game's `SongData::AddTrack` (0x827778C8) with the original's name, audio
   track number, audio type, track type and independent-slots flag. It appends to every
   per-track list and makes the clone's empty objects.
2. Deep copy what a song writes to: each difficulty's `GameGemList::CopyFrom`
   (0x8278E168), and for drums each difficulty's drum mixes
   (`TickedInfoCollection<String>::CopyFrom`, 0x82774A40).
3. Share by pointer what's read-only after load: fills, drum maps, rolls, trills, pro
   guitar rolls and trills, and the phrase DB. The clone's own empty objects are kept aside.
4. Call `__imp__SongData__PostLoad`. It now sees one more track of the type, and
   `FixUpTrackConfig`, the difficulty setup, the backup tracks (drums and keys),
   `SongDB`, `BeatMaster`, `PhraseAnalyzer` and `MultiplayerAnalyzer` all take the clone in
   as a track of its own.

**Teardown:** `SongData::~SongData` (0x82777DA0) deletes every track's objects. An override
puts the clone's own empty objects back in the shared slots first, so each object is
freed once.

**The clone keeps the original's audio track number**, so it plays the same stem
(`MasterAudio` maps tracks to stems through `TrackInfo::mAudioTrackNum`; nothing there is
sized by track count). Audio is the one thing still shared; see below.

**Limit:** overdrive phrases record their tracks in a 16-bit mask
(`PhraseAnalyzer::PhraseData` stores it with `sth`), so a clone's index must be 15 or less.
A full RB3 song has about 13 real tracks, leaving room for the three clones four players
can need, but Deluxe or a custom song may have more. When a clone would pass 15, don't
clone: the player shares the part's track as in the spike (`TrackNumOfExactType` returns
the taken track, and `NewTrackWatcherImpl` hands that player a copy of the note chart), and
the log says so. The notes play right; that player's overdrive, stars and audio follow the
part's first player. The lobby can't know a song's track count before it loads, so refusing
would only come as a failed load after everyone picked parts. While building step 2, log
the track counts across a library with Deluxe and custom songs: if no song gets near 16,
drop the fallback.

### Lobby

| Change | How | Instead of the spike's |
|---|---|---|
| A part someone has stays selectable | in `OvershellPartSelectProvider::IsActive`, make `RepresentSamePart` (0x8268FA80) answer false for its loop over the other slots only | forcing `IsActive` true, which also drops the campaign's required part and the pro/regular drums rule |
| No wait for the band's parts | `ShowChoosePartWait`'s `li r4,11` made 12 (mid-function hook, as in the spike) | same |
| Any controller in any slot | `OvershellSlot::IsValidControllerType` true while the setting is on | same; check what it lets through (below) |

`RepresentSamePart` is also called from `OvershellPanel::ResolvePartWaitStates` and from
`IsActive`'s own campaign check, so the override is scoped to the one call, by a flag set
around it or a mid-function hook on that call.

The doubling is allowed only where saves and the band's goals can't be gamed:

| Allowed | Refused (the part greys out as it does today) |
|---|---|
| Quickplay songs and setlists (`qp_coop`) | campaign and career goals, tour (Road Challenges), battles (`MetaPerformer::HasBattle`), trainers, practice, pro lessons |
| | any session with remote players (`SessionMgr::HasRemoteUsers` 0x82586F40), and Liveless |

Online is refused because every machine builds its own tracks: a peer without the setting
(a console with RB3E, or band3 with it off) fails the song's load at "Couldn't create
track of type".

### Audio

The clone shares the stem's `MasterAudio::TrackData`. Each player's `BeatMatcher` adds
`MasterAudio` as a sink and calls `MasterAudio::SetTrack`, so both players' hits and
misses mute and unmute the same stem, and the last `SetTrack` owns its whammy and Ignore.

**The stem mutes only while nobody on the part is hitting.** One guitarist playing means
there's guitar, as in a real band; a beginner on Easy beside a strong player doesn't cut
the part out.

- In `BeatMatcher::SetTrack` (0x82791540), each player on a doubled part adds a small sink
  of its own in place of `MasterAudio`. The sinks of one stem share a record of which
  players are succeeding; a Hit or a SeeGem while succeeding passes to `MasterAudio` (unmute)
  at once, and a Miss or Pass passes only when no other player on the stem is succeeding.
- Only the part's first player calls `MasterAudio::SetTrack`, so whammy pitch-bend and
  Ignore follow them: a stem has one pitch.
- `BeatMatcher::Enable(false)` (0x82791700) and `BeatMatcher::Leave` (0x827904D8) don't mute
  or reset a stem another player is still on.
- GuitarFx/KeysFx in `GemPlayer::PostLoad` (0x826C39F8) set the stem's effect send from
  whichever player runs last; the first player's wins.

If the sinks turn out messy, a first commit can have the part's first player drive the
stem alone (the others add no sink), with the sinks following.

### Overdrive, unison, solos

With a track each, `CommonPhraseCapturer`'s per-track masks, `GetPlayerFromTrack` and
`SongDB`'s phrase state are per player without changes. Clone and original share phrase
IDs (the phrase DB is shared), and the phrase's track mask then has two tracks of one
instrument.

Wanted: **a unison counts every player on the phrase, duplicates included**, as RB counts
every player who has it, and each who hits it gets the bonus. A part's own overdrive phrase
stays per player: two guitarists on a guitar-only phrase isn't a unison. Both look to be
what cloning gives (two tracks of one instrument group don't make `IsUnisonPhrase` true,
and a real unison's mask has the clone's bit), but `OneTrackCompletedPhrase` isn't
decompiled, so the overdrive check in the test plan settles it. Stock songs already have
two tracks of one group on a phrase where guitar and pro guitar phrases line up.

### Scoring and stars

`MultiplayerAnalyzer` builds each player's base points from their track
(`PlayerTrackConfigList::TrackPlayer`), so with clones every player counts toward the star
thresholds. `Scoring::ComputeStarThresholds` picks a multiplier from
`new_num_instruments_multiplier` by the number of tracks played, which now counts the
clone as another instrument: the same as a band of that size, which is what we want.
`Scoring::GetPlayerScoreInfo` returns the first entry of a track type, so a doubled part's
solo stars use one player's thresholds; with each at their own difficulty that's wrong for
the second player. Fix in the same pass: look up by player, not type.

### Saves

**A doubled song saves nothing to the profile or online.** Band scores and stars are
compared across profiles and leaderboards, and a band with an extra guitarist isn't
comparable to one without. Nothing is lost to the players: band3's score history keeps
every run. Letting per-part scores through later is easy; cleaning doubled band records
out of profiles isn't.

A **doubled** flag is set when the song loads (any part played by more than one player) and
cleared at the next. While it's set:

| Write | Hook |
|---|---|
| Song scores, band and per part, and leaderboard uploads (`RecordScore`, `RecordPerformance`) | `MetaPerformer::CanUpdateScoreLeaderboards` (0x8257B720) returns false |
| Accomplishments and career goals, `acc_multiplayersession` | skip `AccomplishmentManager::HandlePreSongCompleted` (0x8255ACB0), `HandleSongCompleted` (0x8255F018), `HandleSetlistCompleted` (0x8255BAA0) |
| Performance data | skip `BandProfile::UpdatePerformanceData` (0x8258A450) |
| Tour stars | refused in the lobby |
| Play count | left alone |

`MetaPerformer::CompleteSong` stays as it is: tour asserts on its gig data, and band3's
score history reads it.

band3's **score history** ([src/Hooks/score_history.cpp](../../../src/Hooks/score_history.cpp))
records each player's run as now, with a `doubled` mark, and leaves doubled runs out of the
best-per-part counts. Discord, Home Assistant, RB3E events and the web pages already read
the band per slot and show "Guitar (Expert) · Guitar (Hard)" as is.

### The track display

The HUD's track slots are per player, and each `GemTrack` reads its own track number, so a
clone draws as a track of its own. The smasher plate pool (`GemTrackResourceManager`) has
one plate per instrument: sharing it (the spike) gives both tracks the same frets and
flames objects. First version shares it and checks how it looks; if both tracks' frets
light together, clone the plate as RB3E's disabled `GetFreeSmasherPlateHook` does
(`RndDir::NewObject` and a copy).

### The setting

`duplicate_parts`, a bool, off by default, under Settings > Game ("Let players share a
part"), in the launcher and [settings-reference.md](../../settings-reference.md). Off,
every hook above passes straight through to the game's own code. It applies at the next
lobby; a song already loaded keeps what it has.

## Build order and commits

1. **Setting, lobby and gating.** The scoped `IsActive` override, `ShowChoosePartWait`,
   `IsValidControllerType`, `RefreshJoinableUsers`' two-guitar limit (any number of guitars
   join), the mode, battle and online checks, and the spike's shared track with a copy of the
   notes per player, so a doubled song plays. Commit with `duplicate_parts_guitar.b3t`; the
   setting is marked experimental until steps 2-4.
2. **Track cloning.** `SongData::PostLoad` and `~SongData` overrides; the spike's
   `TrackNumOfExactType` share and watcher copy stay only as the past-16-tracks fallback.
   Commit with `duplicate_parts_difficulty.b3t`.
3. **Audio.** The per-player sinks: the stem mutes only while nobody on it hits.
4. **Saves.** The doubled flag and its hooks; score history's mark. Commit with a test
   that a doubled song leaves the profile's scores alone.
5. **Overdrive and stars check.** Phrases and unisons in a song with overdrive deploys
   (Deluxe's Autoplay modifier deploys; `tools/overdrive_check.py`), solo stars per player;
   fix what the run shows.
6. **Smasher plate**: step 2's screenshots need it (see Progress).
7. **Docs:** [instruments.md](../../instruments.md) (playing with several players on one
   part), settings docs.

## Test plan

Harness scripts in `tests/game/`, each with two or more virtual instruments (`p2
instrument guitar`). On Deluxe, press green past its RB3E version prompt at boot and on
entering the Music Library.

| Test | Checks |
|---|---|
| `duplicate_parts_guitar.b3t` | two guitars on Guitar/Expert, autoplay: both build streaks, results screen shows both at 100%, Restart, quit to the library |
| `duplicate_parts_difficulty.b3t` | Guitar Expert and Guitar Easy: each track draws its own difficulty, each scores |
| `duplicate_parts_drums.b3t` | two drum kits on Drums, one on pro drums: fills, drum mixes, both score |
| `duplicate_parts_four.b3t` | four guitars: three clones, the highest track index in the log |
| `duplicate_parts_off.b3t` | setting off: the taken part leaves the list as in RB3 |
| `duplicate_parts_saves.b3t` | the song's band and part scores in the profile unchanged after a doubled song |
| `duplicate_parts_refused.b3t` | campaign and a battle: the taken part stays greyed out |
| overdrive check | `tools/overdrive_check.py` with two guitars: each deploys, phrases count per player |

By hand, with real instruments: two people strumming the same part at different
difficulties, one missing on purpose, listening to the guitar stem; one player failing out.

## Progress

**Step 1** (ac569f3): as designed, plus `RefreshJoinableUsers`' limit of two guitars and pro
guitars (a third couldn't join), lifted while joining is allowed.

**Step 2**: a clone per extra player, as designed; vocals left out of sharing altogether
(step 1's `IsActive` bypass let two singers pick Solo Vocals, and its skipped part wait is
where solo and harmony vocals are sorted out). 20th Century Boy has 11 tracks, so its first
clone is track 11 and four players reach 14. Harness: two guitars on Expert, 53,364 at the
check (both scoring); Expert and Easy, each track drawing its own chart, both 100%; quitting
and loading another song (the clones' `~SongData`) fine. Not done: logging the library's
track counts (only songs past 16 are logged), freeing the fallback's chart copies (their
watchers may outlive the `SongData`).

The shared smasher plate shows: player 2's frets light with player 1's presses, notes or not.

**Step 3**: no sinks in front of `MasterAudio` after all. With step 2 each player has a track
of their own, and `MasterAudio`'s callbacks take the player's track (the clone's or the
original's), so hooking them is enough: Hit marks a player succeeding; Miss, Pass (a note let
by), ReleaseGem (a sustain let go) and MuteTrack(int) (`BeatMatcher::Enable(false)`, failing
out) mark them missing and reach the stem only when nobody else on it is succeeding;
ResetTrack(int, false) (`Leave`) waits for the stem's last player; SetTrack (the stem's
owner: whammy, Ignore) and SetFX(int) (`GemPlayer::SetReverb`) are the first player's;
Jump (restart, seek) clears the misses. The harness can't hear a stem (autoplay keeps it on),
so a throwaway build with autoplay on player 1 only logged the decisions: all of player 2's
misses kept the stem playing. Not covered: drum fills (`FadeOutDrums`/`RestoreDrums`) and
button-mashing mode, still per stem.

**Step 4**: as designed. The flag is set by `SongData::PostLoad` when it clones a track or
leaves a player sharing one, and cleared at the next song's. Score history's runs get
`shared_part` (written, shown as a "shared part" tag on the History tab, out of `Counts()`).
Harness, with `test_score_history`: two guitars to the end of 20th Century Boy logged "saves
no scores", the results screen showed no Band High Score (a "Previous Best: 0"), the library
no stars, and both runs `"shared_part":true`; the same song with guitar and bass after it
saved as ever (Band High Score, "13 goals completed!"). Both players' runs had 6 unisons, so
unison phrases reach the clone's player (a step 5 question). Not a `.b3t` test: a script
can't read the profile or the history file.

**Step 5**: solo stars were wrong. `Scoring::GetPlayerScoreInfo` finds a player's thresholds
(SongDB's base scores, one per player with its track type and difficulty) by track type
alone, so an Easy guitarist beside an Expert one was judged against Expert's: 100% on Easy
gave 2 stars. The player's stars go through `GemPlayer::GetNumStars` (`GetStarsForScore`,
by the user's track type) and `Player::GetNumStars`, `GetNumStarsFloat` and
`GetScoreForStars`; hooks on them note the player's difficulty, and `GetPlayerScoreInfo`
then takes the entry of that type and difficulty. After: 5 stars on Easy at 100%, Expert's
unchanged. Overdrive with Deluxe's Autoplay (its bots deploy): each player's highway turned
gold on its own (one track gold while the other wasn't, both at the first deploy), so meters
and deploys are per player; unisons had already reached both (step 4). Deluxe's Autoplay
turns saving off, so those runs left no score history to count deploys from.

**Step 6**: not RB3E's disabled clone. `RndDir::NewObject` plus `Copy` copies an
`ObjectDir`'s subdirectory pointers, not its objects, so the copy's smashers would be the
same objects and still light together. Each plate is its own .milo (its `ObjectDir`
`mPathName`, +100: `ui/track/smasher_plate_guitar.milo`), so when
`GemTrackResourceManager::GetFreeSmasherPlate` finds none free, the hook loads the file
again (`FilePath(path)`, `DirLoader::LoadObjects`), adds it to the pool as
`InitSmasherPlates` adds its own (a `SmasherPlateInfo` through `ObjPtr<RndDir>`'s
assignment, the vector's push_back, in use) and sends it `setup_draworder` (the function's
static `Message`, to the plate's `Hmx::Object`). Released with the track like the others, it's
reused by the next song (a second song loaded none). The plates outlive the pool (it's made
in `TrackPanelDir::SyncObjects`); sharing remains if the load fails. Harness: Expert and
Easy, player 1's lit frets with player 2's dark, and both lit together on a shared note.

## Decisions

Agreed 2026-11-13.

| Question | Decision | Why |
|---|---|---|
| Audio for a doubled part | mutes only while nobody on the part is hitting; whammy follows the first player | a weaker player beside a strong one doesn't cut the part out; a stem has one pitch |
| Unison phrases | every player on the phrase has to hit it, duplicates included; each gets the bonus | RB's own rule, and what cloning gives (to be confirmed in the overdrive test) |
| Saves | a doubled song saves nothing to the profile or online | band records stay comparable; score history keeps the runs; easy to loosen later, hard to clean up |
| Songs past the 16-track phrase mask | the extra player shares the track (notes right, overdrive and audio follow the first player), logged | rare (four players, three clones, a song of more than 13 tracks); the lobby can't refuse before the song loads |
| Online | out of scope | every machine would need the same clones; console RB3E peers can't load them; leaderboards are where doubled scores mustn't go |

# Head to Head: design

Date: 2026-11-18. Status: decisions agreed the same day ([Decisions](#decisions)); steps 1-6
(mode and menu, lobby, Score Duel, Tug of War, docs) built 2026-11-19, on the `head-to-head`
branch, unmerged; vocals (step 7) not started. See [Progress](#progress), and its last entry
for what's untested.

## Intent

Bring back Rock Band 1's Head to Head: two local players on the same instrument playing
against each other instead of as a band. The user misses it from RB1; Rock Band 3 dropped
it (its only "battles" are Rock Central's online score battles, `MetaPerformer::HasBattle`,
which have nothing to do with this). So the aim is RB1's modes as players remember them,
reached from a menu entry of their own, not a new competitive design.

RB1 had two modes, on guitar/bass, drums and vocals:

| Mode | How it plays |
|---|---|
| **Score Duel** | Both play the whole song at once, each on their own highway; the higher score wins |
| **Tug of War** | Players take turns on sections of the song; a meter swings toward whoever is playing better; the meter decides the winner |

## Goals, non-goals, anti-goals

Goals:

- A **Head to Head** entry in the menus, leading to a choice of Score Duel or Tug of War,
  then song selection and a two-player lobby.
- Both modes on guitar, bass, drums and keys (regular and pro), two players.
- A results screen that says who won (or a draw).

Non-goals (for now):

- **Vocals.** Lower priority (user, 2026-11-18). `duplicate_parts` keeps vocals one singer
  to a part on purpose, and two singers on one solo line is its own piece of work. A later
  step, if at all.
- Online head-to-head, more than two players, setlists, drop-in mid-song.
- Head-to-head between different instruments (guitar against drums), or between a part's
  regular and pro versions.

Anti-goals (a failure even if it works):

- Head-to-head runs reaching the profile's band scores, leaderboards, career goals or
  Rock Central: they aren't band performances.
- Ordinary Quickplay, shared parts, or Deluxe's menus behaving any differently when nobody
  picks Head to Head.
- A mode that feels bolted on: it should read as a game mode, entered and left the way
  RB3's own modes are.

## Constraints

- Builds on shared parts ([2026-11-13-duplicate-parts-design.md](2026-11-13-duplicate-parts-design.md),
  [src/Hooks/duplicate_parts.cpp](../../../src/Hooks/duplicate_parts.cpp)). That feature already
  gives a second player of a part a cloned track of their own: their own difficulty, notes,
  streak, overdrive, stars, highway and strikeline, with the part's audio stem muting only
  while nobody on it is hitting. Its gating asks `GameMode::InMode("qp_coop")`, which
  counts a mode's parents.
- Must work on the game as shipped (TU5) and on Rock Band 3 Deluxe, which rewrites the main
  menu. The Quit button ([src/Hooks/quit_button.cpp](../../../src/Hooks/quit_button.cpp)) is the
  precedent: script run from `MainHubPanel::Enter` makes a button and a screen, and a
  `MainHubPanel::Handle` hook answers its `component_select`.
- Local only: refused while the band is online, as shared parts is.

## Approaches

| | Approach | Trade-off |
|---|---|---|
| A | The menu entry sets a band3 flag and drops into the Quickplay flow; hooks read the flag | Cheapest; but the game, Deluxe, score history and the RB3E/Discord events all see plain Quickplay unless each learns the flag, and the flag must be cleared on every way out |
| **B (chosen)** | Head to head is a real RB3 game mode, `h2h_duel` and `h2h_tow`, children of `qp_coop`; the menu entry switches the game into it as RB3's own menus switch modes | The game tracks, labels and clears the mode; `InMode("qp_coop")` checks (shared parts' lobby rules) still pass; other code can see the mode by name. Risk: scripts that compare the mode to `qp_coop` exactly will treat it as unknown, and have to be found |
| — | Port RB1/RB2's own head-to-head code | Dropped: RB3 doesn't contain it, and there's nothing to port from |

Chosen by the user, 2026-11-18: B, for a mode that feels like a real RB1 mode.

## Design

### The mode

Two game modes, `h2h_duel` and `h2h_tow`, each with `qp_coop` as its parent, added to the
game's mode list at boot (RB3 builds its modes from config; how and where to append is the
builder's to find, see below). Each mode's properties copy `qp_coop`'s, with saving turned
off where the mode config has such a switch. A band3 helper `band3::head_to_head::Mode()`
answers none / duel / tug, read from `GameMode`'s current mode (`mMode` +28, as
`duplicate_parts.cpp` reads it).

Before relying on `qp_coop` as parent, list the scripts (game and Deluxe) and code that
compare the current mode to `qp_coop` by name rather than through `InMode`, and decide for
each whether head to head should match. Step 1's first task.

### Getting in

- **Where the entry goes:** in the menu where RB3 lists its ways to play (Quickplay, Tour,
  Practice...), as **Head to Head**, below Quickplay. *My call:* RB1 had it on the main
  menu itself, but in RB3 that menu is a hub of sub-menus and Deluxe crowds it further;
  the play sub-menu is where a player looks for a mode. Made the way the Quit button is
  made (a copy of a neighbouring button, script from `MainHubPanel::Enter`), and on
  Deluxe's menu too.
- **Choosing the mode:** Head to Head opens a small screen with **Score Duel** and **Tug
  of War** (B backs out), built like the Quit button's confirm screen. Picking one sets
  the mode and continues exactly as Quickplay does from there: song select, then the
  lobby.
- **Leaving:** backing out to the menus sets the mode back as Quickplay's own exit does;
  the builder checks that every way out (back from song select, quit from the pause menu,
  results' exit) leaves head to head.

### The lobby

In a head-to-head mode, whatever the `duplicate_parts` setting says:

- Two players, no more. A third controller can't join a slot.
- **Same part:** the first player to pick a part fixes it; the other must pick the same
  part (the others grey out). Guitar or bass, regular or pro: the same exact part, so it's
  a fair match.
- Each picks their own difficulty. (RB1 sources disagree on whether Score Duel forced one
  difficulty; band3 lets each pick, which suits mixed-skill play. *My call.*)
- Vocals are greyed out.
- The song can't start with one player.

### Score Duel

Both players play the whole song on their own tracks, which shared parts already does.
On top:

- **No band.** No band meter, band score or band overdrive. Unison bonuses don't apply
  (both players are on one instrument, so a unison can't happen anyway).
- **No failing** (user, 2026-11-18): a player who would fail keeps playing (as No Fail
  does), so a duel always reaches the end.
- **Winner: accuracy** (user, 2026-11-18): the higher share of their own chart's notes hit
  wins, so players on different difficulties are matched fairly. Equal accuracy goes to
  the higher score; equal both is a draw (*my call*). Scores, overdrive included, still
  show and are still recorded.
- **On screen during the song** (user, 2026-11-18): each player's running accuracy and
  score by their highway, in place of the band score, so the contest is visible while it's
  played. The look is the builder's, within RB3's HUD style.

### Tug of War

**Turns.** The song is split into turns that alternate between the players. Each player's
track keeps only the notes of their own turns: after shared parts clones the track at
`SongData::PostLoad`, the notes outside a player's turns are removed from both that
player's track and the original's (each player then has a chart with gaps). Scoring,
streaks and the highway follow without further changes: during the other player's turn
your highway is empty.

Where turns come from, in order:

1. Head-to-head phrase markers in the chart. RB-format MIDIs have historically marked
   player 1 / player 2 sections with notes 105 and 106 (vocals still use them for phrases);
   if RB3's reader keeps them for instrument tracks, and a song has them, use them.
   *To verify.*
2. Otherwise, the song's practice sections, alternating player 1, player 2.
3. A turn shorter than a few notes merges into the next.

**The meter.** A horizontal meter on screen between the two highways, centred at the
start. After each turn it moves toward the player who did better, judged by the share of
their turn's notes they hit (not raw points: turns differ in note count). The winner is
whoever the meter leans toward at the end; dead centre is a draw. No knockout. *My call*:
RB1's exact meter rules are unconfirmed; this is the behaviour players remember (a meter
that swings with how well each turn went).

How the meter is drawn is the builder's choice: reusing a piece of RB3's HUD that already
moves left and right, or a band3-drawn overlay, whichever looks native.

**No failing** (user, 2026-11-18), as in Score Duel, and no crowd or band meter: the tug
meter is the only meter.

**Audio.** The part's stem plays for whoever's turn it is: the inactive player has no
notes, so they shouldn't count as "succeeding" in shared parts' stem rule (a hit before
their turn ended would otherwise keep the stem up through the active player's misses).

### Songs with too many tracks to clone

Shared parts clones a track only while the clone's index stays at 15 or below (overdrive's
16-bit track mask); past that, player 2 shares player 1's track and plays a copy of its
notes. *My call:* head to head plays such songs rather than refusing them (the lobby can't
know a song's track count before it loads). Score Duel works as is, with player 2's
overdrive and audio following player 1's, as in shared parts. Tug of War removes
off-turn notes from each player's own chart copy instead of from the track. Rare: it takes
a song of 16 or more tracks. Log it when it happens. (As built after review: the charts stay
whole there, and only the turns and the meter apply; see [Progress](#review-fixes-2026-11-19).)

### Results

The results screen shows both players as it does for a shared part, plus a line saying
who won ("Player 1 wins", the profile's name where there is one) or "Draw", each player's
accuracy beside their score, and for Tug of War the meter's final position. No band score, band stars or "new high score" lines.

### Saves

As a shared-part song: nothing to the profile's scores, leaderboards, accomplishments or
performance data (`duplicate_parts`' saves hooks, keyed on the head-to-head mode as well as
on a cloned track). band3's score history records each player's run marked
`head_to_head` with the mode and the result (won, lost, draw); the History tab shows it.
The RB3E events, Discord and Home Assistant name the mode where they name a song's mode.

### The setting

`head_to_head`, a bool, on by default once released; off hides the menu entry. While the
feature is experimental (until step 3), off by default. In Settings > Game, the launcher
and [settings-reference.md](../../settings-reference.md).

## Build order

1. **Mode and menu.** Register the two modes; the exact-name check survey; the menu entry
   and mode screen on the shipped game and on Deluxe; leaving the mode.
2. **Lobby.** Two players, same part, vocals out.
3. **Score Duel.** No band layer, no fail, per-player accuracy and score on the HUD,
   winner on the results screen, saves and score history.
4. **Tug of War turns.** Turn splitting and per-player charts; audio rule.
5. **Tug of War meter.** Meter, winner, results.
6. **Docs:** [instruments.md](../../instruments.md), a Head to Head section; settings docs.
7. (Later, if wanted) vocals.

## Test plan

Harness scripts in `tests/game/`, two virtual instruments:

| Test | Checks |
|---|---|
| `head_to_head_menu.b3t` | entry present (shipped and Deluxe), mode screen, back out leaves the mode |
| `head_to_head_duel.b3t` | two guitars, Easy and Expert, autoplay on the Easy player only: the Easy player wins on accuracy despite the lower score; results say so; no one fails; profile scores unchanged |
| `head_to_head_lobby.b3t` | third player refused; second player can't pick another part; vocals greyed |
| `head_to_head_tow.b3t` | turns alternate (each highway empty in the other's turns), meter moves, winner shown |
| `head_to_head_off.b3t` | setting off: no entry; Quickplay unchanged |

By hand: two people on real guitars, a full Tug of War song.

## Left to the builder

- How RB3 builds its mode list and how to append two modes to it; the mode switch call the
  play menu uses.
- Which code compares the mode to `qp_coop` by name, and what each should do.
- How to remove band layer pieces (band meter, band score display) in the HUD.
- Whether notes 105/106 survive RB3's MIDI reader; the practice-section fallback's details.
- The meter's look and exact formula, within the intent above.
- How the results screen shows the winner.
- The look of the per-player accuracy and score readout.

## Decisions

Agreed with the user 2026-11-18.

| Question | Decision | Why |
|---|---|---|
| Which modes | Score Duel and Tug of War; vocals lower priority | what they miss from RB1 |
| How you get in | its own menu entry, as in RB1 | fidelity to RB1 |
| How it's built | a real game mode (approach B) | the game tracks and clears it; other code sees it by name |
| Score Duel's winner | accuracy, not raw score | players on different difficulties are matched fairly |
| Scores during the song | each player's accuracy and score by their highway | the contest is visible while it's played |
| Failing | nobody fails, in either mode | simpler; nobody's song is cut short |

My calls, open to correction: the entry sits in the play sub-menu below Quickplay (built under Tour instead: see [Progress](#progress)); each
player picks their own difficulty; equal accuracy goes to the higher score; the tug meter
judges turns by the share of notes hit and has no knockout; turns come from 105/106 markers
or practice sections; too-many-track songs play with shared parts' fallback; the setting
is off by default while experimental.

## Progress

### Step 1: mode and menu (2026-11-18)

Built in [src/Hooks/head_to_head.cpp](../../../src/Hooks/head_to_head.cpp) (`band3::head_to_head`),
tested by `tests/game/head_to_head_menu.b3t` on Rock Band 3 Deluxe r1774.

**How the mode list is built.** `GameMode::SetMode` (0x826901C0) reads `SystemConfig("modes")`
(`config/modes.dta`, included as `(modes ...)` in the system config): it clones the mode's own
array, merges each `parent_mode`'s tags, then `defaults`', and fails on a mode that isn't
there. `GameMode::InMode` walks the same `parent_mode` chain. So the two modes are appended
to `{find $syscfg modes}` with `push_back` right after `GameModeInit` (0x82690730), as
`modifiers.cpp` appends RB3E's modifiers to `$syscfg`:

```
(h2h_duel (parent_mode qp_coop) (update_leaderboards 0) (insta_rank 0) (library_trainers_allowed 0))
(h2h_tow  (parent_mode qp_coop) (update_leaderboards 0) (insta_rank 0) (library_trainers_allowed 0))
```

`update_leaderboards` (read by `MetaPerformer::CanUpdateScoreLeaderboards` and
`AccomplishmentManager`'s song-completed handlers) and `insta_rank` off are the config's own
saving switches, as Deluxe's `audition` mode sets them; step 3's saves hooks still apply.
`library_trainers_allowed` off: see the survey. Everything else is `qp_coop`'s.

**The menu.** The play menu is Play Now's choices (`kMainHubState_PlayNow`, 2):
`pn_quickplay.btn` and `pn_tour.btn` in `playnow.grp`, the same `main_hub.milo` on both games
(Deluxe ships none of its own). **Head to Head sits under Tour, not between Quickplay and
Tour**: the menu's triggers (`main_to_playnow.trg`, `playnow_to_tour.trg`...) animate Tour's
position and alpha and put it back wherever it's moved, so it can't be pushed down a row. The
button (`pn_h2h.btn`) is a copy of `pn_tour.btn` one row below it, made opaque (the copy
would keep Tour's faded-out alpha), shown only in Play Now's choices with the setting on
(`MainHubPanel::UpdateStateView`, which Quit already hooks), and Tour's `nav_down` points at it
only then. It doesn't fade in with the others. Selecting it (`MainHubPanel::Handle`, as Quit) pushes
`head_to_head_screen`, built like Quit's confirm screen on the welcome hint's milo: a line of
text, **Score Duel** and **Tug of War**, B pops it. While the band is online it shows a dialog
instead (`band3_head_to_head_online`, a locale fallback).

**Getting in and out.** Picking a mode sets it (`{gamemode set_mode h2h_duel}`) and
`{ui pop_screen song_select_enter_screen}`, the screen Quickplay's Choose Songs goes to. Not
Quickplay's own route: its `advance` handler sets `qp_coop`, and `abstract_wipe` before
`pop_screen` left the UI in a transition that never ended. Leaving needs no code: the main
menu's `enter` script sets the mode to `init` (both games), so backing out of the song select
leaves head to head as it leaves Quickplay. Quitting a song from the pause menu (Back to Music
Library) and a results screen's exit go to the song select (`quit_screen`), still in the mode,
as Quickplay stays in `qp_coop` there. Checked: mode screen and B, each mode reaching the song
select in its mode, back to the menu in `init`, pause menu > Back to Music Library staying in
`h2h_duel`, Quickplay's Choose Songs still in `qp_coop`, the setting off leaving Tour at the
bottom.

**Not checked:** the game as it shipped (this machine's game data is Deluxe; it needs a TU5
build, see [test-harness.md](../../dev/test-harness.md#the-main-menus-quit)). The menu, milo
and mode code are the same, so only Deluxe's script differences could matter.

**The harness** gained the game mode: `state`'s `mode`, and `wait`/`expect mode=<name>`, kept
by a `GameMode::SetMode` hook, which also logs entering and leaving head to head.

#### Survey: code that compares the mode by name

Sources: RB3's scripts from this machine's ARKs (`tools/read_game_config.py`; the main ARK
for the shipped game, the patch ARK for Deluxe r1774), Deluxe's repo
([hmxmilohax/rock-band-3-deluxe](https://github.com/hmxmilohax/rock-band-3-deluxe) at
20756b0), and the C++ in the Wii decomp ([DarkRTA/rb3](https://github.com/DarkRTA/rb3);
rb3-xenon has no source for these classes yet). No script, in either game, reads the mode with
`{gamemode get_mode}`; every test is `{gamemode in_mode ...}`, which counts parents, so all the
`qp_coop` tests (`lose.dta`'s, `closet.dta`'s, `seldiff.dta`'s back button, Deluxe's HUD,
track, countdown, camera, song-sort and overshell ones) take head to head as Quickplay, which
is what's wanted. What compares or sets by name:

| Where | What it does | Decision |
|---|---|---|
| `GameMode::SetMode` | `mH2HArrangement = InMode("h2h")` (+0x2C): RB2's head-to-head track layout flag, still there; no mode called `h2h` exists in RB3's config | Left: `h2h_duel`/`h2h_tow` aren't children of `h2h`, so it stays 0. Worth a look for steps 3-5: whatever RB3 still does with it might draw two highways RB2's way |
| `MetaPerformer` (song completion) | records `TheGameMode->GetMode()` into each profile's `PerformanceData` (`BandProfile::UpdatePerformanceData`), which Rock Central uploads as `mode` | Left: step 3's saves hooks (shared parts already skips `UpdatePerformanceData`) keep head-to-head runs out |
| `Matchmaker` | puts `mMode` in online matchmaking settings | Left: online only, and head to head is refused online |
| `MusicLibrary::ReportSortAndFilters` | the mode's name in a telemetry data point | Left: harmless |
| `MusicLibrary::OnEnter` | sets `qp_coop` when in `qp_party_shuffle`, `qp_practice` or `trainer` | Not head to head's modes. But practising from the song select (`qp_practice`) comes back through it as plain Quickplay, so the modes turn `library_trainers_allowed` off, and the song select's own check refuses Practice/Train with its `no_trainers_in_some_modes` dialog (both games' scripts; not tried in the harness yet) |
| `PresenceMgr` | `in_mode` over `presence_mgr.dta`'s list | Left: shows as Quickplay |
| shipped `main_hub.dta` `advance` | `set_mode qp_coop` for Choose Songs and Setlist | Head to Head doesn't go through `advance` (above) |
| shipped/Deluxe `song_select.dta` practice | `set_mode qp_practice`, then `qp_coop` if no setlist | Unreachable with `library_trainers_allowed` off |
| Deluxe `main_hub.dta` | `set_mode qp_coop` in `dx_metamusic_play` (the menu's now-playing song), Play a Show and `advance` | Left: each starts Quickplay from the main menu, where the mode is `init` anyway |
| Deluxe `song_select.dta` | `set_mode qp_coop` in Auto Endurance's picks | Left: a Deluxe soak tool; used from head to head's song select it plays Quickplay |
| Deluxe `dx_advanced_states.dta`, `dx_warning_states.dta` | `set_mode qp_coop` for the test songs and the texture menu's random song | Left: debug features that start Quickplay songs |
| Deluxe `dx_log_funcs.dta`, `dx_presence_funcs.dta` | name the mode for its log and rich presence by `in_mode` tests in order | Left: head to head reads as `qp_coop` there |
| Deluxe `modes.dta` | computes `update_leaderboards` in `defaults` (off under autoplay) | Head to head's own `0` wins over it |
| band3 | only `duplicate_parts.cpp`, by `InMode("qp_coop")` | Wanted: shared parts' lobby rules apply in head to head. RB3E events, score history, Discord and Home Assistant don't read the mode yet (step 3) |

For later steps: TheGameMode 0x82E02530, mMode +28; `GameModeInit` 0x82690730;
`GameMode::SetMode` 0x826901C0, `InMode` 0x8268FCA8; `band3::head_to_head::Mode()` reads the
mode; `MainHubPanel` states Main 1, PlayNow 2.

### Step 2: the lobby (2026-11-19)

Built in [src/Hooks/head_to_head.cpp](../../../src/Hooks/head_to_head.cpp) ("The lobby"), tested
by `tests/game/head_to_head_lobby.b3t` on Rock Band 3 Deluxe r1774.

**Shared parts, whatever its setting.** `duplicate_parts.cpp`'s checks of its setting go
through `SharingOn()`: the setting, or `head_to_head::Active()` (either mode). So in head to
head any controller takes any slot, a part someone has stays pickable, the second player skips
the band's part wait for their own difficulty, and gets a cloned track at load.

| Rule | How |
|---|---|
| A third player can't join | `OvershellSlot::IsValidControllerType` (duplicate_parts.cpp's override) answers false while two are in the band (`BandUserMgr::GetUserFromSlot` over the four slots), so `RefreshJoinableUsers` offers no slot: the empty ones read Connect Controller. A drum kit that joins in Quickplay doesn't here. Its Start does nothing on the part screen; on the song select it opens both players' overshell menus (RB3's own handling of a controller with nowhere to go) |
| Only the first player's part, no vocals | `OvershellSlot::SelectPartImpl` (0x825D99F0, behind SelectPart, SelectDrumPart, SelectVocalPart) refuses a pick of vocals, or of a part other than the other player's once their slot is past picking (`OvershellSlotState::IsPartUnresolved` false, as `OvershellPartSelectProvider::IsActive` asks); the list stays up. Same exact part: the track type, and for drums the Pro Drums choice (`BandUser` +28, `mPreferredScoreType`, real_drum) |
| Greyed out | Deluxe replaces the list's rows with its own (`DX_PART_SELECT_HANDLERS`' `set_data`, a `DataProvider`), so after `OvershellSlot::UpdateView` (overshell_power_off.cpp's override) a slot in kState_ChoosePart (10) gets `dim_data`/`undim_data` for each part token and a `refresh`, guarded by `{exists dx_track_label}` (a Deluxe function): `UIList::DimData` asserts on a list without a `DataProvider`, which the shipped game's is. There the list is `OvershellPartSelectProvider`'s, whose `IsActive` (where a refresh starts the highlight) and `Text` (the no-part 'N' mark kept on a row the player can't pick) are hooked; not seen, this machine's game data being Deluxe |
| Two players, one part, before the song starts | `OvershellPanel::ResolveReadyToPlayStates` (0x825B58D0) moves every ready slot (kState_ReadyToPlay 14) to kState_ReadyToPlayWait (15) and ends the song settings flow, which starts the song. In head to head it runs only with exactly two players on one part, so a player alone stays at Ready (and two who picked different parts at the same moment would, until one backs out) |
| Each picks their own difficulty | shared parts already does it |

The modes also carry `(max_players 2) (min_players 2)`: RB3's code doesn't hold a band to
them (only `is_solo` reads max_players; lose.dta's quit dialog reads min_players), so they're
for readers of the mode.

Found on the way: the overshell's part list never asks its provider whether a row is
active when it's moved through or picked (UIList, TU5: only `IsActive` of the highlighted
row, on a refresh, logged), so `IsActive` alone (the design's first idea, and shared parts'
`RepresentSamePart` bypass) can't hold a pick back.

**The harness:** `state`'s `band` is now kept by `band_size::RunFrame` about twice a second
under the harness (it was read only at a song's start), and `wait`/`expect` take `players=<n>`
and `track=<slot>:<type>`. There's no virtual mic, so vocals are checked with a guitarist's
Solo row, which the list offers with band3's USB mic test tone connected.

**Not checked:** the shipped game (its list, the 'N' mark), two singers' lists (no harness
mic controller), Tug of War's lobby (the same code; the test plays Score Duel).

### Step 3: Score Duel (2026-11-19)

Built in [src/Hooks/head_to_head.cpp](../../../src/Hooks/head_to_head.cpp) ("Score Duel"), tested
by `tests/game/head_to_head_duel.b3t` on Rock Band 3 Deluxe r1774.

**No band layer, both modes.**

| Piece | How |
|---|---|
| Nobody fails | `MetaPerformer::IsNoFailActive` (0x8257CF40) answers true in either mode: it's what `Player::CheckCrowdFailure` and `BandPerformer::SetCrowdMeter` ask before disabling a player or losing the song. Score history reads the band's own No Fail through `head_to_head::BandNoFail` (the original), so runs aren't tagged no_fail. The mode tag `can_lose 0` wasn't enough: nothing a player's failing goes through reads it |
| Band meter | the modes carry `(show_crowd_meter 0) (update_crowd_meter 0)`, as practice mode does; Deluxe shows the crowd meter by its own setting (`dx_game_funcs.dta`), so the HUD script hides the track panel's `crowd_meter` too |
| Band score | the HUD script hides the track panel's `scoreboard.grp` (score and stars) every 10 frames (`TrackPanelDir::ConfigureTracks` shows it again on a reconfigure) |
| Band overdrive | `Player::GetMultiplier` (0x826A3410) is streak x band x own, the band's being `Band::EnergyMultiplier` (more for each player deploying) over the player's own 2: one player's overdrive doubled the other's score too. In head to head the band's factor is 1. `TrackPanelDir::SetMultiplier` (0x82306B28) gets 1, hiding the band multiplier over the scoreboard (`star_meter_multiplier`). A deploying player's own track shows its streak multiplier only, as in any band |
| Saves | duplicate_parts' save hooks (`CanUpdateScoreLeaderboards`, `UpdatePerformanceData`, the three `AccomplishmentManager` handlers) skip on `SavesBlocked()`: a shared part, or `head_to_head::Active()` |

**The readout.** `head_to_head::RunFrame` (from `App::DrawRegular`, every 10 frames while a
`Game` exists) reads `head_to_head::Standings`: the `Game`'s band (`Game` +0xDC, `Band` +0x2C
active players), skipping singers and dropped-out players, each player's notes hit and missed
from their `GemStatus` (`GemPlayer` +776; hits +12, misses +16, what
`GemPlayer::GetNotesHitFraction` divides), score (`Performer::GetScore`), slot
(`Player::GetSlot`) and enabled state (+0x280). It runs a script in the main directory that
finds the track panel's directory (`{{get_track_panel} loaded_dir}`) and, per player, makes a
`BandLabel` `band3_h2h.lbl` in the gem track `track_<slot>`'s `meters.grp` (as Deluxe adds its
track labels), font `pentatonic_outline`, and writes "93.4%" over "41,200" with
`set_token_fmt band3_h2h_text` (a locale fallback whose text is `%s`, so it works without
Deluxe's `stringify`). A track's labels lie in a camera-facing plane, x across and z up,
about 23 px a unit at 1600x900, strikeline near z 0. The readout sits level with the
strikeline outside the highway's outer edge (left track at x -12.5 right-aligned, right track
at +12.5 left-aligned): under the strikeline Deluxe has its streak, overdrive and player-name
labels, and above the highway the game's popups (Overdrive Ready, Unison Bonus). The labels
stay in the track panel for the next song, so the Game's destructor hides them.

**The winner** is `Standings`' rule: the higher accuracy compared exactly (hits x other's
notes), then the higher score; level on both is a draw. The results screen: `NextSongPanel::Poll`
(0x82643C60), the first time in a Score Duel (reset by `NextSongPanel::Exit`), runs a script on
`coop_endgame_panel` after its `set_results`: `score.scr` and `stars.sd` hidden,
`clear_highscore_info` (the best-score lines), and `failed_pct.lbl` (where a failed song's
percentage goes, under the title) shows "<name> wins" or "Draw": the profile's name
(`{profile_mgr get_profile $user}`, then `get_user_name`) or "Player 1"/"Player 2" by place.
Each player's `noteshit_details.lbl` gets the accuracy to a tenth (the game floors it, which
can show a tie the accuracy breaks); their score is already beside it in the song review
(Solo Score).

**Score history:** a run gets `"head_to_head":"score_duel"` (or `tug_of_war`) and, in a Score
Duel, `"h2h_result":"won"|"lost"|"draw"`; such runs don't count toward bests (`Counts()`); the
History tab tags them "score duel won". Tug of War's runs get the mode with no result yet.

**The harness:** `autoplay_players` (a Test harness setting) lists band slots (1-4) that play
themselves; changed mid-song, `autoplay::RunFrame` switches them at once through
`GemPlayer::SetAutoplay`/`VocalPlayer::SetAutoplay`. `state` has `h2h` (each player's slot,
accuracy, score, result so far, failed), and `wait`/`expect` take `h2h=<slot>:<result>`,
`h2h_lower_score=<slot>` and `h2h_failed=<n>`.

**Test run** (`head_to_head_duel.b3t`, with `test_score_history`): 20th Century Boy, player 1
(slot 1) Expert on autoplay for its first two minutes, player 2 (slot 4) Easy on autoplay
throughout. Results: player 1 42.9% (361 of 842), 62,257; player 2 100.0% (229 of 229),
27,195; "Player 2 wins", no band score or stars, neither failed (player 1 missed every note
for two minutes; without no-fail an Expert player with no input failed out 15 s in). The log
says the song saved no scores, the library showed the song without stars after, and the
history file had both runs marked `"head_to_head":"score_duel"`, `"h2h_result":"lost"`/`"won"`.
Screenshots: `h2h-duel-hud`, `h2h-duel-hud-behind`, `h2h-duel-results`, `h2h-duel-library`.

Found on the way:

- **Unisons do happen** (the design's "a unison can't happen anyway" is wrong): the clone
  carries the guitar track's unison phrases, so two guitars hitting a guitar/bass/keys unison
  phrase get "Unison Bonus" (overdrive for both), 3 in 20th Century Boy. Left as is: each
  player earns it with their own notes. Turning it off would be `CommonPhraseCapturer` work.
- `mH2HArrangement` (GameMode +0x2C, `InMode("h2h")`): all RB3 still does with it is start
  every track's intro at once (`GemTrackDir::PlayIntro`, `InGameMode(h2h)`) and move the vocal
  track's player intro (`h2h_player_intro_trans.grp`). Left off: nothing a duel needs.
- RB3E events, Discord and Home Assistant naming the mode (Saves section) aren't done.

**Not checked:** the shipped game (fonts and `meters.grp` are in its trackpanel milo, the
results labels in its `endgame_helpers.dta`; Deluxe-only pieces are guarded), a 4:3 or
CRT layout (the readouts sit outside the highways, which may crowd the screen's edge there),
Restart from the results, drums and pro parts, a draw.

### Step 4: Tug of War's turns (2026-11-19)

Built in [src/Hooks/head_to_head.cpp](../../../src/Hooks/head_to_head.cpp) ("Tug of War: turns")
and [head_to_head_tug.h](../../../src/Hooks/head_to_head_tug.h) (the turn rules, unit-tested by
`tests/head_to_head_tug_test.cpp`), checked in the harness on Rock Band 3 Deluxe r1774.

**Notes 105 and 106: RB3's reader doesn't keep them.** On an instrument track
`SongParser::OnMidiMessageGemOn` (0x827867F0) knows overdrive (116), solos (103), fills,
HOPO, rolls and trills, and takes any other pitch as a note; 105 and 106 are no 5-lane note
(`PitchToSlot` gives -1), so they're dropped. RB2's remains are still there unused: each
`GameGem` has a players mask (+17; `GemPlayableBy`: 0 everyone, else a bit per player slot,
read by `TrackWatcherImpl::Playable`), which the parser's per-difficulty `mActivePlayers`
would fill but nothing sets (only `SongDB::DisableCodaGems` writes it, 0x80, for a Big Rock
Ending), and `BeatmatchPhraseType` has `kPlayerOneFocusPhrase`/`kPlayerTwoFocusPhrase`, which
nothing adds. 105/106 survive only on the vocal track, as its phrase markers. So band3 reads
them itself as the parser goes past: an `OnMidiMessageGemOn` override (Tug of War only) keeps
each 105/106 note-on by track (`SongParser` +88 mTrack, +68 the SongData). The players mask
was no use for taking notes off a highway: its only readers are the note tracker's
(`TrackWatcherImpl`), `GemPlayer::OnGetPercentHitGemsPractice` and
`CommonPhraseCapturer::HasPlayedWholePhrase`, not the highway or the star thresholds.

**Where turns come from** (`tug::PlanTurns`), on the part's own track:

1. Both players' markers: a turn starts at each marker, its owner the marker's player (105
   the first player, 106 the second); notes before the first marker join the first turn,
   notes between markers the turn before.
2. Otherwise the practice sections (`[section ...]`/`[prc_...]` events,
   `SongDB::SetupPracticeSections`, kept at `SongDB` +32, 12 bytes each, start tick +4),
   alternating from the first player.
3. Neither: a turn every 30 s of song (*my addition*: the design had no third source; a
   custom without sections would otherwise have no turns).

A turn with fewer than 8 notes joins the next (the last one, the one before); for sections
the count is the lower of the two players' (each may be on another difficulty), for markers
the owner's. Neighbours with one owner then merge. One turn left is no tug: the log says so.
The first player is the one handed the part's own track (`PlayerTrackConfigList::Process`,
config order), the second its clone's.

**Removing the notes.** `SongDB::PostLoad` (0x82687998, called by `Game::IsLoaded` once the
song is loaded, before `Game::PostLoad` gives players their tracks) is overridden in Tug of
War: `ParseEvents`, then `SetupPracticeSections` (moved up: it reads only the events, the end
and the coda), then the plan and the cut, then `SetupPhrases`, `DisableCodaGems` and
`RunMultiplayerAnalyzer`, so everything the song keeps by note index (overdrive and solo
phrases) and the base scores and star thresholds are built on each player's cut chart. The
cut runs over every difficulty's `GameGemList` of both tracks (`SongData` +176 a
`GameGemDB*` per track, its vector of lists +0; a list's `vector<GameGem>` +4; a `GameGem`
is 68 bytes, tick +4), moving kept notes down and ending the vector after them.

- `SongDB::SetupCommonPhrasesForTrack` walks a track's notes up to each overdrive phrase's
  start with no check for the chart's end, so a phrase after a player's last note (their
  turns over, the song not) would walk off it: `SongDB::NextPhraseIndexAfter` (its only
  caller) answers -1 for a phrase starting after the track's last note.
- Drums and keys tracks are put back from a copy made at load
  (`SongData::RestoreTrackFromBackup`: a disco flip setting changing, a player joining
  mid-song); its override cuts them again.
- Past the 16-track limit (no clone) both players' note trackers get a copy of the shared
  track's chart cut to their turns (`DuplicatePartsNewWatcherHook`, the first player seen on
  it taking the first turn), and the track's own chart stays whole: SongDB's per-note data
  then indexes the whole chart, so overdrive phrases follow it and star thresholds count every
  note. Logged; not tried (the test song clones).

**Audio:** `OtherPlayer` (duplicate_parts.cpp's stem rule) finds nobody else succeeding in a
Tug of War (`head_to_head::TakingTurns`), so a miss mutes the stem for the turn's player, and a
hit brings it back.

**Stars and accuracy:** accuracy (`GemStatus`, hits over hits and misses) only ever counts
the player's own notes, so it's against their remaining chart with no change. Star
thresholds come from each player's base scores, built on the cut charts; but
`Scoring::GetPlayerScoreInfo` looks them up by track type and difficulty, so two players on
one difficulty would both get the first's. In a Tug of War the lookup takes the player's own
(`MultiplayerAnalyzer` makes one per `PlayerTrackConfigList` config, in config order, so the
config handed the player's track, `Player` +632, picks it).

**Following the turns** (`FollowTurns`, from `RunFrame`): the song's position is
`Player::GetSongMs` (the stream's; TaskMgr's timeline still holds the menus' time while a song
loads, which ended turns before the song began). A turn starts when the song reaches its
start (`TickToMs`, worked out at load) and is over once its owner's notes in it are all
judged, or 1.5 s into the next turn; its owner's hits in it are their `GemStatus` hits less
those at the end of their last turn (they have no notes in between).

**The harness:** `state` has `tug` (where the turns came from, the turn being played, and each
turn's player slot, start, the owner's notes, the other player's notes in it, and the owner's
hits once over), and `wait`/`expect` take `tug_turn=<slot>` (whose turn it is) and
`tug_turns=<n>` (n turns over, owners alternating, each with notes for its owner alone).

**Test run**: 20th Century Boy, two guitars, player 1 (slot 1) Expert on autoplay, player 2
(slot 4) Easy not playing. The song has no head-to-head markers on its guitar track (and no
note with a players mask), so 13 turns from its practice sections; player 1 keeps 369 of 842
Expert notes, player 2 122 of 229 Easy ones. Turns judged as played: 30 of 30, 0 of 9, 60 of
60, 0 of 16, 44 of 44... Screenshots `h2h-tow-p2-turn` (player 2's turn: the left highway
empty) and `h2h-tow-p1-turn` (the right one empty).

Found on the way:

- Unison phrases (step 3) can't be won: a turn's player completes the phrase alone and RB3
  shows "Unison Bonus" with the other player's icon failed. Fixed in step 6.

**Not checked:** a song with head-to-head markers, the shared-track fallback, drums and keys
(their backups), pro parts.

### Step 5: Tug of War's meter and result (2026-11-19)

Built in [src/Hooks/head_to_head.cpp](../../../src/Hooks/head_to_head.cpp) ("Tug of War: the
meter") and [head_to_head_tug.h](../../../src/Hooks/head_to_head_tug.h) (`MeterAfter`, unit
tests in `tests/head_to_head_tug_test.cpp`), tested by `tests/game/head_to_head_tow.b3t` on Rock
Band 3 Deluxe r1774.

**The rule** (*my call*, within the design's intent). The meter runs from -1 (all the way to
the first player) to 1 (the second), starting at 0. Each turn after the first is held against
the turn just before it, the other player's: the meter moves toward whoever hit the bigger
share of their own turn's notes, by 0.25 for each whole 100% between the shares (a 100% turn
after the other's 0% moves it a quarter of the way to an end; equal shares don't move it).
So it moves after every turn, as RB1's did, and each turn counts against both neighbours: the
first and last count once, the rest twice, the same for both players. Past an end it's drawn
at the end but still counts. At the song's end the player it leans toward wins; dead centre
(within 1e-9, shares being ratios) is a draw. No knockout. A turn with no notes is passed over.

**When a turn counts:** once it's over (all its owner's notes judged, or 1.5 s into the next
turn, step 4), from the owner's hits in it over the turn's notes in their chart. The results
and score history take the turn being played as it stands too (it's whole by then).

**The look.** The track panel's own left-right meter was tried first:
`TrackPanelDir::SetupApplauseMeter` (0x82306550) fills `this_band_name.lbl` and
`other_band_name.lbl`, sets the bands' icons and shows `applause_meter.grp`, and
`SetApplauseMeterScale` sets `max_diff` and `tie_window` on the `applause_meter` object
(TrackPanelDir +676). But RB3's `ui/track/gen/trackpanel.milo_xbox` has an empty
`applause_meter` RndDir (no meshes, no needle; Battle of the Bands' meter isn't in the game's
data), and shown in a song the group draws only the two band icons, as black squares. So the
meter is drawn with `BandLabel`s, like step 3's readouts: in the left player's gem track's
`meters.grp`, centred between the two highways (x +15.6 from the left track's middle) and above
the strikelines (z +7, where the gap between the highways is wide and below the game's
popups), "TUG OF WAR" over a rope of 25 bars `|` with a ring `O` on the bar nearest the meter's
place, `pentatonic_outline` as the readouts. The left player is the first in slot order (the
left highway); the meter is turned to match whichever player that is. The readouts stay
(accuracy over score, by each highway), with a smaller "YOUR TURN" over the readout of the
player whose turn it is (`band3_tug_turn.lbl`). All of them are hidden as the song ends, as
step 3's readouts are.

**Results:** `NextSongPanel::Poll` now handles both modes. In a Tug of War every turn played is
ended first; the winner line (`failed_pct.lbl`) gets a second line, "The meter ended toward
<name>: 75%" (how far from the centre to that player's end, as drawn) or "The meter ended dead
centre". `failed_pct.lbl` has no size (width and height 0) and keeps to one line, so it's
given 900 by 90 for the two lines and set back on `NextSongPanel::Exit`. Its text is cut at
its `fixed_length`, 30 characters (RndText's preallocated glyphs), so that goes up to 100 (and
stays: room to spare changes nothing else). The two lines are the two arguments of a token of
their own, `band3_h2h_lines` ("%s\n%s").

**Score history:** Tug of War runs get `h2h_result` (won/lost/draw by the meter), as duels do.

**The harness:** `state`'s `tug` gains `meter` (as drawn, -1 the left player's end, 1 the
right's) and `meter_slot` (the band slot it leans toward, 0 for centre); `wait`/`expect` take
`tug_meter=<slot>|centre`.

**Test run** (`head_to_head_tow.b3t`, with `test_score_history`): 20th Century Boy, player 1
(slot 1) Expert on autoplay throughout, player 2 (slot 4) Easy not playing. The meter starts
centred, moves toward player 1 once player 2's first turn is over, and ends at player 1's end;
the results say "User wins" / "The meter ended toward User: 100%"; neither failed; the history
file has both runs `"head_to_head":"tug_of_war"`, `"h2h_result":"won"`/`"lost"`. Screenshots
`h2h-tow-p2-turn` (player 2's turn: left highway empty, YOUR TURN on the right, the meter
centred), `h2h-tow-p1-turn` (player 1's turn, the meter three bars toward them) and
`h2h-tow-results`.

**For the docs step**, how Tug of War plays: the song is split into turns that alternate
between the two players; in the other's turn your highway is empty. Turns follow the song's
head-to-head markers (RB1/RB2-era charts' notes 105/106 on the part's track) when it has both
players', else its practice sections, else 30 s apiece; a section with fewer than 8 notes joins
the next. The part's audio follows whoever's turn it is. Accuracy, stars and score count only
your own notes. After each turn the meter swings toward whoever hit more of their turn's notes,
compared as percentages with the other player's turn before it; whoever it leans toward at the
end wins, dead centre is a draw. Nobody fails.

**Not checked:** a draw, Restart from the results (the turns start over when the song's clock
goes back), two people playing, a 4:3 layout (the meter sits in the gap between the
highways, narrower there), the shipped game.

### Step 6: no unisons in Tug of War, and the docs (2026-11-19)

**No unisons in Tug of War.** Whether a phrase is a unison is decided once, at load:
`PhraseAnalyzer::Analyze` groups the tracks' overdrive phrases that start together, and each
group's `PhraseData` (8 bytes in the analyzer's vector at +8: tracks mask +2, track types mask
+4, `mUnison` +6) is a unison when its track types span two instrument groups (drums;
guitar and pro guitars; bass and pro basses; keys and pro keys; vocals), over every track the
song has, played or not. `CommonPhraseCapturer::HandlePhraseNote` asks `SongDB::IsUnisonPhrase`
(0x82684FB8, unnamed in the TU5 map; it reads `mUnison`), and with two players' tracks on the
phrase (`IsMultiplayerPhrase`, the scoring tracks of its mask) shows "Unison Bonus" and waits for
every track to complete it. In a Tug of War the off-turn player has no notes there, so it showed
them failed. The `SongDB::PostLoad` override now clears `mUnison` on every phrase in a Tug of
War (`ClearUnisons`, logged with the count), so each is an ordinary overdrive phrase: the turn's
player who completes their part of it gets its overdrive (`OneTrackCompletedPhrase`, which runs
for every phrase), and no popup shows. Score Duel keeps its unisons. `SongDB::GetNumUnisonPhrases`
(stats; it counts by track mask) still counts them, which nothing in head to head shows.

Test run (`head_to_head_tow.b3t`, passes as in step 5): 20th Century Boy has 6 unison phrases,
all cleared at load. At `h2h-tow-p1-turn`, where the step 5 run showed "Unison Bonus" with player
2's icon failed, nothing shows, and player 1's overdrive bar has filled as before (autoplay never
deploys it, so the history's `od_deploys` stay 0).

**Docs:** [instruments.md](../../instruments.md#head-to-head-experimental) has a Head to Head
section for players: the setting and the way in, the lobby, both modes' rules as built, saves
and score history, and what isn't supported. [integrations.md](../../integrations.md#score-history)
and [integrations-internals.md](../../dev/integrations-internals.md) name head-to-head runs in
the score history; [test-harness.md](../../dev/test-harness.md) gained `state`'s `tug` and the
`tug_` conditions; [settings-reference.md](../../settings-reference.md) already had
`head_to_head` and `autoplay_players` (steps 1 and 3).

**Still untested**, across the steps:

- the game as it shipped (TU5 without Deluxe): this machine's game data is Deluxe r1774;
- drums, keys and the pro parts (drums' and keys' track backups in Tug of War, Pro Drums in the
  lobby), every run so far being two guitars;
- a draw, in either mode;
- Restart from the results screen;
- a song with too many tracks to clone (the shared-track fallback);
- two real players: every run had one player on autoplay and the other idle;
- 4:3 and CRT layouts (the readouts outside the highways, the meter between them);
- a song whose chart has head-to-head markers (notes 105/106 on the part's track).

**Not built:** the RB3E events, Discord and Home Assistant naming the mode ([Saves](#saves));
they see a head-to-head song as Quickplay. Vocals (step 7).

### Review fixes (2026-11-19)

A code review's findings, each checked against the code first.

- **The menu with the setting off** was changed: `pn_h2h.btn` was made on every
  `MainHubPanel::Enter` and Tour's `nav_down` set to `""` on every state change, whatever the
  setting. Now nothing runs until the setting is on (the button and the mode screen are made the
  first time Play Now's choices show with it on). Showing the button keeps Tour's own `nav_down`
  in `$band3_h2h_tour_down_was` and hands it to the button (whose `nav_up` is Tour); hiding it puts
  Tour's back. On Deluxe r1774 Tour's own `nav_down` is null (probed through `/execute`), so
  Play Now ends at Tour, as on main.
- **The lobby's third-player refusal** (`OvershellSlot::IsValidControllerType`) answered false
  for every slot once two were in the band, the two players' own included. Now only an empty slot
  (`OvershellSlot::GetUser` none) is refused (`head_to_head::SlotClosed`).
- **The results froze nothing**: `RunFrame` went on following the turns behind the results
  screen (the `Game` lives until its destructor), and its restart check could reset them, changing
  the standings the harness and score history read. Now `NextSongPanel::Poll`'s first frame marks
  the song over: `RunFrame` neither follows turns nor runs the HUD script until a new song or
  `Game::Restart` (0x8267D1E8, now hooked: it starts the turns afresh).
- **Tug of War on a shared track** (past the 16-track clone limit). Each player's copy was cut
  after `SongDB::PostLoad` had built its per-note data on the whole chart, so the copies' note
  numbers no longer matched the highway's gems or the overdrive phrases. Rather than cutting the
  copies, both charts now stay whole there: the turns alternate, and the meter counts each
  player's hits in their own turns. A turn's hits now count from the moment its player's notes
  before it are all judged (`TurnPlay::counted`), which is the old rule on cut charts and the right
  one on whole ones; the turns are followed every frame for that. Both highways show every note,
  and overdrive, stars, difficulty and audio follow the whole chart and the track's first player,
  as on a shared part. Logged at load; [instruments.md](../../instruments.md#tug-of-war) says so.
  The review's other worry, that `KeepOwnTurns` keyed players by NewTrackWatcherImpl's slot and
  `TurnsOf` by `Player::GetSlot`, wasn't a bug: the watcher's slot is `TrackWatcher` +40, from
  `BeatMatcher` +28, which `GemPlayer`'s constructor sets from `Player::GetSlot`. Gone anyway:
  on a shared track the players are the first and second in slot order.
- **Found on the way:** practice sections are 36 bytes (`SetupPracticeSections` steps by 36),
  not 12; `PlanTug` read three entries per section, two of them other fields (zeros and a float
  here, so the turns came out the same). Fixed.
- **The `SongDB::PostLoad` override** was compared with TU5's 0x82687998: ParseEvents,
  SetupPhrases, DisableCodaGems, RunMultiplayerAnalyzer, SetupPracticeSections, nothing else, so
  the override does all of it. A hook before SetupPhrases keeping the original wouldn't do:
  `SetupPracticeSections` appends without clearing, so it can't run twice. Left, with a comment.
- **Cleanups:** the part-list dimming asks for Deluxe's lists once (a script sets a variable,
  read back with `DataVariable`), works out the other players once per `UpdateView` rather than
  per part, and runs its script only when a slot's dimmed parts change; `autoplay::RunFrame`
  compares the settings without building a string; `MeterResultScript` and `NextSongPanel::Poll`
  work out the meter and the standings once; the guest layout the branch's three files shared
  (the Game's band, a player's user and track, the PlayerTrackConfigList) is in
  `src/Game/guest_layout.h`, with `ForEachBandPlayer`.

Test runs, Rock Band 3 Deluxe r1774: `head_to_head_menu`, `_lobby`, `_duel` and `_tow` pass (the
Tug of War's 13 turns and their counts as in step 5; history `won`/`lost`). With the setting off
on a fresh main menu there's no `pn_h2h.btn`, Tour's `nav_down` is null and down from Tour stays
on Tour, as on main; turned on, Tour's `nav_down` is the button (its `nav_up` Tour, its `nav_down`
null), and back on the main menu or turned off, Tour's is null again. The shared-track Tug of War
was forced with the clone limit lowered to 1 in a local build: both on track 3, the turns
alternated and each turn counted its own player's hits (player 1, on autoplay through the whole
chart, 10 of 10, 16 of 16...; player 2 idle, 0 of 9...), the meter ended toward player 1, who
won. `duplicate_parts_guitar` and `_difficulty` pass with their `wait frames=3600` made a
`sleep 60s`: this machine's game runs at about 120 frames a second, so 3,600 frames is 30 s
and the scores (53,064 and 30,936 at 60 s) aren't there yet; a timing assumption in the tests,
not these changes. Unit tests pass.

Left: the results' per-player lines are logged twice per song, as before the fixes (the results
are filled a second time; not looked into). With the song marked over, the second pass no longer
touches the turns.

**Later (the gauge's review, 2026-11-19):** step 5's rule that the turns start over "when the
song's clock goes back" is gone: RB3 rewinds the song on resuming from its pause menu, which
wiped every turn played. Now only `Game::Restart` (a restart, from the pause menu or the results,
and each song's start) or a new song starts the turns over; the pause menu's Restart is now
checked in `head_to_head_tow.b3t`. See the [gauge's progress](2026-11-19-head-to-head-gauge-design.md#review-fixes-2026-11-19).


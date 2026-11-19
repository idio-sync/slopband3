# Head to Head: design

Date: 2026-11-18. Status: decisions agreed the same day ([Decisions](#decisions)); not
built.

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
a song of 16 or more tracks. Log it when it happens.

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

My calls, open to correction: the entry sits in the play sub-menu below Quickplay; each
player picks their own difficulty; equal accuracy goes to the higher score; the tug meter
judges turns by the share of notes hit and has no knockout; turns come from 105/106 markers
or practice sections; too-many-track songs play with shared parts' fallback; the setting
is off by default while experimental.

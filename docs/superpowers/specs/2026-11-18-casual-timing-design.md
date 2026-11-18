# Casual timing (minimum hit window) — design

Date: 2026-11-18. Suggested by a community player (RazQ) as a "Casual/Party
Engine" modifier; agreed with the user in conversation.

## Intent

Rock Band 3's hit window is fairly wide (the track's `slop`, 100 ms; 125 ms on
Pro Guitar), but it shrinks on dense notes, which is what makes fast passages
hard. Deluxe's Drunk modifier only raises `slop`, so it barely helps there. The
feature keeps windows from shrinking below a minimum the player sets, up to "no
shrinking at all" like Guitar Hero: Van Halen. Because it makes the game easier,
a song played with it saves no scores and uploads nothing, like autoplay.

## How the window shrinks today (rb3-xenon, src/system/beatmatch)

- Late side: `TrackWatcherImpl::CheckForPasses` passes (misses) a gem at
  `min(t + Slop(i), (t + t_next) / 2 - syncOffset)`.
- Early side: every input is judged against the *nearest* gem
  (`GameGemList::ClosestMarkerIdx`, called from BaseGuitar/Drum/RealGuitar
  `Swing` and Track/Keyboard `ClosestUnplayedGem`), so past the midpoint a hit
  belongs to the next gem.

## Goals / non-goals / anti-goals

- Goal: with the setting on, a gem's window never shrinks below
  `min(minimum, slop)` on either side; at the slider's top, windows never shrink.
- Goal: no local score saving, no leaderboard upload, no score history entry for
  a song played with it; not available while the band is online.
- Non-goal: changing `slop` itself (Drunk does that; the two combine).
- Non-goal: an entry in the game's own Modifiers menu (possible later; band3
  already injects RB3E's modifiers in src/Hooks/modifiers.cpp).
- Non-goal: vocals (no hit window).
- Anti-goal: one strum or hit landing on the wrong note when windows overlap,
  setting off a chain of misses. Anti-goal: any change with the setting off.

## Approaches considered

1. Minimum window + earliest-unplayed-note matching (chosen). Covers the GH3-style
   floor and, at the top of the range, GH:VH-style no shrinking.
2. No shrinking only: the same code with the floor fixed at `slop`; folded into
   1 as the slider's top.
3. Only the late side (CheckForPasses): one hook, but nearest-note matching still
   cuts the early side. Dropped.

## Design

Settings (Band3/Game; launcher Gameplay tab, "Timing" section):
- `casual_timing` (bool, default false): "Casual timing".
- `casual_timing_window` (int ms, 0–150 step 5, default 150): the minimum
  window, shown only while `casual_timing` is on. 150 is above every track's
  `slop`, so it means no shrinking; 0 is the stock game.

Active for a song when `casual_timing` is on, the window is above 0 and the band
isn't online (NetSession state 3–6 or online-enabled, the test duplicate_parts
uses). Applies to guitar, bass, keys, Pro Keys, drums and Pro Guitar alike,
since they share TrackWatcherImpl.

Hooks (src/Hooks/casual_timing.cpp):
- `TrackWatcherImpl__CheckForPasses`: host rewrite of the retail loop (same
  virtual calls and sends), except a gem's pass time is
  `min(t + Slop(i), max(mid - sync, t + f - sync))` with `f = min(window, slop)`.
  Calls the original when inactive.
- `GameGemList__ClosestMarkerIdx`, only inside the five input callers (each
  wrapped to record the watcher, and for drums the pad): returns the earliest
  unplayed, playable gem after the last passed one whose window contains the
  time (early side `slop`, late side `min(slop, max(gap/2, f))`); on drums the
  earliest such gem on the hit pad. Falls back to the original nearest gem.
  With every gap at least 2f this picks the same gem as the original.
- Song end (`MetaPerformer__TriggerSongCompletion`, already hooked by
  score_history.cpp): if the modifier was active at any point in the song, set
  MetaPerformer's cheating flag and `Game::mInvalidScore` (+0x138) around the
  call, restoring the latter after. `SaveAndUploadScores` skips local scores and
  RockCentral upload when the score is invalid; score history treats the song
  like autoplay. "Used this song" clears at `GemPlayer::Start`.

## Left to the builder

- Logging: one info line when the modifier first takes effect in a song.
- Unit tests for the window/candidate maths in a pure header
  (src/Hooks/casual_timing_model.h).
- In-game check in the harness: a dense chart with autoplay off is hard to drive;
  check that hooks run, a stock song is unchanged with it off, and the results
  screen/score history show no saved score with it on.

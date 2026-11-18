# Casual Timing Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A setting that keeps Rock Band 3's hit windows from shrinking below a minimum (up to never shrinking), and marks songs played with it so no score is saved.

**Architecture:** Pure window maths in a header with unit tests; a hook file that rewrites `TrackWatcherImpl::CheckForPasses`, steers `GameGemList::ClosestMarkerIdx` inside the five input callers, and invalidates the score at song end through score_history.cpp's existing `TriggerSongCompletion` hook.

**Tech Stack:** C++20, rexglue hooks (`REX_FUNC`/`__imp__`), doctest.

**Spec:** docs/superpowers/specs/2026-11-18-casual-timing-design.md

## Global Constraints

- Settings: `casual_timing` (bool, false), `casual_timing_window` (int32 ms, default 150, range 0–150, step 5), category "Band3/Game".
- With `casual_timing` off, window 0, or the band online: call the original functions untouched.
- Guest layouts (TU5): TrackWatcherImpl +24 player slot value (PlayableBy arg), +28 GameGemList*, +36 mSlop (float), +44 mIsCurrentTrack (u8), +60 mSyncOffset (float), +65 mEnabled (u8), +112 mLastGemPassed (s32); vtable +88 OnPass(f1 ms, r5 gem), +148 GemCanBePassed(r4)→u8, +152 NextGemAfter(r4, r5=0)→s32, +156 Slop(r4)→f1. GameGemList +4/+8 gem vector begin/end, stride 68. GameGem +0 mMs (float), +0xC slot bitmask, +16 bit 0x80 played. `SendIgnore(r3, f1 ms, r5 gem)`. Game* at 0x82E02128, mInvalidScore +0x138. MetaPerformer cheating +0x350.
- Never launch the game without asking; never touch the rexglue-0.11 worktree or its band3 processes.

## Review Focus

- Dense chords on drums (several gems within 20 ms): pad-matching must still pick within the chord, not skip it.
- Setting toggled mid-song from the in-game dialog: the song must still count as "used" (no save).
- Last gem of the song (no next gem): pass time is `t + Slop(i)`, unchanged.
- Gems that aren't playable (BRE/coda, other player's lanes): never chosen by the picker; pass at `t` as retail.
- Window above `slop`: clamps to `slop` (no wider than stock outer window).

---

### Task 1: Window maths

**Files:**
- Create: `src/Hooks/casual_timing_model.h`
- Create: `tests/casual_timing_test.cpp`; Modify: `tests/CMakeLists.txt` (add to the source list)

**Interfaces (namespace `band3::casual_timing`):**
- `float Floor(float window_ms, float slop_ms)` → `clamp(window, 0, slop)`.
- `float PassTime(float t, float slop_i, bool has_next, float t_next, float sync, float floor)` → `has_next ? min(t + slop_i, max((t + t_next) / 2 - sync, t + floor - sync)) : t + slop_i`.
- `struct Gem { float ms; bool played; bool playable; uint32_t slots; };`
- `int Pick(const Gem* gems, int count, int first, float q, float slop, float floor, int pad)`: earliest index ≥ `first` with `!played && playable`, `ms - q <= slop`, and `q - ms <= min(slop, max(gap / 2, floor))` (gap to the next gem, `slop` for the last); with `pad >= 0` it must also have bit `pad` in `slots`. Stops scanning once `ms - q > slop`. −1 if none.

- [ ] Tests: `Floor(150, 100) == 100`, `Floor(70, 100) == 70`, `Floor(0, 100) == 0`; `PassTime(0, 100, true, 100, 0, 0) == 50` (stock), `PassTime(0, 100, true, 100, 0, 70) == 70`, `PassTime(0, 100, true, 100, 0, 100) == 100`, `PassTime(0, 100, true, 300, 0, 70) == 100`, `PassTime(0, 100, false, 0, 0, 70) == 100`; Pick: gems at 0 and 100 (unplayed), q = 60, floor 70 → 0; floor 0 → −1 (stock nearest applies); gem 0 played → 1; gem 0 unplayable → 1; drums pad 1, gem 0 slots 0b001, gem 1 slots 0b010, q = 40, floor 70 → 1; q beyond every window → −1.
- [ ] Run `out\tests.cmd` (filter `-tc=casual*` via ctest output); expect fail, implement, expect pass.
- [ ] Commit.

### Task 2: Settings

**Files:** `src/settings.cpp`, `src/settings.h`, `src/Launcher/launcher_settings.cpp` (Gameplay tab, section "Timing", checkbox + `kIntSlider` Range{0,150,5} unit "ms" shown when `casual_timing` is true), `src/config.cpp` (`{"game","casual_timing",...}`, `{"game","casual_timing_window",...}`), `docs/settings-reference.md` (regenerate with `python tools/settings_reference.py` after the build).

- [ ] Add and build; `out\tests.cmd` passes (launcher_settings/settings_reference tests).
- [ ] Commit with Task 3.

### Task 3: Hooks

**Files:** Create `src/Hooks/casual_timing.cpp`, `src/Hooks/casual_timing.h`; Modify `src/Hooks/autoplay.cpp` (call `OnSongStart()` in the `GemPlayer__Start` hook), `src/Hooks/score_history.cpp` (wrap the `TriggerSongCompletion` hook body in `SongEndGuard`).

**Interfaces (`casual_timing.h`, namespace `band3::casual_timing`):**
- `void OnSongStart();` clears "used this song".
- `class SongEndGuard { SongEndGuard(uint8_t* base, uint32_t meta_performer); ~SongEndGuard(); };` when used: sets cheating (+0x350) and `Game::mInvalidScore`, restores mInvalidScore in the destructor; logs once.

Hooks: `TrackWatcherImpl__CheckForPasses` (rewrite with `PassTime`), `GameGemList__ClosestMarkerIdx` (use `Pick` when a scope is set, else original), scope wrappers on `BaseGuitarTrackWatcherImpl__Swing`, `DrumTrackWatcherImpl__Swing` (pad = r4), `RealGuitarTrackWatcherImpl__Swing`, `TrackWatcherImpl__ClosestUnplayedGem`, `KeyboardTrackWatcherImpl__ClosestUnplayedGem` (thread_local watcher/pad, saved and restored).

- [ ] Build `out\build.cmd` (reconfigure first: new .cpp files) with no errors.
- [ ] Commit (Tasks 2+3), on main.

### Task 4: In-game check (ask first)

- [ ] With the user's OK: launch with band3ctl on a private port, autoplay on, song with the setting off then on; log shows the modifier line, results don't save (score history file has the run marked autoplay under the harness; `SaveAndUploadScores` skipped). No crash on guitar, drums, keys.

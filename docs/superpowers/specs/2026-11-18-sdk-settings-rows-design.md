# The SDK's settings as band3 rows

Date: 2026-11-18. Branch `worktree-sdk-settings-rows`, from main e8cef6e.

## Why

Advanced > SDK > **Every SDK setting** opens the SDK's own settings window
(`rex::ui::SettingsDialog`). Everything else in band3's settings is drawn as
Rock Band 3's menus (`ui::SettingsScreen`, `ui/skin.h`); that window is stock
ImGui and looks out of place. The user wants it to look and behave like the
rest of the settings. Changing SDK settings more often is not the goal.

## Goals

- The SDK's settings, every one the SDK window lists, shown and edited as
  band3 rows on a Rock Band 3 style page, with pad, keyboard and mouse
  navigation, the detail panel, Reset and the changed dot, like every other
  category.
- Reached the way they are now: one explicit row, Advanced > SDK > Every SDK
  setting, then a warning box, then the page. Nothing else leads there.
- Saved by band3's own Save, which writes only what changed, instead of the
  SDK's "Save to config", which rewrote all of band3.toml.
- The SDK's key binds edited with a "press a key" row.
- The SDK window and its plumbing removed.

## Non-goals

- Curating, renaming or explaining individual SDK settings. Rows are labelled
  with the setting's name and the registry's description, as Advanced's
  generated rows are.
- Moving any SDK setting into band3's own categories.
- The rexglue 0.11 port (branch `worktree-rexglue-0.11`). It reaches the SDK
  menu differently (`ShowOverlay("settings")`) and renames some SDK settings;
  it gets this change when it next merges main, adapting it then.

## Anti-goals (a failure even if it works)

- SDK settings showing up in Advanced's own sections, in the category list or
  in the settings search. They stay behind the one row and its warning.
- band3.toml gaining SDK keys the player never touched (see Constraints).
- Any part of the path (row, box, page, bind capture) drawn in stock ImGui.

## How it works today (main e8cef6e)

- `ui::SettingsScreen` draws a `Category`'s `Section`s and `Row`s
  (`ui/settings_rows.cpp` `CategoryRows`). Advanced ends with an "SDK"
  section holding one `ControlRow(Control::kSdkSettings, "Every SDK setting")`,
  shown only when the host passes `SettingsScreenHost::sdk_settings`, which
  only the in-game dialog does.
- A on it calls `InGameSettingsDialog`'s `sdk_settings`, which sets
  `View::kAllSettings` and asks `Band3App::SetAllSettingsOpen(true)`; the app
  makes a `rex::ui::SettingsDialog`, and `DrawAllSettingsNote` draws a note
  with Back/Close under it.
- `GeneratedRows` (`generated_rows.cpp`) makes a `Setting` for every
  registry cvar the hand-made `SettingTable()` lacks, widget by type
  (checkbox, int stepper, float input, combo for allowed values, text,
  password for secrets), `command_line_only` for `kInitOnly`. `ReadRegistry`
  (`launcher_cvars.cpp`) only reads `Band3/...` categories, and `PlaceFor`
  returns nullopt for everything else.
- The SDK's key binds are string cvars in the registry category "Keybinds"
  (`rex/ui/keybinds.h`), values like `"F6"`, `"Escape"`, `"Backtick"`,
  parsed by `rex::ui::ParseVirtualKey`, named by `VirtualKeyToString`.
  band3's own binds (`bind_pause_menu`, `bind_instrument_lab`, ...,
  `band3_app.h`) are registered the same way, so they are "Keybinds" too and
  today only the SDK window edits them.
- `SettingsModel::Edits()` writes every table row that differs from its
  effective default and removes the key of every one that doesn't.
- `ui::Box` (`ui/box.h`, `SettingsScreen::ShowBox`) is the Rock Band 3 style
  question box.

## Constraints

- **Only what the player changed is saved for SDK rows.** band3 and the SDK
  set some SDK settings at startup (`settings::kStartupDefaults`, renderer
  and window code). With SDK rows in the table, today's `Edits()` would write
  any of those that differ from the registry default. For SDK rows, `Edits()`
  must write a key only if the player changed that row this session (Set or
  Reset), and otherwise leave the key as it is in the file, neither writing
  nor removing it. band3's own rows keep today's behaviour.
- Rows that duplicate a hand-made row (vsync, resolution scale, window size,
  ...) are skipped, as `GeneratedRows` skips any cvar `SettingTable()` has.
- Commands (`FlagType::Command`) aren't settings and aren't shown, as now.
- Locks, read-only (`kInitOnly` in game), "applies at the next start" and
  Restart behave as for any row; they come from the registry already.
- The launcher and the in-game settings share `SettingsScreen`; the row shows
  in both now that no SDK window is needed.
- `band3.toml`'s header (`kConfigHeader`) mentions "All settings > Save to
  config"; that goes. Files written by older builds' SDK save
  (`kSdkConfigHeader`) must still be read and their header still treated as
  not the player's comment.

## Approaches considered

1. **Every SDK setting as band3 rows on a page of their own, with a
   key-bind row (chosen).** Only approach where nothing on the path looks
   different from the rest of the settings, and it removes the band3.toml
   rewrite.
2. Same, but key binds as plain text rows: no new widget, but typing "F6" on
   the on-screen keyboard is clumsy and a typo makes a dead bind. Against the
   goal.
3. Restyle the SDK window (band3 colours and font around its `OnDraw`): an
   hour's work, but it stays a different layout, not Rock Band 3's menus.
   Rejected by the user for that reason.
4. Keep the SDK window as a hidden fallback: rejected; the row types cover
   every registry type.

The user first saw approach 1 with the SDK settings as sections of Advanced,
then asked that they stay behind an explicit click with a warning; this
design is that revision.

## Design

### Where they are and how you get there

- A new `Category::kSdk` ("SDK settings"), **not** in `Categories()`, so it
  isn't in the category list, `ChangedIn`'s counts or `SearchRows`.
- Advanced keeps its "SDK" section and its "Every SDK setting" row, in the
  launcher and in game. A on it shows a `ui::Box`:
  - title: THE SDK'S OWN SETTINGS
  - lines: "These are the recompiler's low-level settings, for testing and
    troubleshooting. Some can stop band3 starting, or break the picture or
    the sound. Reset puts a setting back."
  - options: "Show them", "Back"; B is Back. Shown every time.
- "Show them" opens `kSdk`'s rows on the same screen: the category column
  shows "SDK settings" as the one entry (or Advanced highlighted; builder's
  choice, as long as it reads as a page under Advanced). B from its rows goes
  back to Advanced with "Every SDK setting" selected, not to the category
  list.
- The detail panel for the page (`CategoryAbout(kSdk)`) repeats the warning
  in a sentence.

### Rows

- `ReadRegistry` returns non-`Band3/` cvars too; `PlaceFor` places a
  non-`Band3/` category at `RowPlace{Category::kSdk, <the SDK's category
  name>}`, sorted by section then name, as now. Band3's categories place as
  today.
- "Keybinds" holds band3's own binds as well as the SDK's. They're placed
  there too (one place to edit every key), section named "Keys".
  (As built, the SDK 0.10.x registry has no plain "Keybinds": band3's and
  the SDK's binds, a key each, are in "Input/Keybinds/System" (section
  "Keys"), and mnk_mode's pad buttons, `keybind_a` and the rest, in
  "Input/Keybinds/Controller" (section "Controller keys"). Any category
  with a "Keybinds" path part counts as binds; another one is
  "Keys (<last part>)".)
- Controller keys are `Widget::kKeyList`: a comma-separated list of chords,
  each optional `Shift+`/`Ctrl+` (or `Control+`)/`Alt+` then a key name, as
  rexruntime.dll's mnk driver reads them (a chord is down only when exactly
  its modifiers are held). The row shows "Semicolon, Space"; A waits for a
  chord (the key plus Shift/Ctrl/Alt held; a modifier alone doesn't end the
  wait), which comes out of the list if it's there and goes in at the end
  if not. B or a click cancels; Reset restores the default list.
- New `Widget::kKey` for string cvars in "Keybinds" (as built, "Input/Keybinds/System"): the row shows the key's
  name. A starts a capture: the value reads "Press a key..." and the next
  keyboard key pressed (any key, Escape included) becomes the value, written
  as `VirtualKeyToString` names it. B on a pad, or a click, cancels. Keys
  `VirtualKeyToString` can't name are ignored and capture continues. Reset
  takes it back to its default. A key another bind already uses is allowed
  but the detail panel says which bind has it (the SDK window marks
  conflicts too).
- While capturing, the game and band3's binds don't see the key (the in-game
  dialog already holds input while open).

### Saving

- `SettingsModel` remembers which rows were changed this session (it has
  `edited_` for the Deck presets). `Edits()` for a `kSdk` row: a typed value
  if edited and changed, removal if edited and back at default, nothing
  otherwise.
- Save happens as for every category: on leaving the screen.

### What "changed" means for an SDK row (design call, after review)

band3 sets some SDK settings itself while it runs (e.g. `src/Hooks/graphics.cpp`
sets `video_mode_refresh_rate` to the display's Hz). Comparing those against
the registry default would show changed dots the player never made, make
Reset undo band3's own choice, and set off the "unsaved settings" checks. So
for `kSdk` rows only:

- **Changed dot:** the value differs from the registry default **and** either
  band3.toml has the key (as loaded) or the player edited the row this
  session. A value only band3 set shows no dot.
- **Reset:** offered only on a row with the dot; sets the registry default
  and removes the key (as today).
- **Unsaved changes** (`HasUnsavedChanges`, the launcher's save-first prompt,
  the pause menu's check): only rows edited this session count.
- **Save** as above: edited rows only.

### Settings read only at startup (design call, after review)

The SDK window could change and save `kInitOnly` settings. `kSdk` rows of
`kInitOnly` settings are therefore **not** `command_line_only` (that stays
for band3's own `--launcher`, `--settings_reference`, `relaunch_wait_pid`):
editable in the launcher, saved, and taking effect at the next start (the row
says so); read-only in game, as `ReadOnly` already treats `kInitOnly` there.

### The launcher's list (design call, after review)

The launcher reads the registry in `OnFinalizePaths`, before the emulated
GPU plugin registers its settings (`OnPreSetup`). Loading the plugin early
for this is not worth the startup risk. So the launcher's page lists what is
registered when it opens, and the page notes that the emulated GPU's settings
show in game. The in-game page is the one with every setting the SDK window
had. The four SDK binds band3 unregisters (`bind_settings`,
`bind_debug_overlay`, `bind_console`, `bind_achievements`) and any bind not
registered when the page opens are left out, in both.

### Removed

- `View::kAllSettings`, `DrawAllSettingsNote`, `InGameHost::
  open_all_settings/close_all_settings/all_settings_open`,
  `Band3App::SetAllSettingsOpen` and `all_settings_`, and the paths through
  `TogglePause`/`ToggleRooms`/`OnDraw` that check them. `Control::kSdkSettings`
  stays as the row's control, now showing the box.
- `kConfigHeader` no longer mentions "All settings > Save to config"; the
  current text joins `kOldConfigHeaders`.
- Docs that describe the SDK window: `docs/settings-reference.md`'s "More of
  the SDK's settings" section and `settings_reference.cpp`'s sentence about
  it; any other doc that says "Every SDK setting" opens the SDK's menu.

### Tests

- `generated_rows` tests: non-Band3 categories land in `kSdk` by section,
  Keybinds become `kKey` rows in "Keys", hand-made duplicates are skipped.
- `SettingsModel` tests: an SDK row not edited this session, at a
  non-default value, produces no edit, no changed dot and no unsaved
  change; one with a band3.toml key shows the dot; edited, it writes;
  edited back to default, it removes; a `kInitOnly` SDK row is editable in
  the launcher and read-only in game; band3 rows unchanged in behaviour.
- `settings_rows` tests: `kSdk` isn't in `Categories()` or search results;
  Advanced still ends with the row in both launcher and in-game options.
- Key capture's mapping (ImGui key to `VirtualKeyToString` name) as a pure
  function with a test.
- In game, via the harness: open the pause menu, Advanced, Every SDK setting,
  the box, Show them, change a bool and a bind, leave, and check band3.toml
  has exactly those two keys added. Screenshots of the box and the page.

## Left to the builder

- How the page sits in the category column while open.
- The detail panel's wording for a `kKey` row and for the page.
- Whether the settings reference lists every SDK setting (it reads the
  registry; listing them is natural now they're band3 rows) or keeps a short
  section pointing at the page.
- Anything the SDK window showed that a registry entry doesn't carry.
- Check in the SDK (once the worktree has its `.rexglue-sdk` junction)
  whether a changed bind takes effect at once (`ProcessKeyEvent` reads the
  cvar per key press, per keybinds.h) and what the SDK window filters out.

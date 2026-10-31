# Hidden characters

Date: 2026-10-31
Branch: `hide-characters`

## Intent

Rock Band 3 Deluxe adds about 170 characters, and band3's custom folder can add more. A
player who doesn't like some of them wants those to stop appearing: not selectable, not
picked as random bandmates, and not shown from a slot saved before they were turned off.
This is about taste, not memory.

## Goals

- Turn any Deluxe or custom-folder character off, one at a time, from Settings in the
  launcher and in band3's in-game settings.
- A hidden character is not offered in the character lists, not picked at random, and is
  replaced where a saved slot names it.
- Nothing is lost: saves aren't changed, and showing the character again restores it.

## Non-goals

- Saving memory or load time. Hidden characters stay loaded in the game's prefabs.
- Hiding the 19 stock characters. They guarantee the game can always fill its slots.
- Changing what other players see online. Hiding is local.

## How the game uses characters

Read from the generated code (function names as in `band3_functions.toml`):

- `PrefabMgr::PrefabMgr` walks the prefabs' ObjectDir and makes a `PrefabChar` for each
  `prefab_*` BandCharDesc, in `mPrefabs` (a vector at `this + 40`).
- `PrefabMgr::GetPrefabs` and `GetAvailablePrefabs` copy that list out. `CharProvider::Reload`
  uses them for the menus, each time a list opens; `BandUser::OnSetPrefabChar` looks a name up
  in `GetPrefabs`.
- `PrefabMgr::AssignPrefabsToSlots` shuffles `mPrefabs` and fills the slots at `this + 88`,
  alternating gender. It runs at boot and from Deluxe's `dx_randomize_backup_band`.
- `PrefabMgr::GetPrefab(Symbol)` finds a `PrefabChar` by name. Saved characters reach the game
  through it: `BandProfile::GetLastCharUsed`, `CharSync::UpdateCharCache`,
  `ManageBandPanel::UpdateCharacterFromStandInList`, `RemoteBandUser::SyncLoad`. The last stores
  the result without a check, so **a name must keep resolving**; the character can't simply be
  removed from `mPrefabs` or the ObjectDir.
- `PrefabChar + 24` is its BandCharDesc. The name is read as `PrefabChar::GetPrefabName` reads
  it; `kBandCharDesc_Gender` (+0x10) is the Symbol `AssignPrefabsToSlots` compares.

`AssignPrefabsToSlots` shuffles indices in a 256-entry array on its stack (the frame is 1200
bytes, the array starts at +96, and its save area takes the rest), with no bound. Deluxe has
190 prefabs and `kMaxCustomCharacters` is 256, so a custom folder of more than 66 would write
past it. This work closes that too (below).

## Design

### The setting

`hidden_characters`, a string cvar in Band3/Game: names separated by `;`, as
`left_out_controllers` is. Empty by default, so a new character shows until it's hidden. Stock
names in it are ignored. It applies live.

### The game side (`src/Hooks/hidden_characters.cpp`)

Whole-function hooks, wrapping the originals:

- **`GetPrefabs`, `GetAvailablePrefabs`:** take the hidden characters out of the vector the
  original filled.
- **`AssignPrefabsToSlots`:** for the call, `mPrefabs` holds only what may be picked, at most
  256 (a random 256 when there are more); then it's put back whole. Every pointer stays valid.
- **`GetPrefab`:** a hidden result becomes a stand-in of the same gender, picked from a hash of
  the hidden name, so it's the same one each time while the list doesn't change. Saves aren't
  touched.
- **`PrefabMgr::Poll`** (each frame): once the list is there, writes the snapshot below. When
  the setting changes and a slot holds a character now hidden, runs `AssignPrefabsToSlots`
  again. It doesn't reload what's on stage: the game picks that up at its next character update.

The hidden names live behind a mutex, updated from a cvar change callback, as settings change
on the UI thread and the hooks run on the game's.

### What the screen lists

The launcher can't see into the running game, and `prefabs.milo` holds no display names. As for
songs (`game_song_snapshot.cpp`), the game writes what it has to the user data root:
`band3_characters.json`, `{"version": 1, "characters": [{"name":, "title":, "source":}]}`, with
`title` from `Locale::Localize` (or the name tidied, without one) and `source` `deluxe` or
`custom`; stock characters aren't listed. A character from band3's custom folder is `custom`.
Anything else that isn't stock counts as `deluxe`, so another mod's prefabs are listed too.

### The screen (`src/Launcher/ui/characters_screen.*`)

Opened from a **Characters screen** row in Settings > Game, in the launcher and in game. Laid
out as Music Videos: the list on the left, the picked character in the panel with its portrait.

- Action rows: Search (the on-screen keyboard; a plugged-in keyboard types), Show (All, Shown,
  Hidden), Hide all, Show all. Hide all and Show all ask first.
- Characters under bands for their source, with Shown or Hidden on each row. A toggles and saves.
- Before the game has run once: says to start it once, and lists nothing.

Portraits load on a thread when a character is picked, and are kept for the session:
`char/prefab/images/gen/<name>_keep.bmp_xbox`, then, for the custom folder,
`char/main/custom/characters/gen/<name>.bmp_xbox`, looked for in the user data `game` folder
and through `GameFiles`. A character without one shows none.

## Testing

- Unit tests: the list parsing and toggling, stock names, the stand-in's choice, and the
  snapshot's format.
- In the game, under the harness: hide some characters and check the Characters list drops
  them; a hidden stand-in resolves to its replacement; `assign_prefabs_to_slots` never picks a
  hidden one, over many runs; a hook log for each.
- The launcher and in-game screen, on screenshots.

Online isn't tested. If a replaced remote character turns out to cause trouble, the fix is for
`RemoteBandUser::SyncLoad` to see the real one.

## Known limits

- Manage Band's stand-in list still names a hidden character saved there, as that text comes
  from the save.
- A hidden character on stage stays until the game next updates its characters.
- A character that's hidden can't be picked by `set_prefab_char` scripts: the name isn't found,
  so the player keeps who they had.
- `BandProfile::GetLastCharUsed` gets the stand-in like the rest. If a player then plays a song
  as it, the game may save it as their last character; that wasn't seen in testing.

## Outcome

Checked in game on 2026-10-31 (native renderer, Deluxe r1736), three runs on one test profile:

- The game has 190 prefabs; 171 are listed, 19 stock. `Locale::Localize` gives the names the
  game shows ("[Marvel] Spider-Man").
- Hidden characters were gone from the overshell list and from Assign Stand-Ins, and weren't
  picked. The slots in the log were the band on stage. A saved player character that's hidden
  comes back as whoever slot 0 is, without `GetPrefab`.
- The setting changed while the game ran: the callback fired and the slots were picked again.
- A stand-in assigned in Manage Band, then hidden: the log had `prefab_ani_ichi shows as
  prefab_fn_fabiosparklemane`, and he took the stage.
- The Characters screen in game, on an on-screen capture: the list, portraits, Enter hiding and
  saving to `band3.toml`, and search.

Not checked: the launcher's copy of the screen (the same class, opened from the same row; the
harness can't drive the launcher), online, a custom-folder character, Hide and Show every
character listed, and a run with more than 256 prefabs.

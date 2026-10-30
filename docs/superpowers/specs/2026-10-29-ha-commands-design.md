# Home Assistant commands: design

2026-10-29. Branch `ha-commands` (worktree `.claude/worktrees/ha-commands`).

## Intent

band3's Home Assistant integration only reports today: sensors over MQTT
(`src/Net/home_assistant.cpp`, `ha_entities.cpp`, `mqtt_client.cpp`, `mqtt_protocol.cpp`)
and the RB3E dashboard's webhook. This work lets Home Assistant automations, dashboards
and voice control the game too. Examples: pause when the doorbell rings, turn the game
down, pick a song by name, set the venue, quit at a set hour.

The user's picture of the main case: the doorbell rings and the song pauses. They answer
the door, come back and resume with **Start on their instrument**. Nothing about
resuming should need the phone.

## Goals

- Six command entities, found by MQTT discovery on the same device as the sensors:
  Pause, Resume, Song, Venue, Volume + Mute, Quit.
- A command that can't run now has no effect. It's logged once and reported back in
  Home Assistant. It never crashes the game and never leaves it stuck.
- Stale commands never fire. That covers a retained message on the broker, a command
  sent while band3 was disconnected, and a repeat of one that's already in effect.
- One setting turns all commands off. Quit has its own setting, off by default.
- Unit tests for the new MQTT packets and for parsing commands. The fake broker can send
  commands. A real game run against the fake broker proves it end to end.

## Non-goals

- Starting the song after selecting it. It gets a time-boxed investigation, described
  below, and is built only if it turns out to be robust. Otherwise it's written down as
  a follow-up.
- Browsing the library from Home Assistant. band3's web page already does that (Music
  Library QR → song list → jump). The docs point to it instead.
- RB3's own sound settings (music, crowd and effects levels). The user wants the whole
  game turned down, not a different balance.
- Setlists, difficulty or instrument choice, navigating menus, anything else.
- MQTT QoS 1/2 for commands, persistent sessions, and MQTT 5.

## Anti-goals (it fails if any of these happens, even when the rest works)

- A "pause" or "quit" left retained on the broker fires every time band3 connects.
- A command waits on the game thread and stalls the MQTT connection, so the sensors
  freeze or the keepalive lapses.
- Pause leaves Start held down, or presses it so that it opens or closes the wrong menu.
- A failed command spams the log, for example a dashboard button pressed 20 times
  outside a song.
- A forgotten Mute leaves the game silent at the next start with no clue why.

## Entities

They're on the existing device. Each command's topic is `band3/<id>/<key>/set`, and an
entity with a state publishes it on `band3/<id>/<key>`, retained like every other state.
Availability is the existing `band3/<id>/status`. The table's keys are a suggestion.
They mustn't collide with the existing sensor keys (`venue` is taken by the venue sensor).

| Entity | HA component | Key | Command payload | State |
|---|---|---|---|---|
| Pause | button | `pause` | `PRESS` | none (the Paused sensor already says) |
| Resume | button | `resume` | `PRESS` | none |
| Song | text | `song_select` | a shortname or exact title, max 255 bytes | the last song asked for, or empty |
| Venue | select | `venue_select` | an option label | the forced venue now |
| Volume | number (slider, 0-100, step 1, `%`) | `volume` | an integer | the volume now |
| Mute | switch | `mute` | `ON` / `OFF` | `ON` / `OFF` |
| Quit band3 | button | `quit` | `PRESS` | none |
| Last command | sensor | `last_command` | none | see below |

**Last command** is the feedback channel. Its state is short text: `pause: done`,
`pause: no song playing`, `song: open the Music Library first`, `song: no song called
"xyz"`, `venue: Arena from the next song`. Its attributes (`json_attributes_topic`)
hold `command`, `payload` (cut to 64 bytes), `ok` (true/false) and `result`. It's
published only when commands are on.

With `ha_commands` off, none of the command entities and no Last command are published,
and their configs are emptied so Home Assistant drops them. This is how the Stage Kit's
are removed today. Quit is published only when `ha_commands_quit` is on as well, and
removed the same way when it isn't.

## Behaviour of each command

**Pause.** If a song is on the gameplay screen and isn't paused, call the existing
`song_pause::Pause()`. It presses Start for each connected player in turn until the
song pauses, so RB3's own pause menu comes up. Then the player resumes with Start on
their instrument, through RB3's own menu. Report `no song playing` outside gameplay and
`already paused` when it's paused.

**Pause and Resume report the outcome, not the request** *(my call)*. `Pause()` and
`Resume()` only set a goal, and `SongPause` can give up silently: no controller
connected, or every player's Start tried with no effect (about 500 ms each). So Last
command first says `pause: pausing`. Then, when the song's paused state changes or
`SongPause` gives up, it says `pause: done` or `pause: nothing paused it`, with a
3 s cap. The command thread doesn't wait for this. It hands the pending outcome to the
publisher side, which checks it on each produce call (every 50 ms).

**`SongPause` needs changes, shared with band3's pause menu** (the builder check found my first
description wrong). Today, once a pause lands, `goal_` goes back to `kNone` with
`paused_by_` still set, and `Update()` returns early in `kNone`. So `paused_by_` is
never cleared when a player resumes or a new song starts. A later player's pause then
looks like band3's, and `Resume()` would press Start for the wrong player. Also,
calling `Pause()` again while a pause is in progress runs `Finish()` and starts over
from player 0, which could press Start twice. The changes:
- clear `paused_by_` when the song is seen unpaused, and in `ResetPaused()` (new song)
- make `Pause()` a no-op while a pause is already in progress or has landed, and
  `Resume()` a no-op while a resume is in progress
- add read-only queries for the command layer: is a pause or resume in progress, did
  band3 pause the current pause, did the last attempt give up, is the song paused, is a
  song on the gameplay screen. Today `g_paused` and the gameplay test are private to
  `src/Hooks/song_pause.cpp`.
- unit tests in the existing `SongPause` tests for each of these

These change band3's pause menu too. That's deliberate, and its pause and resume are
re-tested in game.

**Resume.** This one is for the dashboard. If the song is paused:
- When band3 paused it (Home Assistant or the pause menu), call `song_pause::Resume()`.
- When a player paused it, `SongPause` has no `paused_by_` and does nothing today. The
  user wants Resume to undo any pause, so this needs a new "resume any" mode: Start goes
  to each connected player in turn, with the same hold and settle times as Pause, until
  the song resumes. **Check in game** whether a Start from a player who didn't pause
  does anything harmful in RB3's pause menu, such as an overshell or a join. If it
  does, fall back: resume only band3's own pauses and report `paused by a player:
  press Start` for the rest.
- While band3's pause menu is open, refuse with `close band3's pause menu first`.
  The menu holds the controllers, and it owns that pause.

Report `not paused` otherwise. `song_pause`'s functions lock a mutex, so any thread may
call them. The comment that says they're for the UI thread describes who calls them
today, not a requirement. Pause and Resume both share `SongPause` with the pause menu, which is
intended: a Home Assistant pause then the menu opened, or the other way round, behaves as two
pauses from the menu would.

**Song.** Trim the text. Match it against the song list **before** asking the game,
first as a shortname, then as a case-insensitive title. `JumpToSong` turns any text it's
given into a game Symbol, which stays in the symbol table for the session, so only a
real shortname should reach it. Don't use one `RankedSongs` job: with thousands of
customs it would hold up a frame (`src/Content/game_song_snapshot.cpp` reads 100 songs
per frame for that reason). Use the snapshot `game_song_snapshot` already keeps
(`LastGameSongs()`, up to about 30 s old) off the game thread, or the same chunking.
Then jump with `http::RunOnGameThreadAndWait` and `game::JumpToSong(shortname)`. If
several titles match, report `song: N songs called "X", use the shortname`. A song
added in the last 30 s may only be found by its shortname, and that's acceptable. Report
results as `/jump` does: `open the Music Library first`, `no song called "X"`, or
`game busy` when the job timed out. The text entity's state echoes what was asked for,
so Home Assistant's text box doesn't snap back.

**Venue.** The options are the launcher's `kVenues` labels: Game's pick, Arena, Big
club, Small club, Festival, Video venue, None (black). Choosing one calls
`settings::SetSessionVenue(value)`. That lasts until band3 closes, isn't saved, and a
change in the in-game settings replaces it. This is RB3E's `rb3e_set_venue` behaviour, the user's choice.
It applies from the next venue that loads. The state is `settings::ForcedVenue()`
mapped back to its label. If the forced value isn't one of the seven (a specific venue
like `arena_04`, or a list), the state is the option **Custom**. Choosing Custom from
Home Assistant does nothing and reports `venue: set a custom venue in Settings`.
*(My call: Home Assistant's select needs its state to be one of the options.)*

**Volume and Mute.** band3 gets a volume of its own: a gain applied to the game's
final mix in the existing `__imp__XAudioSubmitRenderDriverFrame` hook
(`src/Hooks/groovy_audio.cpp`), before the CRT copy. The block is six planes of 256
big-endian floats, and it's scaled in place. At volume 100 and unmuted the hook does
nothing extra. Mute makes the gain 0 and keeps the volume's value. Both live in atomics
and take effect at once. They last until band3 closes: every start is at 100 % and
unmuted *(my call, so a forgotten mute can't silence the next start)*. The curve from
the slider's % to gain is the builder's choice; a perceptual curve such as
`(v/100)^2` is suggested so the slider's top half isn't all "loud". A non-integer or
out-of-range payload is clamped if it's a number and refused otherwise. The SDK's
`audio_mute` is a separate thing and stays as it is.

The same gain applies to the mic monitor (`usb_mic_monitor`, which plays each mic to
the speakers through its own SDL stream in `src/Audio/usb_mic_capture.cpp`, outside the
XAudio mix) *(my call: "the whole game" includes your own voice through the speakers,
and a Mute that left a live mic audible would surprise you)*. One shared gain, read by
both places.

**Quit.** Only when `ha_commands_quit` is on. Call `app::Quit()`, which already defers
to the UI thread and closes band3 as the window's close button does. If nothing has
set it yet (early boot), report `not ready`. The connection's will publishes
`offline`. The builder may publish it first if that's easy, but it isn't required.

## Safety rules (apply to every command)

- **Retained messages are ignored.** MQTT 3.1.1 (3.3.1.3) makes the broker set the
  RETAIN flag only on messages it replays because of a new subscription. Messages
  forwarded live arrive with it clear. So ignoring every incoming PUBLISH with RETAIN
  set drops exactly the stale ones. Log it once per topic, along the lines of
  `ha: ignored a retained command on <topic> (clear it on the broker)`.
- **Clean session, QoS 0.** CONNECT already asks for a clean session. Subscribe at
  QoS 0. A command sent while band3 is disconnected is lost, which is the point. If a
  QoS 1 PUBLISH arrives anyway, PUBACK it and handle it as usual. Ignore QoS 2 and log
  it once.
- **Subscribe after every CONNACK.** With a clean session the broker forgets
  subscriptions, so it's one SUBSCRIBE to `band3/<id>/+/set` per connection. A SUBACK
  with 0x80 (refused, e.g. an ACL) is logged once and Last command says `commands
  refused by the broker`. The sensors carry on.
- **Repeats are idempotent.** Pause when paused, Resume when not paused, the same
  venue, the same volume: all report and change nothing.
- **Never block the MQTT thread.** Commands go from the MQTT client's thread to a
  command thread of band3's own, which handles them one at a time. Its queue is short
  (8, say); past that the oldest go, with a log line at most every 30 s. The Song
  command is the one that waits for the game, up to the game-job timeout (5 s).
  Volume, Mute, Venue, Pause and Resume could run inline, but they all go through the
  same queue so the order holds.
- **Logged once.** Log a failure only when its result text differs from the last
  failure logged for that command, as the client does with connection errors. Successes
  are logged at INFO (`ha: pause: done`).
- **Payload limits.** Ignore a PUBLISH whose topic isn't one of the known
  `band3/<id>/<key>/set` topics. A payload over 1 KB is refused without being parsed.
- **Two band3s on one PC** share `band3/<id>` today (a test copy beside the real one),
  so both get each command. Write that down in the docs; changing it is out of scope.

## MQTT protocol work

`mqtt_protocol.{h,cpp}`:
- `EncodeSubscribe(packet_id, filters with QoS)`: type 8, flags `0b0010`.
- `DecodeSuback(packet)` → packet id and return codes, or nothing if malformed.
- `DecodePublish(packet)` → topic, payload, QoS, retain and dup, plus the packet id when
  QoS > 0, or nothing if malformed (truncated topic, missing id, QoS 3).
- `EncodePuback(packet_id)`.
- `PacketType` gains `kPuback`, `kSubscribe`, `kSuback`.
- The header comment changes from "publishes" to "publishes and takes commands".

`mqtt_client.{h,cpp}`:
- `ConnectOptions` or `ClientConfig` gains the topic filters to subscribe to. Empty
  means none, which keeps today's behaviour and tests unchanged.
- `Session` sends SUBSCRIBE right after CONNACK (from `Tick`, or as a return from
  `Received`; the builder decides) and tracks its SUBACK. A SUBACK that doesn't come
  within the CONNACK wait is a lost connection, as an overdue PINGRESP is.
- Incoming PUBLISHes are decoded and handed out. The `Client` gets an `on_message`
  callback, called on its thread with each one. `Session` exposes them so unit tests
  can drive them without a socket.
- The header comment ("only publishes") is updated.

## Command parsing

The payload and topic → command logic is pure and has no SDK in it, so it sits beside
`ha_entities.cpp` (in it, or in a new `ha_commands.{h,cpp}`) and is unit tested.
Parsing in, a typed command (or a refusal with its text) out: `PRESS` for buttons,
`ON`/`OFF` for the switch, an integer for the number, a label for the select, text for
Song. The checks that need the game (in a song? paused? library up?) sit behind a small
interface, so the result texts are tested too.

## Settings

Defined beside the other `ha_*` cvars in `src/settings.cpp`, group `Band3/Online`:

- `ha_commands` (bool, **default true**). Lets Home Assistant control the game
  through MQTT. *Why on:* MQTT is already opt-in, since nothing connects until a broker
  address is set. The broker needs Home Assistant's login. And every command that's on
  by default is harmless and undoable: pause, resume, highlight a song, a session-only
  venue, a session-only volume.
- `ha_commands_quit` (bool, **default false**). Adds the Quit button. Quitting can
  lose a song in progress, so it's opt-in.

Like the other `ha_*` settings they need a restart: add them to `ReadAtStartupOnly`'s
list and to `StartupSettings`. They go in the launcher's and the in-game Settings > Other Apps
> Home Assistant rows (`src/Launcher/launcher_settings.cpp`), with short "about" texts.
Quit shows as a sub-option of commands. Add them to the `band3.toml` / `band3_config.ini`
mapping if the other `ha_*` keys are there (`src/config.cpp`). Then
`docs/settings-reference.md`.

## Tests

- `tests/mqtt_protocol_test.cpp`: SUBSCRIBE bytes, SUBACK decode (granted, 0x80,
  malformed), PUBLISH decode at QoS 0/1, with and without retain, empty payload,
  truncated packets, QoS 3. PUBACK bytes.
- `tests/mqtt_client_test.cpp`: Session sends SUBSCRIBE after CONNACK only when filters
  are set. A missing SUBACK loses the connection. Incoming PUBLISHes reach the
  callback, including split across reads. QoS 1 gets a PUBACK. With no filters the
  bytes are the same as today (the existing tests stay green unchanged).
- `tests/ha_entities_test.cpp` (or a new `ha_commands_test.cpp`): the command entities'
  discovery configs, whole. Their removal when off. Quit only with its setting. Parsing
  and refusal texts. The retained-is-ignored rule. Last command's state and attributes.
  The logged-once rule.
- `tools/ha_fake_broker.py`: forward PUBLISHes to matching subscriptions (`+` and `#`
  filters are enough). Replay retained messages on SUBSCRIBE with RETAIN set, as a real
  broker does. Add a way to send a command: `FakeBroker.send(topic, payload,
  retain=False)` for library use, and a stdin or CLI hook for manual runs. Extend
  `tools/test_ha_fake_broker.py` to match.
- `tools/test_home_assistant.py` (launches the game, so ask first): extend it, or add a
  sibling `test_ha_commands.py`, for the end-to-end run below.

## End-to-end check (real game, fake broker)

Ask the user before launching. Use `tools/band3ctl.py` only, minimized and muted, with
its own `--port`, after checking no other session's build or band3 is running. Check:

1. Pause during a song → Paused ON, RB3's pause menu shows (screenshot). Start on a
   player → resumes. Then Pause, then Resume from Home Assistant → resumes.
2. A player's own pause (Start from the harness), then Resume from Home Assistant →
   resumes, or the documented fallback text if "resume any" was ruled out.
3. Song by shortname and by title in the Music Library → highlighted (screenshot, or the
   harness's state). Outside the library → `open the Music Library first`. An unknown
   name → `no song called`.
4. Venue → Last command says so, and the next song's venue sensor shows it.
5. Volume 30 and Mute → states come back. The mix is actually scaled; the builder picks
   a way to observe it, such as a peak level in the harness state or a log line, since
   test runs are muted.
6. "Can't now": Pause on the main menu, Resume when not paused, Song on the main menu,
   Quit with `ha_commands_quit` off (no entity, and a hand-sent command is ignored).
7. A retained `pause` put on the broker before band3 connects → ignored and logged
   once, with no pause.
8. Pause sent 10 times in a second → one pause, no stuck Start, and Last command ends at
   `pause: done`.
11. band3's pause menu still pauses and resumes a song as before (after the `SongPause`
    changes).
9. `ha_commands=false` → no subscription, and the command configs are emptied.
10. Quit with `ha_commands_quit=true` → band3 closes, and status goes offline.

Against a real Mosquitto and Home Assistant: only if they're reachable, and only after
asking.

## Starting the song: investigation only

Time-box it to about an hour. Look for a robust way to start the highlighted song from
the Music Library: a DTA handler on the song select panel (via `ExecuteScript` / RB3E's
`/execute` route), RB3E's or Deluxe's own quickplay code, or injected confirm presses.
The last is fragile with part and difficulty screens. Write what was found in the plan's
notes. Build it only if it works without injected presses and survives both "one
player" and "band" setups. Otherwise it becomes a documented follow-up.

## Docs

`docs/integrations.md`, Home Assistant:
- Replace "Home Assistant only watches" with a short "Controlling the game" section.
- A command entities table like the sensors' table.
- How Last command reports.
- The retained rule (don't publish commands with retain).
- Two band3s on one PC both act.
- An example automation that pauses on a doorbell:

```yaml
automation:
  - alias: Pause Rock Band when the doorbell rings
    triggers:
      - trigger: state
        entity_id: binary_sensor.front_doorbell
        to: "on"
    conditions:
      - condition: state
        entity_id: binary_sensor.band3_<pc>_playing
        state: "on"
    actions:
      - action: button.press
        target:
          entity_id: button.band3_<pc>_pause
```

- A link to the web song list for browsing from a phone.

Then `docs/settings-reference.md` for the two settings. `docs/test-harness.md` too, if
the harness gains anything.

## Left to the builder

- Entity keys, beyond not colliding with existing ones.
- Whether command parsing lives in `ha_entities.cpp` or `ha_commands.cpp`.
- How Session queues the SUBSCRIBE and surfaces messages.
- The volume curve, and how the end-to-end run observes the gain.
- How the command thread is shut down in `ha::Stop` (it must not outlive the client's
  callback, and a job waiting on the game must not hold up exit for long, as the
  webhook's poster does today).
- How band3's pause menu being open is detected for Resume's refusal.
- Icons (`mdi:pause`, `mdi:play`, `mdi:music-box-outline`, `mdi:stadium`,
  `mdi:volume-high`, `mdi:volume-off`, `mdi:power`, `mdi:message-reply-text`).

## Implementation notes (2026-10-29)

Decisions made while building, for a reviewer:

- **Entity names:** Pause, Resume, Pick song, Force venue, Volume, Mute, Quit band3, and
  Last command (marked `entity_category: diagnostic`). "Pick song" and "Force venue" keep
  them apart from the existing Song and Venue sensors.
- **Commands** live in `src/Net/ha_commands.{h,cpp}`, a `CommandHandler` with the game
  behind a `GameControl` interface. `home_assistant.cpp` runs it on a command thread with a
  queue of 8. The thread looks at a pending Pause or Resume every 50 ms.
- **Resume while a Pause is still pressing** is refused (`still pausing, try again`).
  Queuing a resume there could report `done` before the song ever paused.
- **Repeats** of something already in effect report `ok` (`already paused`, `not
  paused`). Only real failures are logged as warnings, once per distinct text per
  command.
- **Volume** is `src/Audio/master_volume.{h,cpp}`. The gain is `(v/100)^2`. The mix's
  peak after the gain shows in the harness's `state` as `audio.peak`, so a muted test run
  can check it.
- **The pause menu being open** is told to `song_pause::SetMenuOpen` from
  `InGameSettingsDialog::SetView`, so the HA code doesn't depend on the launcher.
- **A QoS 2 message**, never asked for, is dropped and logged once by the MQTT client. A
  malformed PUBLISH or a SUBACK for another packet id drops the connection, as any other
  bad data does.

**Starting the song, investigated:** the web jump (RB3E's `/jump`, band3's
`http::game::JumpToSong`) only calls `MusicLibrary::TryToSetHighlight`. Starting a song
from there goes through the part and difficulty screens, one per player, and no single
game call that skips them turned up in band3's hooks or RB3E's. The only general route is
injected confirm presses, which the design rules out. **Not built; a follow-up.** It
would need a look at the song select panel's DTA (the ARK's `song_select_panel` handlers)
for a call that starts a setlist with each player's part and difficulty already chosen.

## How to work

Write a plan (superpowers:writing-plans), then build in this worktree. Build inside
vcvars with `-DCMAKE_MAKE_PROGRAM=C:/ninja.exe` (see the memory notes). Reconfigure for
new .cpp files. Commit as idio-sync with `-c` flags. Don't push.

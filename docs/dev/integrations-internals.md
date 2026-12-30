# Integrations internals

How band3's integrations and online play work, moved out of the user docs
([Integrations](../integrations.md) and [Playing online](../online.md)): timings, log lines,
the web API, and the tools that stand in for hardware and services in tests
([test harness](test-harness.md)).

## Stage Kits

- **USB:** Santroller Stage Kits in HID mode are VID 1209, PID 2882; Xbox 360 Stage Kits are
  XInput subtype 9. band3 looks for kits every 2 seconds, and turns them off when a song ends
  and when it closes.
- **Pico W:** found as the RB3E Dashboard finds them, on UDP 21071. Settings > Lights lists each
  Pico's signal and whether a kit is plugged in; a quiet one shows offline after 10 seconds and
  leaves the list after 30. Under the test harness nothing is broadcast, so the network's Picos
  are left alone.
- `python tools/fake_pico.py` stands in for a Pico on this PC and prints what band3 sends it.

**Wi-Fi hotspot:**

- **Windows:** through Wi-Fi Direct. Windows picks the band and hands out addresses
  (192.168.137.x), and where the card can, the PC stays on the network it's on.
- **Steam Deck (Linux):** through NetworkManager (nmcli), on 2.4 GHz. SteamOS has no dnsmasq,
  so nothing hands out addresses: kits pick link-local ones (169.254.x.x) themselves, which is
  why the QR code can't show phones how to join.
- Not under the test harness.

## CRT TV

The Groovy_MiSTer client is ported from
[MiSTer_GroovyRelay](https://github.com/idio-sync/MiSTer_GroovyRelay).

- Until the MiSTer answers, band3 asks again every 2 seconds, and the game runs on its own
  frame cap meanwhile.
- While connected, the game is locked to the MiSTer's raster, at 59.94 fields a second (50
  with PAL), in place of `frame_cap`: each frame becomes one field, as on a 360. A frame is
  sent one field after it's drawn, a fixed delay, which is why the calibration has to be run
  again for the CRT.
- **Rearranged for 4:3:** the songs' pieces go inside the CRT's safe area (`crt_safe_area`), the
  menus' inside its default. The song lists, the main menu and others like it are laid out for
  4:3 by hand; any other screen's pieces are scaled together to fit.
- The harness's `crt_status` and `crt_shot` show what the CRT gets, and `tools/fake_groovy.py`
  stands in for a MiSTer.

## Home Assistant

### Home Assistant entities

Each entity's state is on `band3/<id>/<entity>`, where `<id>` is the PC's name in lower case
with everything but letters and digits made `_` (so two PCs can share one broker).

| Entity | Kind | State |
|---|---|---|
| Song | sensor | the song's title; attributes `shortname`, `artist` and `length_ms` |
| Artist | sensor | the song's artist |
| Venue | sensor | the venue's name as the game has it |
| Score | sensor | the band's score |
| Playing | binary sensor (running) | on during a song, until you leave its results |
| Paused | binary sensor | on while the song is paused |
| Screen | sensor | the game's name for the screen that's up, e.g. `main_hub_screen` |
| Song progress | sensor | how far into the song, 0-100 %, at most once a second; attributes `position_ms` and `length_ms` |
| Band | sensor | each player's part and difficulty, e.g. `Guitar (Expert) · Drums (Hard)` |

The song, artist and score keep the last song's after it ends, and progress the point the song
ended at.

With `ha_stagekit` on:

| Entity | Kind | State |
|---|---|---|
| Stage Kit red, yellow, green, blue | sensor | how many of the colour's 8 LEDs are lit; attribute `mask`, which ones (0-255) |
| Stage Kit strobe | sensor | `off`, or its speed, `1` to `4` |
| Stage Kit fog | binary sensor | on while the fog machine is |

band3 sends each Stage Kit entity at most every 50 ms.

The entities are unavailable while band3 isn't running, even after a crash, through the
connection's last will. Their states are retained on the broker, so a Home Assistant restart
gets them back at once. The MQTT password is never written to the log or to `/status`.

### Home Assistant commands

| Entity | Kind | What it does |
|---|---|---|
| Pause | button | pauses the song, as Start does: Rock Band 3's own pause menu comes up, and you resume with Start on your instrument, as always |
| Resume | button | resumes the song, whoever paused it. Not while band3's own pause menu (Escape) is open: that menu's pause is its own |
| Pick song | text | highlights a song in the Music Library, by its shortname (`everlong`) or its exact title (`Everlong`, any case; only if one song has it). It doesn't start it. The Music Library has to be open |
| Force venue | select | the venue for every song from the next one: Game's pick, Arena, Big club, Small club, Festival, Video venue, None (black). It lasts until band3 closes and isn't saved, like RB3E's `rb3e_set_venue`; changing the venue in Settings replaces it. It shows **Custom** when Settings forces a venue of its own (`arena_04`, a list) |
| Volume | number (slider, %) | band3's volume over everything it plays: the game, the mic monitor and the CRT output. Back to 100 % at every start |
| Mute | switch | silences band3 without losing the volume. Off again at every start |
| Quit band3 | button | closes band3 as its window's close button does, even mid-song. Only with `ha_commands_quit` |
| Last command | sensor (diagnostic) | how the last command went: `pause: done`, `pause: no song playing`, `song_select: open the Music Library first`... Attributes `command`, `payload`, `ok` and `result` |

- A command that can't run now does nothing; Last command says why, and the log says it once
  rather than at every press.
- Pause and Resume say `pausing` and `resuming` first, then `done`, or `nothing paused it` if
  no player's Start paused the song within 3 s. Sending one again does nothing more: ten Pauses
  are one pause.
- Commands go to `band3/<id>/<entity>/set` (Home Assistant's own buttons and controls send
  them there), and band3 only takes them while it's connected: one sent while band3 is closed
  or reconnecting is gone, not run later.
- band3 ignores a **retained** command: the broker would replay it at every connection, so a
  retained `pause` would otherwise pause every song from then on. The log says where to clear
  it.
- If the broker refuses band3's subscription (an ACL), Last command says `commands: refused by
  the broker` and the sensors carry on.
- With `ha_commands` off, band3 subscribes to nothing.
- Two band3s on one PC (a test copy beside the usual one) share the device, so both take each
  command.

### Home Assistant connection

| `ha_state` | |
|---|---|
| `off` | no MQTT broker set |
| `connecting` | connecting to the broker |
| `connected` | connected; the entities are up to date |
| `retrying in N s` | the broker couldn't be reached or the connection dropped; band3 tries again at once, then 5, 10, 20 and 40 s apart, then every 60 s. Only a connection that lasted a minute starts these over, so a broker that keeps taking band3 and dropping it (another client with its id, an ACL) is retried ever more slowly too |
| `refused: <reason>` | the broker turned band3 away for a reason only a settings change mends (`bad user name or password`, `not authorized`); band3 doesn't try again until it restarts |

The [test harness](test-harness.md)'s `state` has `ha_state` too, unless it's `off`. The log's
`ha:` lines give each distinct error once, not on every retry.

**Webhook:** each POST has 2 s and isn't retried (a late "playing" is worse than none). A
failure (no answer, or a status other than 2xx) is logged once per distinct error
(`ha: webhook: HTTP 404`).

## Scrobbling

- band3 keeps the Last.fm session it's given in `band3.toml` (`lastfm_session`, with
  `lastfm_user`). Signing in or out in game takes effect at once. With Last.fm on and no
  session at all (`band3.toml` edited by hand), band3 opens the browser by itself at the next
  start.
- A song counts from its start to its end, so one quit early doesn't.
- Listens that couldn't be sent are tried again a minute later, then at longer intervals,
  only while band3 runs. The log's lines read like `Scrobbling: scrobbled 1 song to Last.fm`.
- Builds get band3's Last.fm API key at configure time (`-DBAND3_LASTFM_API_KEY=...
  -DBAND3_LASTFM_API_SECRET=...`, see [Building](../building.md#lastfm-api-key)). A session
  belongs to the API account it was made with, which is why changing `lastfm_api_key` means
  signing in again.

## Web server

- The log says where to open the page: `Web server: listening on 0.0.0.0:21070, open
  http://192.168.1.20:21070/`. `http_qr_code` is `[http] qr_code` in `band3_config.ini`.
- Requests wait for the game's next frame, and get a 503 if it doesn't come within 5 s.
- Files at `game:\` are found as the game finds them: the user data root's `game` folder
  ([Folders](../settings.md#folders)) first, then the game data root.
- `http_allow_cors` adds `Access-Control-Allow-Origin: *`.

### Web API

RB3Enhanced's endpoints:

| Endpoint | |
|---|---|
| `/` | the page; an `rb3e_index.html` at `game:\` replaces band3's |
| `/list_songs` | every song, as `[shortname]` sections of `shortname=`, `title=`, `artist=`, `album=` and `origin=` lines |
| `/song_<id>` | one song's lines, by song ID |
| `/jump?shortname=<name>` | selects the song in the Music Library: 409 when it isn't open, 404 for a shortname no song has |
| `/execute?script=<dta>` | runs a DTA script, only with `http_allow_scripts` on (anyone on the network could run any script, so it's off by default), e.g. `{print_debug {rb3e_get_song_name 1009}}` |
| `/jsonrpc` | `discordrp.json` at `game:\`, which Rock Band 3 Deluxe writes for Discord presence tools |

band3's own, which RB3E doesn't have:

| Endpoint | |
|---|---|
| `/song_details` | every listed song's `genre` (as the Music Library names it), `year`, `length_ms`, `vocal_parts`, `origin` (the game it came from, as `/list_songs` gives it) and `tiers`, the difficulty of each part it has (`band`, `guitar`, `bass`, `drum`, `vocals`, `keys`, `real_guitar`, `real_bass`, `real_keys`) from 0 (Warmup) to 6 (Impossible), as JSON by shortname |
| `/library/duplicates` | the [duplicate songs](../integrations.md#duplicate-songs) as JSON: `reading` (the packages are being read; ask again), `read` and `total` packages, `unreadable` (packages whose songs.dta couldn't be read), `game` (the game's own songs were compared; false while it's busy, and just after it starts, until it has loaded them) and `groups`, each a `kind` (`same_file`, `song_id`, `shortname` or `similar`), its `key` and its `copies`: `shortname`, `song_id`, `title`, `artist`, `file` (the package; empty for the game's own songs), `songs_in_file`, `size`, `in_use` and `differs` (a copy band3 left out that isn't the size of the one it loads); and `set_aside`, each a `file` and `next_launch` (not done yet) |
| `POST /library/set_aside` | sets a package aside at the next launch: `{"file": "<path>"}`, one of the report's with one song or a copy band3 left out, or `{"left_out": true}` for every such copy left out (but those of another size); 409 for anything else |
| `POST /library/put_back` | `{"file": "<path>"}`, one of the report's `set_aside`: cancels it if it's waiting for the next launch, or renames it back |
| `/status` | what the game is doing, as JSON: `screen`, `in_library` (the Music Library is open, so `/jump` can select), `ha_state` (the [Home Assistant](#home-assistant-connection) connection) and `playing`, during a song its `shortname`, `title`, `artist`, `score`, `position_ms` (null until the song starts) and `length_ms`, else null |
| `/album_art?shortname=<name>` | the song's album art as a JPEG, read as the game reads it for the Music Library (from the ARK, or a loose file that replaces it); 404 when the song has none, or no song has that shortname |
| `/rv/search?text=<text>&page=<n>` | a page of 25 of [RhythmVerse](https://rhythmverse.co)'s Rock Band 3 (Xbox) songs matching the text, or its newest without, as JSON (`total`, `page`, `page_size`, `songs`). Each song has its `file_id`, details, `tiers` (as `/song_details`), `song_id`, `download` (band3 can download it), `downloaded` (its file is in the content folders), `in_library` (null while the game is busy) and `update` (`available`, `pending` or empty). Optional: `sort=` `newest`, `updated`, `downloads`, `title`, `artist` or `length`; `downloadable=1`; `has=` parts (`keys`, `real_guitar`...); `harmonies=1`; `genre=metal,rock`; `decade=1990,2000`; `cap=<part>:<tier>` for a part's difficulty at most. 400 for a search RhythmVerse turns down (text under 3 characters), with its reason |
| `POST /rv/download` | downloads `{"file_id": "<id>"}` from a search into the songs folder, or with `"update": true` the newer version of one band3 downloaded: 404 for a song no search has found, 409 for one RhythmVerse doesn't host, or has nothing newer of |
| `/rv/downloads` | this session's downloads as JSON: the `folder` they go to, and each one's `state` (`queued`, `downloading`, `done`, `failed`), `received`, `total`, `error`, `song_id`, `update` and `in_library` |
| `/rv/updates` | newer versions on RhythmVerse of the songs band3 downloaded, as JSON: `checking` (a check is running), `checked` (when the last one finished, in seconds since 1970; 0 for never), `error` (why the last one failed), `downloads` (how many songs band3 has downloaded) and `updates`, songs as `/rv/search` gives them, with `update` `available`, or `pending` once downloaded |
| `POST /rv/check` | checks RhythmVerse for those updates now (send `{}` as JSON); `/rv/updates` says when it's done |
| `/history/summary` | [score history](../integrations.md#score-history)'s played songs as JSON: `songs` by shortname, each with `plays`, `last` (seconds since 1970) and `parts` by `<part>:<difficulty>` (`real_drum:3`), each with `plays`, `last`, `best_score`, `best_stars` (6 is gold) and `best_pct`, the bests from runs that count (0 when none does). `{"enabled": false}` with `score_history` off, as for all three |
| `/history/runs?shortname=<name>` | that song's runs, newest first, as JSON (`runs`): each with `t`, `shortname`, `song_id`, `title`, `artist`, `part`, `diff` (0 easy to 3 expert), `score`, `stars`, `pct`, `streak`, `od_deploys`, `solo_pct` and `unison` (when the part has them), `band_size`, `speed` (percent), `modifiers`, `autoplay` (harness runs only), `shared_part` (players shared a part), `head_to_head` (`score_duel` or `tug_of_war`) with `h2h_result` (`won`, `lost` or `draw`) and `counts` (toward bests). Optional: `part=`, `diff=` |
| `/history/recent?limit=<n>` | the last runs across all songs, newest first, as `/history/runs` gives them (50 by default, 500 at most) |

### Karaoke and live endpoints

Served only on your network, for `/karaoke` and other pages:

| Endpoint | |
|---|---|
| `/game_asset/texture?path=` | a texture the game keeps as a file of its own (a `.png_xbox` or `.bmp_xbox` under `ui/` or `dx/`, such as `ui/image/gen/dx_blank_album_art_keep.png_xbox`) as a PNG; 404 for any other path or a format band3 doesn't decode |
| `/game_asset/font?name=` | a font in `ui/resource/fonts/gen/` (`pentatonic`, `pentatonic_bold`, `gangly`...): `{"cell": [w, h], "texture": [w, h], "base_kerning", "monospace", "glyphs": {"<character code>": [u, v, width, advance]}, "kerning": [[left, right, kerning]]}`; a glyph is at (u × texture width, v × texture height), width × cell width across and the cell's height down; widths, advances and kerning are in cell widths |
| `/game_asset/font.png?name=` | that font's texture: white, the glyphs in its alpha |
| `/game_asset/milo_texture?milo=&name=` | a texture inside one of the game's UI milos (`milo` a `.milo_xbox` under `ui/`, such as `ui/track/gen/track_shared.milo_xbox`; `name` the file its Tex records, such as `lyrics_bg_blue.png`) as a PNG; 404 for any other milo or name, a texture that isn't there, or a format band3 doesn't decode (the menus' BC5 normal maps); 503 while the game is busy |
| `/lyrics?shortname=` | the song's lyrics from its MIDI file: `{"shortname", "parts": [{"part": "lead" \| "harm1" \| "harm2" \| "harm3", "lines": [{"start_ms", "end_ms", "overdrive", "syllables": [{"start_ms", "end_ms", "text", "join", "spoken"}]}]}]}` (`overdrive`: an overdrive phrase covers the line, PART VOCALS' for the lead, HARM1's for the harmonies); 404 for a song without vocals, 503 while the game is busy |
| `/live/events` | server-sent events: `state` (`screen`, `in_game`, `paused`, `song` {`shortname`, `title`, `artist`, `length_ms`} or null, `vocals` `none` \| `lead` \| `harmonies`, `band`: four slots, each null or {`part` (as `/song_details` names parts), `difficulty` as the game gives it, 0 easy to 3 expert}) whenever it changes, and `clock` (`song_ms`, the game's song clock; `score`, the band's) four times a second during a song. Four streams at once: a fifth takes the place of the one open longest (a device asleep can keep its connection open), which gets `evicted` and stops; its page offers a tap to follow the game again |

### Party queue endpoints

`src/Party` has the queue. `party_queue` (whose turn, sign-ups), `menu_lock` (what the
instruments may press), `autopilot` (starting a song) and `party_api` (the pages' JSON), with `party_screen` (what the game's screen shows), are apart
from the game and unit tested; `party` and `party_input` join them to it. The input filter is in
the game's `XInputGetState` (`src/Hooks/input_lock.cpp`), before band3 adds presses of its own,
and in the pro instruments' data (`src/Hooks/pro_instruments.cpp`). `party_band` reads who's in the
band and what each player's overshell panel is asking, once a frame, so the filter can go by
player. It also takes players out (`OvershellSlot::RemoveUser`), and answers
`Game::OvershellSetPaused` with no while the only panels asking are those of players who aren't in
the song yet. No Fail is `MetaPerformer::IsNoFailActive`'s answer, in `head_to_head.cpp`'s hook.
The queue screen's preview is the game's own `SongPreview`, given the next song
(`src/Hooks/queue_preview.cpp`), with the final mix low-passed (`src/Audio/mix_low_pass.h`).

| Request | Answer |
|---|---|
| `/party`, `/host`, `/board` | the guests', the host's and a TV's page; `/` is the guests' while `party_queue` is on, and `/library` always the song browser |
| `POST /party/api` `{"do": ..., "me": ..., "host": ...}` | `{"ok", "error", "token", "state"}`. `me` and `host` are the tokens `join` and `login` gave. `src/Party/party_api.cpp` has each `do`; the ones starting `host_` need the host's token |
| `/party/songs` | the songs as short rows: shortname, title, artist, genre, year, seconds, and the tiers of guitar, bass, drums, keys, vocals and the two harmonies (-1 without) |
| `/party/qr.svg` | the guests' page's address as a QR code |

These are 404 with `party_queue` off. With it on, `/jump`, `/execute`, `/rv/download`,
`/rv/check`, `/library/set_aside` and `/library/put_back` answer only this PC.

`tools/party_preview.py` serves the pages without the game, over `tools/party_sim`: the real
queue with a pretend game that plays through its songs. The host PIN there is 1234.

### Working on the page

The page is `web/library.html`, which band3 builds in. `python tools/web_preview.py` serves it
without the game at http://127.0.0.1:21080/, with songs read from the game data, and reads it on
every request, so edits show on a refresh.

- **Select** can't work there, and `--status` (`menu`, `library` or `playing`) sets what
  `/status` says.
- RhythmVerse downloads and updates are made up, as is the score history.
- `--bot` answers as band3-bot does, to see the page as a song-request bot serves it.
- It serves `/karaoke` over a made-up show (`--karaoke-song <shortname>` for a song's own
  lyrics, `--vocals harmonies`).

### Score history, duplicates and RhythmVerse

- `score_history.jsonl` holds one run a line. The test harness never writes to it: a harness
  session keeps its runs, autoplay ones included, in `test_score_history`'s file if one is set
  (`tools/score_history_check.py`).
- **Duplicates** reads each package's `songs.dta`, and keeps what it read in
  `band3_package_songs.json` in the user data root, so later reads cover only new and changed
  packages. A package's content ID hashes its header and, through it, its contents, which is
  why band3 loads only the first copy of a **Same file** group. **Same artist and title**
  compares letters and digits only. Until the next start, a file to be set aside is marked by a
  `<name>.setaside-next` beside it.
- RhythmVerse's update check runs half a minute after band3 starts (at most every 12 hours). An
  update downloads beside the old file as `<name>.pending` and replaces it at band3's next
  start, keeping the old one as `<name>.replaced`. `http_rhythmverse` is `[http] rhythmverse`
  in `band3_config.ini`.
- What band3 downloaded is in `rhythmverse.json` in the download folder. While that can't be
  read (a network drive that isn't up yet), band3 leaves it as it is and keeps the session's
  downloads to add to it once it can.

## Song requests

- Unpaired, band3 looks for bots with a UDP broadcast on port 21072 at launch, every 5 minutes,
  and while the settings show the **Request bot** row.
- Paired, band3 asks the bot for new requests when it starts and then every minute while the
  game runs. If the paired address stops answering, it broadcasts for the bot and takes its new
  address if it answers from one.
- When RhythmVerse doesn't answer as a request is looked up, the request stays queued and is
  looked up again after half a minute, then after longer each time, up to 30 minutes.
- With `requests_share_library` on, the song list goes to the bot when it changes, at most
  every 5 minutes and never during a song.
- Pairing sets `requests_server`, `requests_token` and `requests_bot_id` in `band3.toml`; the
  token is never shown or logged. `requests_game_id` is this PC's ID for the bot, made once.
- `tools/requests_bot_mock.py` stands in for band3-bot.

## Online play

### The game's network thread

Quazal, the game's network library, runs a thread of its own whenever the game is logged in to
GoCentral or online. It posts one overlapped receive and one send at a time, and sleeps in
`WSAWaitForMultipleEvents` until either is done, 10 ms at most (`src/Hooks/net_calls.cpp`).
Until 2026-12-30 it never slept, for two reasons:

- **The game's `WSAGetLastError` was Windows'.** The game's functions are weak symbols, so one
  named exactly like a function band3 links from Windows is replaced by it without a word from
  the linker. After posting a receive the game asked for the error, got a leftover pointer in
  place of `WSA_IO_PENDING`, took the receive as failed and posted another at once, about
  270,000 times a second. That used a whole CPU core and kept the game's memory lock busy, so
  opening the Music Library with 6,000 songs froze for 5 seconds (0.2 s with the fix). Its
  `WSAStartup` had the same trouble, which was the two "write of guest 0x00000000" faults in
  every log at boot. The names are now `rb3_WSAGetLastError`, `rb3_WSAStartup` and
  `rb3_WSARecvFrom` in `band3_functions.toml`. A game function must never have a Windows or C
  library function's exact name: give it the `rb3_` prefix.
- **The SDK's wait was for all the events, not any.** rexglue v0.16.1 passes `wait_all` to the
  kernel as the wait type, where 0 means all of them, so datagrams came in and the thread slept
  on. band3 makes that wait through `NtWaitForMultipleObjectsEx` itself.

### Xbox Live's text check

Before a name goes to GoCentral the game has Xbox Live check it (`XStringVerify`): a battle's name
and description, and the names of bands, characters and setlists. The SDK doesn't serve that
message (`Unimplemented XLIVEBASE message ... msg=0005000C`), so until 2026-12-30 creating a battle
ended in "An unknown error occurred", and band names, characters and shared setlists never reached
the server. `src/Hooks/string_verify.cpp` passes every text, as RB3Enhanced's PR #65 does, and logs
`Live text check: 2 text(s) -> 0`. What a server allows is up to its own `profanity_list`.

### Port mapping

band3 asks the router to forward `liveless_port` with PCP, then NAT-PMP, then UPnP, as
RB3Enhanced does, but only while the game is online.

- **At start** band3 only asks the router its public address, which maps nothing (NAT-PMP's
  external address request, or UPnP's GetExternalIPAddress), so Discord's Ask to Join can hand
  it out from the menus. PCP has no such question; a router that speaks only PCP says its
  address when the game goes online and the port is mapped, and band3 keeps it from then on.
- **Going online** (Play Online, or a join taking the game online) maps the port. The
  mapping lasts an hour and is renewed every half hour while the game stays online.
- **Leaving online** (Online Options > Play Locally, or every player dropping out) deletes
  the mapping a few seconds after the game closes its online socket. Joining a game closes it
  and opens it again at once, which keeps the mapping. Going online again maps it again.
- **Closing band3** deletes it too.
- After a crash, a mapping can linger until it lapses (an hour at most), or, on a router that
  only maps for good, until band3 next goes online and maps it. band3 leaves alone a mapping of
  the port to another PC or program, and logs whose it is.
- A router that reports a private public address (192.168.x, 100.64-127.x: it's behind
  another router) still gets the mapping, but band3 doesn't hand out that address.

The public address band3 hands out comes from, in order: `liveless_external_ip`, the Rooms
server, the router (asked at start, or told as the port was mapped), then this PC's local
address.

The log's `port mapping:` lines, e.g.:

```
port mapping: the router's public address is 203.0.113.5 (asked by NAT-PMP); UDP 9103 stays closed until the game goes online
port mapping: UDP 9103 mapped by PCP, public address 203.0.113.5, for 3600 s
port mapping: UDP 9103 unmapped (PCP)
```

or `not mapped:` and why.

Two band3s on one PC can play each other with a second `liveless_port`, as
[`tests/game/liveless.b3t`](../../tests/game/liveless.b3t) does.

### Rooms

- If the connection drops, band3 reconnects 5 s later, then 10, 30 and 60 s apart. It doesn't
  retry a refused login.
- band3-rooms checks each login against its own name (`ROOMS_ADDRESS`): each game signs its
  login with the server name it was given, and the server turns away a login signed for
  another.
- While there's no code, the menu says what the connection is doing (**CONNECTING...**,
  **RECONNECTING IN 10 S**) or what went wrong. **CHECK PORT** only shows once online, with a
  server that checks ports.
- The join banner reads "Asking for HOST0001...", then "Joining host...", or "Going online to
  join..." first when band3 takes the game online. The host's game shows "Waiting for
  online players..." until the player who joined picks Choose Songs too. B in the menu goes back
  to the pause menu if you came from it; the game reads no buttons while the menu is open.

#### Rooms port check

Each time the game goes online, once the router has been asked to open the port (up to 10 s,
so the check doesn't find it closed before the router has opened it), band3 asks the server to
send one test datagram to the public address on `liveless_port`. The datagram has 3 s to
arrive. The server takes one check a game every 30 s, so **CHECK PORT** sooner waits (the menu
says how long). The check only goes to the address the game connected to the server from,
never anywhere else, and band3 keeps the datagram from the game.

| Line | |
|---|---|
| `Port 9103: checked once you're online` | not checked yet: it is when you go online |
| `Port 9103: opening it on the router...` | just online: band3 is asking the router to forward the port, and checks once it has (or 10 s on) |
| `Port 9103: checking...` | the server was asked; the datagram has 3 s to arrive |
| `Port 9103: open` | it arrived: friends elsewhere can reach your game |
| `Port 9103: closed` | it didn't. A banner says so too: "Friends can't reach you: UDP 9103 is closed. Forward it on your router." |
| `Port 9103: this server can't check it` | the server isn't band3-rooms, or is an older one (RBEnhanced's has no check): band3 doesn't ask |

The log's `rooms:` lines say each check and its result (`rooms: UDP port 9103 is open: the
server's datagram came in 41 ms`), and follow the connection: logging in, with the code and
public address, and what each join did.

#### Rooms errors

✓: band3 connects again by itself.

| Error | | |
|---|---|---|
| `no liveless_rooms_server set` | no server is entered: set **Rooms server** and restart | |
| `no IPv4 address for <server>` | `liveless_rooms_server` didn't resolve: check it and the PC's connection | ✓ |
| `no answer from <server>`, `<server> refused the connection` | nothing is taking connections at that address (port 19532 unless it has `:port`), or a firewall is in the way | ✓ |
| `the server turned the connection away` | the server isn't taking this client | |
| `login refused: check that liveless_rooms_server matches the server's address, and username` | the server closed the connection before giving a code. It checks the login against its own name, so `liveless_rooms_server` must be that name as the server knows it (not, say, its IP address): fix the setting and restart | |
| `the server closed the connection` | the connection went after logging in; the code may change | ✓ |
| `the server stopped answering` | the server sent nothing for 30 s | ✓ |
| `bad data from the server` | the server sent something band3 can't read. Before logging in, the address isn't a Rooms server | ✓ after logging in |
| `not logged in to the Rooms server` | a join before the code came, or after the connection went | |
| `the game isn't online yet: Play Online first` | a join while the game is offline: before Play Online, or after leaving it | |
| `a code is 1-8 letters and digits` | the code is empty, longer than eight characters, or contains something other than ASCII letters and digits | |
| `no game with code <code>` | no one is logged in with that code: check it with the host, whose game must be running with Rooms on | |
| `join denied (reason <n>)` | the server turned the join away for a reason band3 doesn't know | |
| `the server gave no address for <user>` | the server found the host but gave no address to reach them at | |
| `go online first: the check is of the port the game plays on` | **CHECK PORT** before going online, or after leaving it | |
| `checked a moment ago: try again in <n> s` | **CHECK PORT** within 30 s of the last check, which the server would ignore | |

### Ask to Join

- Ask to Join shows while the game is in the menus (not during a song), with room in the band,
  and band3 knows a public address: `liveless_external_ip`, the address the router told band3
  as it started, or the one a Rooms server saw.
- The **Join Request** box is drawn in the pause menu's look, over the pause menu or the
  settings if they're open. One request shows at a time; each goes after 30 s unanswered, as
  Discord's do. A song starting turns down any request waiting. The d-pad moves between the
  choices, and the game reads no buttons while a request is showing.
- **Accept** goes online as **Play Online** in the overshell does (a "Going online..."
  banner), then tells Discord yes, and the friend's band3 joins ("Stagehand is joining"). With
  Rock Band 3 Deluxe its rule for going online applies (the standard four slots); if the game
  doesn't go online within 30 s, the request is turned down and a banner says why.
- The banners need no answer: they sit at the top of the screen without darkening the game or
  taking the controller, two at most, for a few seconds (errors, in orange, for longer).
- The joining game shows "Joining a Discord friend's game...". It joins over the local network
  when both share a public address, else over the internet.
- The log's `Discord:` lines follow each request and join.
- `discord_join` stays off by default until a join between two real Discord accounts has been
  seen to work; so far it has only been run against a stand-in for Discord on one PC.

### LAN Play

Stages 1 and 2 of LAN Play (the design: `docs/superpowers/specs/2026-11-18-lan-play-design.md`):
finding a band3 game on the network and joining it, and a guest listening to its host's
speakers with its song following the host's clock. The join is Liveless' own
(`liveless_join::Join(address, liveless_port, "lan")`, the path Rooms and Discord use), so
a host needs nothing but to be online. The protocol is `src/Net/lan_play_protocol.*` (pure,
unit-tested in `tests/lan_play_protocol_test.cpp`), the sockets and the thread
`src/Net/lan_play.*`, and the game's side `src/Hooks/lan_play.cpp`. It starts and stops
with Liveless (`online::Start`/`Stop`).

**The announcement**, UDP to port 9110 (`kDiscoveryPort`, shared with `SO_REUSEADDR`, so
every band3 on a PC hears each broadcast; the same everywhere, whatever `liveless_port`
is). Integers big-endian, strings a length byte then the bytes, no NUL:

| Field | Size | |
|---|---|---|
| magic | 4 | `B3LN` (0x42334C4E) |
| version | 1 | 1; a higher one is refused, as its fields may mean something else |
| session | 8 | random per band3 run, so two games on one PC (one address) are told apart and a game drops its own announcement heard back |
| liveless_port | 2 | where a join goes |
| clock_port | 2 | the host's clock socket, an ephemeral port (carried for stage 2) |
| players, max_players | 1, 1 | the band's count and size |
| name | 1 + up to 15 | player 1's profile |
| build | 1 + up to 47 | the band3 build tag |

Bytes after `build` are ignored, so a later version can append fields. Encoding cuts a long
name on a UTF-8 boundary; decoding refuses a longer one. The list shows names with control
characters dropped and each byte of broken UTF-8 as `?`.

**Who announces**, once a second, only when all of these hold (`WhyNotAnnouncing`; the log's
`lan: not announcing this game:` says which doesn't):

- `lan_play_announce` is on, and the game is online (its Liveless socket is open);
- no song is playing, and the band has room;
- the game hasn't joined another's band: from a join band3 saw it make (the LAN list, a Rooms
  code, Discord, the search's `liveless_connect`) until the game leaves online (3 s with
  its socket closed; joining closes it and opens it at once). A join waiting for the game
  to go online is forgotten after 40 s, and one the host turned away
  (`JoinResultMsg` with an error) at once;
- some network has a private address (below).

**The private-address rule.** Announcements go only to private networks: 10/8, 172.16/12,
192.168/16, 100.64/10 (carrier-grade NAT, which Tailscale and the like use), and 127/8 for
games on one PC. Where `net::LocalInterfaces` lists interfaces (Linux), each up interface
with a private address gets its broadcast address, plus 255.255.255.255 when the default
route's address is private; a network with a public address gets nothing, so a name isn't
broadcast there. Windows lists no interfaces, so there it's 255.255.255.255 by the default
route, again only when that address is private.

**Listening and the list.** The thread keeps a `HostList`: one entry per session (a later
announcement replaces the earlier, address included), at most 32, sorted by name, and an
entry is gone 3 s after its last announcement. Both sockets are bound to every interface,
so a datagram from an address that isn't private (`AcceptDatagram`: the rule below, 127/8
included, and a port other than 0) is dropped before it's read: on 9110 so the internet
can't put a game on the list, on the clock socket so it can't use its replies, 4.5 times
a request's size, to flood someone. Datagrams on 9110 that aren't announcements, or come
from such an address, are logged at most once a minute per sender. If another program holds the port without
sharing it, LAN Play is off for that run (`lan::Status::error`, the log's `lan: LAN Play is
off:`, and the LAN list says so).

**In the game.** The Rooms menu's **LAN GAMES** (`Launcher/ui/rooms_screen.*`) lists
`lan::Status::hosts` and calls `lan::Join(session)`; it's in the menu whenever `liveless`
is on, with `liveless_rooms` off the menu has only LAN items. A line atop the list
(`LanShownLine`, `online_model.*`) says whether this game is announced, under
`lan::Status::name`, or why not, from `lan::Status::unannounced` (`WhyUnannounced`, the
kind behind `WhyNotAnnouncing`'s log words). The overshell's Invite
Friends (the `PlatformMgr::ShowFriendsUI` hook) opens the menu while Rooms is on or LAN Play
runs; otherwise it's RB3's own. Its banners are titled "LAN
Play".

**The overshell's LAN Play** is the main way in. `src/Hooks/overshell_pc_menu.cpp`, the
PC Menu's hooks, also puts `overshell_band3_lan_play` into each player's options as the
script hands them to `options.lst` (`UIList::OnSetData`), right below Play Online
(`overshell_register_online` or Deluxe's `go_`/`live_` tokens) or, online, Online Options
(`overshell_online_options` and the same), and only while `liveless` is on and
`lan::Running()`; not in practice or a song's options, which have neither, and never twice
(`overshell_lan_play::LanPlayIndex`, `src/Game/overshell_lan_play.*`, unit-tested in
`tests/overshell_lan_play_test.cpp`). Its label is the locale fallback's "LAN Play"
(`Locale::Localize`, `src/Hooks/modifiers.cpp`). Picking it is answered before the
script's `SELECT_MSG` (`OvershellSlot::OnMsg(UIComponentSelectMsg)`): the select cue, and
a request the in-game dialog takes on the UI thread (`PollOnline`), which takes the game
online if it isn't (`online::GoOnline`, which waits for the game thread, so it can't run in
the hook) and opens the Rooms menu on LAN GAMES (`RoomsScreen::ShowLan`), whose Back
closes it. Until the game is online, for up to 30 s, the top line says "Going online...".
With `lan_play_announce` off it still opens the list and joins; the line says the game
isn't shown. A game that joined from the list is a LAN guest (`lan::IsLanGuest`) until it leaves
that band. With `lan_guest_audio` off (the default) a LAN guest listens to its host while
the host answers its clock requests (below): it's muted (`lan::MuteGuest`: the
`XAudioSubmitRenderDriverFrame` hook scales its mix by 0 after band3's volume, so the CRT
copy and the meter read silent too, logged as it starts and ends) and follows its host's
song clock.

**Listening, and when it stops** (`WhyNotListening`, in `lan_play_protocol.*`). A LAN
guest without `lan_guest_audio`, whose host announced a clock port, listens only with a
clock reply in the last 5 s (`kHostQuietUs`), and not for a song whose first jump the
follower refused. Otherwise it's as in stage 1: unmuted, `lan::Correction()` 0, its own
song clock. So before the first reply, and 5 s after a host quits, drops off the network
or has its clock port blocked, the guest's sound is back. The service thread checks it
each pass of its loop (at least every 100 ms), on each reply and each song frame, and
logs each change of reason once: `lan: listening to the host: ...` or
`lan: <reason>: not following the host, playing this game's own sound`, the reasons being
`this game isn't a LAN guest`, `lan_guest_audio is on`, `the host announced no clock
port`, `no clock reply from the host yet`, `no clock reply from the host for 5 s` and
`the host's song is <s> s away`. That last is the follower's: a song's first jump over
2 s (`Follower::kLanGuestMaxFirstJumpMs`; a real start skew is tens of ms) is another
song's clock (a guest dropped from the band whose old host plays on, say), so the
follower makes no jump at all for the rest of that song (`Follower::RefusedMs`), and the
next song starts over. A guest dropped from the band while its host stays in the menus
still hears the host answer, so it stays muted there until it leaves online.

**The clock channel** (stage 2). A LAN guest with
`lan_guest_audio` off sends its host's clock socket (`clock_port`, from the announcement it
joined by) a request 10 times a second; every game answers every request from a private
address, so any game can be a host. Same magic rules as the announcement, `B3LC`
(0x42334C43):

| Packet | Fields after magic, version (1) and kind |
|---|---|
| request (kind 1) | `t0` i64: the guest's send time |
| reply (kind 2) | `t0` (the request's), `t1` (host received), `t2` (host replied), `host_us` i64; `song_ms`, `audio_lag_ms` f64 (IEEE bits, big-endian); `playing` u8 |

Times are each PC's monotonic clock in µs. A reply is refused if its `song_ms` or
`audio_lag_ms` isn't finite or is past ±10^7 ms or ±1000 ms (`kMaxSongMs`,
`kMaxAudioLagMs`), and it counts only from the host asked and for a request sent under a
second before (`ReplyInTime`: `t0 <= received`, `received - t0 < 1 s`, compared without a
subtraction a forged `t0` could overflow). `ClockEstimate::Add` drops a sample whose
differences or sum don't fit in 64 bits, or whose round trip is under 0 or over 1 s, and
the `Follower` holds its correction on any time that isn't finite, so nothing from the
network reaches the game's song time as a NaN. The song time is in the audio's domain: the hook
on `DeJitter::NewMs` (Game::Poll's call only, `this` = GamePanel's `mDeJitter`) takes its
input on entry less `Game::GetSongToTaskMgrMs` (ProfileMgr +0x5C − +0x24), and the audio
lag is −(+0x5C + +0x58); see the design's stage 0 findings. "Playing" is a song not paused
whose audio has started (that time ≥ 0); a host whose song frames stopped for 250 ms
answers not playing. The guest's `ClockEstimate` and `Follower` (`src/Net/lan_clock.*`,
slew 1%, a jump once the error has been over 50 ms for 150 ms, the song's first jump at
once) run each frame of its song on the time as the game has it, and the hook adds
`lan::Correction()` to the de-jitter's output (rounded to a float, as the game's own
return), not its input, so the follower keeps seeing the uncorrected time. The correction
is held through a pause and while the host's time is stale (2 s with no reply), and not
applied while the guest isn't listening (5 s with none: above). Each jump
after the first logs `lan: song clock jumped <ms> ms at song time <ms> ms`, any game's song
clock standing still for 300 ms or more (an audio device stall) logs `lan: the song clock
stood still for <ms> ms`, and each song ends with
`lan: song clock worst <ms> ms, <n> jumps, rtt <us> us, start skew <ms> ms`, the worst being
the largest one-second mean of the error after the first jump. With the test harness on,
`BAND3_TEST_LAN_DRIFT_PPM=<n>` runs that game's song clock n ppm fast from each song's
audio start (added to both what the follower sees and the game's output), which one PC's
two games can't otherwise show (`lan_play_song.py --drift-ppm`).

**Harness.** [`lan_hosts` and `lan_join <name>`](test-harness.md), and the
`lan` object in `state` (`announcing`, `hosts` (a count), `lan_guest`, `joined_other`,
`muted` (`lan::MuteGuest`), and on a LAN guest `clock`), which is there only while LAN Play
runs. `clock` is `{"following":false,"why_not":<reason>}` while the guest isn't listening
(`lan_guest_audio`, a quiet host: the reasons above); otherwise `offset_us` and `rtt_us`
(`ClockEstimate`'s, null under 4 replies), `error_ms` (the last second's mean of the
follower's error) and `worst_ms` (the song's largest), `jumps`, `stale`, `playing` (the
last frame followed), `correction_ms` (what's added) and `start_skew_ms` (the
guest's song minus its target at the song's first jump). `lan_play_song.py --clock`
samples it each second into `out/lan_clock_<name>.csv`.
`python tools/lan_play_song.py` is the end-to-end check, with no server: two games on
harness ports 21291 and 21292 (the second with `--liveless_port=9203`) go online, the guest
hears the host through `lan_hosts`, `lan_join`s it, and both play a song on autoplay with
`tests/game/lan_play_host.b3t` and `lan_play_join.b3t`; it fails unless the band's score is
the same on both and `state.lan.lan_guest` is true on the guest. Logs are
`out/lan_play_song_{host,guest}.log`. It needs this PC to have a private address on its
default route. `--host-quits` checks the host leaving instead: once the guest has
followed the host's song for 20 s (`clock.following` and `muted`), it quits the host's
game, and fails unless the guest's `clock.following` and `muted` are false within 6.5 s
and, if its song still plays, its mix peak is above 0 after that; then it quits the guest.
Every script and command it runs has a timeout.

### A player leaving mid-song

A game that joined another's band crashed about 5 s after the host's game closed mid-song
(LAN Play, Rooms or Discord alike): an access violation in `Hmx::Object::Release`, from a
gem hit's script. It was Rock Band 3 Deluxe's, and a console with RB3Enhanced crashes the
same way. Deluxe's `color_me_milo_lite` (`dx_track_texture_funcs.dta`) leaves the global
`$player` on the last player it colors as a song starts, in a joined game often the host's;
the note callbacks' `hit` handler (`dx_create_instrument_callback`,
`dx_track_callbacks.dta`) reads `{{$player get_user} get_difficulty_sym}` where it means its
own `[player]`. A variable holding an object is a bare pointer, so when Quazal tears down the
host's session and the game removes the host's players (`Band::RemoveUser`, on the game
thread, as it should), the local player's next hit reads the freed player. Deluxe fixed it on
2026-11-18 (its 8ff6040: `[player]`). For older Deluxe scripts, band3 makes the same change
in the parsed script before the first callback is made: in the `hit` handler of a
`{new Object ...}` from `dx_track_callbacks.dta`, each `$player` node becomes the handler's
own `[player]` (`src/Game/deluxe_own_player.*`, unit-tested in
`tests/deluxe_own_player_test.cpp`; the hook `src/Hooks/deluxe_own_player.cpp`, from the
`DataArray::Execute` hook). The log says so once a run: `Deluxe fix:
dx/track/callbacks/dx_track_callbacks.dta:<line>: the note callback's hit handler reads its
own [player] ...`. A newer Deluxe has no `$player` there and is left alone.
`lan_play_song.py --host-quits` checks it.

## RB3Enhanced compatibility

### Script functions

band3 gives the game's scripts these RB3Enhanced functions:

- `rb3e_get_song_name`, `rb3e_get_artist`, `rb3e_get_album`, `rb3e_get_genre` and
  `rb3e_get_origin`, each taking a song ID; `rb3e_get_song_count`.
- `rb3e_set_venue`, for this session (`forced_venue` keeps its value).
- `rb3e_local_ip`; `rb3e_api_version` (1, the RB3E API band3 follows); `rb3e_build_tag`
  (`built into band3 (API 1)`, which Deluxe's main menu shows after "RB3Enhanced");
  `rb3e_commit`; `rb3e_is_emulator` (1).
- `rb3e_send_event_string`.
- `rb3e_change_music_speed`, `rb3e_change_track_speed` and their `rb3e_get_` pairs (the
  `song_speed` and `track_speed` settings, for this session).
- `print_debug`, which logs its argument.
- API 1's queries, which read the song being played: `rb3e_get_track_count`,
  `rb3e_get_track_type` (takes a track index) and `rb3e_has_track_type` (a track type), and,
  for a track type and difficulty, `rb3e_get_game_gem_count`, then for a gem of that list
  `rb3e_get_game_gem_time_ms`, `rb3e_get_game_gem_time_tick` (a 5th argument of 1 gives when
  the gem's sustain ends) and `rb3e_get_game_gem_slots`. 22-fret pro guitar and bass find the
  17-fret track, as on RB3E. Outside a song they give -1, and `rb3e_has_track_type` 0.
- `rb3e_relaunch_game` starts band3 again with the same command line (a minimized test run
  stays minimized; the new one waits for this one to close) and closes this one.
- `rb3e_delete_songcache` deletes the song cache the game mounted (`songcache`, or Deluxe's
  `rbdxcache`, in the user data root) the next time band3 starts, since the game has it open,
  and the copy band3 keeps of it.

The game rewrites its song cache in place: the SDK truncates the file, then the game writes
it (4.5 MB for 4,232 songs), and nothing flushed it. Linux keeps new bytes up to 30 s before
writing them out, so a freeze 29 s after a rewrite (2026-11-27) left the cache 0 bytes. The
game can't read that and never writes it again, so every start scanned the whole library, 5
to 7 minutes. So band3 flushes the cache to disk once the game has written it
(`CacheXbox::ThreadWrite`). As the game mounts it (`CacheMgrXbox::MountAsync`), a whole cache
(one with songs, over the empty cache's 32 bytes) is copied to
`song_cache_backup/<profile>/<title ID>/<content type>/<file name>` in the user data root, and
one found missing or cut short gets that copy back, so the game scans only what changed
since, or else the empty cache a new profile starts with, so it scans once and writes it
again. Both are written to a temporary file, flushed and renamed over
(`src/Game/song_cache_files.cpp`).

The game saves its song cache after every content refresh that found new songs, in the Music
Library too, so once for each song downloaded there on its own. `src/Hooks/song_cache_memory.cpp`
keeps those saves out of the main heap: RB3 never frees a save's buffer (the whole cache, 4.6 MB
for 5200 songs), and measured the cache by writing it into memory first, which took 8 MB in one
piece for a cache over 4 MB. The two ran the heap out on 2026-12-23, and the game hung. The
`Memory (songs refreshed)` log line has the heaps after each refresh.

While logged in to GoCentral, the game also sends the server its song IDs after every refresh
(`RockCentral::SyncAvailableSongs`: `sids`, and `usids` for the songs with pro upgrades). RB3
grows those strings one ID at a time, copying the whole string each time, which froze the game
for 1 to 3 s with 6000 songs. `src/Hooks/song_sync.cpp` makes each string in one go
(`src/Game/song_id_list.cpp`); what's sent is the same, byte for byte.

With `http_allow_scripts` on, the web server's `/execute` runs them, e.g.
`{print_debug {rb3e_get_song_name 1009}}`.

Deluxe checks `rb3e_api_version` first and, if it isn't the version it expects, says at every
start that RB3Enhanced needs updating and leaves those features off.

### RB3E fixes

RB3E's fixes for the game's own bugs are always on
([src/Hooks/rb3e_fixes.cpp](../../src/Hooks/rb3e_fixes.cpp)):

- a 22-fret pro guitar no longer overruns a debug count of the frets hit, which RB3E blames
  for the old random 22-fret crashes;
- talkies (spoken vocal phrases) can't get stuck unhittable for a whole song from vocal energy
  values the game leaves unset;
- the venue's lighting cues from a song restarted or quit partway are dropped when the next
  song starts, instead of holding up its lights (and the Stage Kits');
- the venue's fog reaches Stage Kits the game doesn't see as a controller, such as Picos;
- the pause menu shows when a controller plays a part it isn't made for.

So are RB3E's script checks: `{set}` of something that isn't a variable or property, and
`{elem}` or `{set_elem}` of something that isn't an array or at an index outside it, give 0 and
log a warning once for the script line, where the game would read or write memory it
shouldn't.

band3 has one of its own beside them, also always on: the instrument trainers clear a lesson's
old notes off the track before replacing the list they point into
([src/Hooks/trainer_gems.cpp](../../src/Hooks/trainer_gems.cpp)), where the game does it the
other way round and reads freed memory.

Keys on guitar is always unlocked, as with RB3E: the overshell's part list offers keys to a
guitar without the career unlock. RB3E's other always-on patches are already in: the
8000-song limit, and the song blacklist, whose check TU5 itself no longer makes.

**Sort by Source:** the game only knows its own sources (Rock Band 3, 2 and 1, the Green Day
and LEGO games) and puts any other `game_origin` among them, under Newly or Previously
Acquired. With band3, each sorts under its own heading, in the order songs with it were first
sorted. `rb3_dlc` and `ugc_plus` songs stay where the game puts them. The Song Source filter
needs none of this: it lists every source either way.

### Scene objects and custom characters

[src/Hooks/milo_scene.cpp](../../src/Hooks/milo_scene.cpp) and
[custom_characters.cpp](../../src/Hooks/custom_characters.cpp).

- With `log_level = debug`, the log names each scene's folder once (`Scene objects: ...`), and
  each replaced object is logged as `Scene object: ...`. Objects saved little-endian (Guitar
  Hero 2 and older) are read too.
- Old meshes are those saved at revision 34.
- A custom character is named in the Characters list as its file is, after the other prefabs.
  The `char_hook.dta` script glTFMilo ships hides the parts of a character's outfit that a
  glTFMilo character replaces.
- A custom character's name must start with `prefab_`, as the game's prefabs do, and have only
  letters, digits, `_` and `-`, up to 63 of them. A name the game's prefabs already have is
  skipped, with a warning. Each one added is logged as `Custom character: <name>`.
- `names.txt`, then every `names_*.txt` in the folder by name, are read once the custom
  characters are added (`Custom character: <n> named by
  char/main/custom/characters/{names_gh2.txt, names_gh3.txt}`); the first name for a character
  wins. Lines that aren't a name, a tab and the text are
  skipped with a warning, and names of characters that weren't added are ignored. The names
  are the Locale::Localize hook's fallback (`src/Hooks/modifiers.cpp`), so a locale string for
  the prefab still wins. Parsing: `src/Game/custom_character_names_model.h`.
- Rock Band 3 Deluxe's Characters list loads portraits itself, which is why it needs its own
  copy at `char/prefab/images/gen/<name>_keep.bmp_xbox`.
- Each character's scene is loaded whole when it's on stage, into the game's memory.
- A headless character (its description hides the head) gets a head shape after
  `BandCharacter::DeformHead`, which shapes only an outfit with a `head.mesh` and so would leave
  the face the pooled BandCharacter last had. One with a `gen/<name>.lengths` gets its gender's
  neutral shape (`Headless character: given the <gender> neutral head shape`, once per gender).
  Every other one (Rock Band 3 Deluxe's whole-body prefabs, RB3Enhanced customs) gets the face
  its meshes were bound at: the outfit's objects are walked (`ObjDirItr<Hmx::Object>`, with
  subdirectories), the first mesh with `bone_head.mesh` and `bone_L-eye.mesh` (else
  `bone_L-lid.mesh`) in its bone list gives the eye's bind in the head's frame, and the nearest
  of the skeleton's rest and the two neutral shapes within 1.5 in is posed
  (`src/Game/head_shape_model.h`; `Headless character: <prefab> given the <shape> it was bound
  at (its eye <d> in from it, in <mesh>)`, once per prefab). Without such a mesh, or with a bind
  near none of them, it keeps the face it had, as on the Xbox 360.
- `gen/<name>.lengths` (parsing: `src/Game/custom_character_lengths_model.h`; written by
  `tools/gh2/lengths.py`) is read the first time the character is shaped, and set from the
  `CharIKScale::CaptureAfter` hook: `BandCharacter::SetDeformation` calls it on the character's
  CharIKScales right after posing the description's deform clip (the bone lengths), then
  `CharIKHand::MeasureLengths`, so both see the character's own lengths. The hook takes the
  BandCharacter from r30, which SetDeformation keeps it in across that loop, only if the
  character's CharIKScale list holds the one being captured; the character is the custom one
  its description's first outfit piece names. Each joint is found by name in the character
  (`ObjectDir::Find<RndTransformable>`), its local position written as CharBonesMeshes does
  and the transform dirtied. Logged once per character: `Custom character: <name> posed on
  its own bone lengths (<n> joints)`, with any joint the skeleton lacks; lines that aren't a
  joint and three numbers are skipped with a warning.
- The same hook keeps both pelvis height factors of such a character's CharIKScale (`mScale`
  at +44, which holds the deform's base pelvis height between CaptureBefore and CaptureAfter):
  its own (what CaptureAfter computes on the own lengths) and RB3's (the deformed pelvis height
  read before the lengths are set, over that base). A `CharIKScale::Poll` hook (its `this` is
  the CharPollable at +24) writes RB3's factor while the BandCharacter's instrument type
  (`SetInstrumentType`'s Symbol at +1516) is `drum`, else its own; the destructor hook (its
  `this` is +84) forgets the scale. Logged once per instrument type seen: `Custom character on
  its own lengths plays "<type>"`.
- The sidecar's `blink_scale` (also from the CaptureAfter hook, for every BandCharacter shaped,
  so a pooled character's servo changes hands): the character's face servo is the
  CharFaceServo* its `CharEyes.eyes` holds at +80 (`ObjectDir::Find<CharEyes>`), kept in a map
  with the scale, or dropped from it for a character without one. `CharEyes::
  ProceduralBlinkUpdate` writes the blink weight to the servo's +220, and `CharLipSyncDriver::
  Poll` calls `CharFaceServo::ApplyProceduralWeights`, which adds the Blink clip(s) at it
  (CharClip::ScaleAdd: quaternions add as weight x q, the bone's weight sums); the servo's Poll
  then fills each quaternion with the identity at 1 - the summed weight (`CharBones::
  ScaleAddIdentity`, unclamped), so a weight past 1 extrapolates. The hook on
  ApplyProceduralWeights writes weight x scale for a servo in the map, calls the game's, and
  puts the weight back (nothing else sees the scaled one); `CharFaceServo::dt` (the same
  pointer) drops the servo. Logged once per character: `Custom character: <name> blinks at <s>
  times the game's blink`.

### Hiding characters

- The game writes `band3_characters.json` to the user data folder as it starts, which is what
  the Characters screen lists. Hidden characters are kept in `hidden_characters`, names
  separated by `;`.
- A hidden character is out of the game's character lists from the next time one opens. If
  the session musicians' slots hold one when it's hidden, they're picked again; a character
  already on stage stays until the game next updates its characters.
- A stand-in shown in its place is logged: `Hidden characters: <name> shows as <replacement>`.
- Manage Band's list of stand-ins still names it, as that text is the save's.

### Song source icons

The song list needs a mesh slot named `game_origin_icon` in its rows. With `log_level = debug`,
the log lists the slots the loaded song list has. Turning `game_origin_icons` off takes the
icons away the next time the list redraws.

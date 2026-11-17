# Integrations

band3 implements much of [RB3Enhanced](https://github.com/RBEnhanced/RB3Enhanced)'s
behaviour natively, so tools and mods written for RB3E (including
[Rock Band 3 Deluxe](https://github.com/hmxmilohax/rock-band-3-deluxe)) work with it.
Their settings are in Settings > Online and Settings > Other Apps, on the launcher or in game
(and in the SDK's own menu, **Every SDK setting**, under Band3 → Online), unless noted.

## Network events (Stage Kit, song and venue info)

Turn on `events_enabled` to send RB3Enhanced-compatible events over UDP: Stage Kit
lighting, the song, band, venue and screen, and Rock Band 3 Deluxe's
`rb3e_send_event_string` data, so existing receivers (Stage Kit lighting bridges, RB3E
dashboards) work unchanged. `events_target` is 255.255.255.255 (the local network) by
default; if receivers see nothing (common with VPN or virtual adapters), use your subnet's
broadcast address (e.g. 192.168.1.255) or one device's IP. `events_port` is 21070.
`events_target` and `events_port` need a restart.

## Stage Kit lights

band3 lights Stage Kits itself, as YARG does, so a kit needs no RB3E Dashboard or
bridge in between. The game's lighting goes to every kit band3 can reach; Settings >
**Lights** (on the launcher and in game) lists them, and its **Try the lights** rows test
them.

- **Plugged in by USB** (`stagekit_usb`, on by default): Santroller Stage Kits in HID mode
  (VID 1209, PID 2882) and Xbox 360 Stage Kits (XInput subtype 9).
  - band3 looks for them every 2 seconds, and turns them off when a song ends and when it
    closes.
  - A kit isn't a player and doesn't take a controller's place. An XInput kit does take one
    of Windows' four XInput slots, shared with Xbox 360 instruments; a Santroller kit in HID
    mode takes none.
- **Wireless, Pico W** (`pico_discovery`, on by default): the
  [RB3E Dashboard's](https://github.com/idio-sync/rb3e-stagekit-networked) Pico W firmware,
  found as the dashboard finds it (UDP 21071).
  - Picos follow the game through the network events above, so `events_enabled` must be on;
    Settings > Lights says so while it's off (**Send events**, in Other Apps).
  - A Pico answers whichever program found it last, so turn this off while the dashboard
    itself runs.
  - Settings > Lights lists each Pico's signal and whether a kit is plugged in; a quiet one
    shows offline after 10 seconds and leaves the list after 30.

**Wi-Fi hotspot:** where there's no Wi-Fi for the Picos to join, band3 can run its own
network while it runs (`wifi_hotspot`, Settings > Lights; set a **Password** of 8 to 63
characters, as it doesn't start without one, and a **Network name**, `band3` by default).
Phones can join it too: the Music Library's QR code then shows its name and password.

- **Windows:** through Wi-Fi Direct. It needs no internet connection, but needs a Wi-Fi card
  that can cast to a wireless display. Windows picks the band and hands out addresses
  (192.168.137.x), and where the card can, the PC stays on the network it's on.
- **Steam Deck (Linux):** through NetworkManager, on 2.4 GHz, the only band a Pico W can
  join. The Deck leaves the network it was on until band3 quits or the hotspot is turned
  off. SteamOS has no dnsmasq, so nothing hands out addresses: kits pick link-local ones
  (169.254.x.x) themselves, and the QR code can't show phones how to join.
- Not through Proton, nor under the test harness.

The **Try the lights** rows are the dashboard's test controls (colours, fog, strobe, LED
patterns, a chase), for one kit or all (**Kit to test**). A song's next lighting command
takes over from a test.
`python tools/fake_pico.py` stands in for a Pico on this PC and prints what band3 sends it.

**Black background:** the kits' lighting comes from the venue, so with no venue (the Black
Background modifier, or `forced_venue = none`) they stay dark. **Black background**
(`black_background_lights`, Settings > Lights) instead puts the song in a video
venue drawn black, with the band hidden, so the kits light as usual. It costs what a venue
costs. A forced venue still wins.

## CRT TV (Groovy_MiSTer)

band3 can play on a CRT TV through a [MiSTer](https://github.com/MiSTer-devel) running the
[Groovy_MiSTer](https://github.com/psakhis/Groovy_MiSTer) core: it sends the game's picture and
sound over the network, and the MiSTer turns them into a real NTSC 480i or PAL 576i signal
(**Video standard**, `crt_video`). The PC's window
keeps its own picture. The client is ported from
[MiSTer_GroovyRelay](https://github.com/idio-sync/MiSTer_GroovyRelay), and its settings match
the relay's, so a CRT already set up for the relay needs the same values here. They're in
Settings > Graphics > **CRT TV (MiSTer)**, with the native renderer (`renderer native`, the
Windows default).

- Load the Groovy core on the MiSTer, then turn on **Play on a CRT TV** (`crt_output`) and
  give the **MiSTer's address** (`crt_mister_address`). band3 asks again every 2 seconds
  until the MiSTer answers, and the game runs on its own frame cap meanwhile.
- While it's connected, the game runs at the CRT's 59.94 fields a second (50 with PAL),
  locked to the MiSTer's raster, in place of `frame_cap`: each frame becomes one field, as on a
  360. A
  frame is sent one field after it's drawn, a fixed delay, so run the game's calibration again
  for the CRT.
- **Fit to 4:3** (`crt_aspect`): Rock Band 3 has no 4:3 layout of its own. A 360 on a 4:3 TV
  letterboxes its 16:9 picture. The default, **Rearranged for 4:3** (`relayout`), fills the
  screen everywhere: the middle of the venue or the scene behind a menu, with the tracks, the
  HUD and the menus' pieces moved in and scaled to fit, the songs' inside the CRT's safe area
  (`crt_safe_area`) and the menus' inside its default. The song lists, the main menu and others
  like it are laid out for 4:3 by hand; any other screen's pieces are scaled together to fit.
  **Letterbox** is the 360's picture; **Crop** the middle 4:3; **Squeezed** (`anamorphic`) is
  for a 16:9 CRT.

<img src="images/crt-letterbox-vs-relayout.jpg" alt="20th Century Boy on the CRT at 4:3: letterboxed, everything at three quarters between bars, beside rearranged, the venue filling the screen and the track at full size with the meter, score, lyrics and title moved in from the 16:9 edges" width="640">

<img src="images/crt-relayout-4parts.jpg" alt="Four parts rearranged for 4:3: guitar, drums and keys tracks scaled to fit side by side, the vocals' strip across the top, the meter and score inside the safe area" width="320">

The CRT's picture as the TV shows it (480 lines at 4:3): one player letterboxed and
rearranged, and four parts rearranged.

- The picture's size and position (`crt_h_size`, `crt_v_size`, `crt_h_offset`,
  `crt_v_offset`) are the relay's `picture_h_size` and the rest; **Calibration pattern**
  (`crt_pattern`) shows the relay's grid and safe areas in place of the game while setting
  them. **Flicker filter** (`crt_flicker_filter`) softens thin lines on the interlaced
  picture, as a 360 does; if moving pictures comb, try the other **Field order**.
- **Sound on the CRT** (`crt_audio`): the game's sound goes to the MiSTer too, as stereo.
  The PC's sound plays as well; mute it (`audio_mute`) to hear the CRT's alone.
- band3's own menus (its pause menu, the in-game settings, the on-screen keyboard, the Rooms menu,
  online play's boxes and banners) are drawn on the PC's window only.
- The harness's `crt_status` and `crt_shot` show what the CRT gets, and
  `tools/fake_groovy.py` stands in for a MiSTer ([test harness](test-harness.md)).

## Home Assistant

band3 can tell [Home Assistant](https://www.home-assistant.io) what the game is doing,
as the RB3E Dashboard (`rb3e-stagekit-networked`) does, without running the dashboard.
It does it two ways, and you can use either or both:

- **MQTT**: band3 connects to Home Assistant's MQTT broker and shows up as a device,
  "band3 (*your PC's name*)", with entities for the song, artist, venue, score, screen,
  band and more, which Home Assistant finds by itself (MQTT discovery).
- **Webhook**: band3 POSTs the dashboard's webhook payloads when a song starts, ends or
  changes, so an automation written for the dashboard works unchanged.

Over MQTT, Home Assistant can also control the game: pause and resume the song, pick a
song in the Music Library, force the venue, and turn band3 down or mute it (see
[Controlling the game](#controlling-the-game)). The settings are in Settings > Other Apps >
Home Assistant, or `band3.toml`'s `ha_*` keys (`[homeassistant]` without the `ha_` in the
older `band3_config.ini`). All of them need a restart.

### Setting up MQTT

1. In Home Assistant, install the **Mosquitto broker** add-on (Settings → Add-ons → Add-on
   store) and start it, then add the **MQTT** integration (Settings → Devices & services),
   which usually finds the broker by itself.
2. Make a Home Assistant user for band3 (Settings → People → Users). The Mosquitto add-on
   accepts Home Assistant's users.
3. In band3's Settings > Other Apps, set **MQTT broker** (`ha_mqtt_host`) to Home Assistant's
   address (e.g. `homeassistant.local` or `192.168.1.10`), then **MQTT user name**
   (`ha_mqtt_username`) and **MQTT password** (`ha_mqtt_password`) to that user's. **MQTT
   port** (`ha_mqtt_port`, 1883) and **Discovery prefix** (`ha_discovery_prefix`,
   `homeassistant`) only change if you changed them in Home Assistant.
4. Restart band3. The device appears under the MQTT integration.

The password is stored as plain text in `band3.toml`. The launcher and the in-game
settings mask it, but the SDK's own menu (the in-game settings' **Every SDK setting**,
in Advanced) shows it. band3 never writes it to the log or to `/status`.

### Entities

Each entity's state is on `band3/<id>/<entity>`, where `<id>` is the PC's name in lower
case with everything but letters and digits made `_` (so two PCs can share one broker).
Home Assistant names them after the device, e.g. `sensor.band3_desktop_abc_song` on a
PC named DESKTOP-ABC.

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

The song, artist and score keep the last song's after it ends, and progress the point
the song ended at.

With **Stage Kit lights** (`ha_stagekit`) on, band3 also tells Home Assistant what the
game sends to a Stage Kit, as it sends it:

| Entity | Kind | State |
|---|---|---|
| Stage Kit red, yellow, green, blue | sensor | how many of the colour's 8 LEDs are lit; attribute `mask`, which ones (0-255) |
| Stage Kit strobe | sensor | `off`, or its speed, `1` to `4` |
| Stage Kit fog | binary sensor | on while the fog machine is |

These change many times a second during a song (band3 sends each at most every 50 ms), so
keep them out of Home Assistant's recorder, in `configuration.yaml`:

```yaml
recorder:
  exclude:
    entity_globs:
      - sensor.band3_*_stage_kit_*
      - binary_sensor.band3_*_stage_kit_*
```

Turning Stage Kit lights off removes these entities from Home Assistant the next time
band3 connects.

The entities are unavailable while band3 isn't running, even after a crash (the connection's
last will). Their states are retained on the broker, so a Home Assistant restart gets them
back at once.

### Controlling the game

With **Let Home Assistant control the game** (`ha_commands`, on) band3 also takes commands
over MQTT, and these entities appear on the same device:

| Entity | Kind | What it does |
|---|---|---|
| Pause | button | pauses the song, as Start does: Rock Band 3's own pause menu comes up, and you resume with Start on your instrument, as always |
| Resume | button | resumes the song, whoever paused it. Not while band3's own pause menu (Escape) is open: that menu's pause is its own |
| Pick song | text | highlights a song in the Music Library, by its shortname (`everlong`) or its exact title (`Everlong`, any case; only if one song has it). It doesn't start it. The Music Library has to be open |
| Force venue | select | the venue for every song from the next one: Game's pick, Arena, Big club, Small club, Festival, Video venue, None (black). It lasts until band3 closes and isn't saved, like RB3E's `rb3e_set_venue`; changing the venue in Settings replaces it. It shows **Custom** when Settings forces a venue of its own (`arena_04`, a list) |
| Volume | number (slider, %) | band3's volume over everything it plays: the game, the mic monitor and the CRT output. Back to 100 % at every start |
| Mute | switch | silences band3 without losing the volume. Off again at every start |
| Quit band3 | button | closes band3 as its window's close button does, even mid-song. Only with **Quit band3 button** (`ha_commands_quit`, off) |
| Last command | sensor (diagnostic) | how the last command went: `pause: done`, `pause: no song playing`, `song_select: open the Music Library first`... Attributes `command`, `payload`, `ok` and `result` |

A command that can't run now (Pause outside a song, Pick song outside the Music Library)
does nothing; Last command says why, and band3's log says it once rather than at every
press. Pause and Resume say `pausing` and `resuming` first, then `done`, or `nothing paused
it` if no player's Start paused the song within 3 s. Sending one again does nothing more:
ten Pauses are one pause.

Commands go to `band3/<id>/<entity>/set` (Home Assistant's own buttons and controls send
them there), and band3 only takes them while it's connected: one sent while band3 is
closed or reconnecting is gone, not run later. Never publish one **retained**: band3
ignores a retained command (the broker replays it at every connection, so a retained
`pause` would otherwise pause every song from then on), and its log says where to clear it.
If the broker refuses band3's subscription (an ACL), Last command says `commands: refused
by the broker` and the sensors carry on.

Two band3s on one PC (a test copy beside the usual one) share the device, so both take
each command.

To browse the library from a phone, band3's own [web page](#web-server) is better than
Home Assistant: the Music Library's QR code opens it, and a tap on a song picks it. A
dashboard can link to it (`http://<PC>:<http_port>/`).

An automation that pauses the song when the doorbell rings, if one's playing (the
entity ids are for a PC named DESKTOP-ABC):

```yaml
automation:
  - alias: Pause Rock Band when the doorbell rings
    triggers:
      - trigger: state
        entity_id: binary_sensor.front_doorbell
        to: "on"
    conditions:
      - condition: state
        entity_id: binary_sensor.band3_desktop_abc_playing
        state: "on"
    actions:
      - action: button.press
        target:
          entity_id: button.band3_desktop_abc_pause
```

Turning **Let Home Assistant control the game** off removes these entities the next time
band3 connects, and band3 then subscribes to nothing.

### Connection state

The web server's `/status` has the connection's state in `ha_state` (and the
[test harness](test-harness.md)'s `state` too, unless it's `off`):

| `ha_state` | |
|---|---|
| `off` | no MQTT broker set |
| `connecting` | connecting to the broker |
| `connected` | connected; the entities are up to date |
| `retrying in N s` | the broker couldn't be reached or the connection dropped; band3 tries again at once, then 5, 10, 20 and 40 s apart, then every 60 s. Only a connection that lasted a minute starts these over, so a broker that keeps taking band3 and dropping it (another client with its id, an ACL) is retried ever more slowly too |
| `refused: <reason>` | the broker turned band3 away for a reason only a settings change mends (`bad user name or password`, `not authorized`); band3 doesn't try again until it restarts |

The log's `ha:` lines say when band3 connects, why it couldn't or the connection dropped
(once per distinct error, not on every retry), and what went wrong with the webhook.

### Webhook

Set **Webhook URL** (`ha_webhook_url`) to a Home Assistant webhook,
`http://<home assistant>:8123/api/webhook/<webhook id>`, and restart band3. It POSTs
these as JSON, as the RB3E Dashboard does:

| When | Payload |
|---|---|
| a song starts | `{"type":"state","status":"playing"}` |
| a song ends (you leave its results) | `{"type":"state","status":"menu"}` |
| the song changes | `{"type":"song","name":"<title>"}`, sent before `playing` when a song starts |

The dashboard's `HomeAssistant/rb3e_lighting.yaml` automation works unchanged with webhook
id `rb3_event`; a copy is in [home-assistant/rb3e_lighting.yaml](home-assistant/rb3e_lighting.yaml)
(it also puts the song's title in an `input_text` helper). A shorter one that dims a light
for each song:

```yaml
alias: "Rock Band 3 lights"
trigger:
  - platform: webhook
    webhook_id: "rb3_event"
    local_only: true
    allowed_methods:
      - POST
action:
  - choose:
      - conditions: "{{ trigger.json.type == 'state' and trigger.json.status == 'playing' }}"
        sequence:
          - service: light.turn_on
            target:
              entity_id: light.living_room  # your light
            data:
              brightness_pct: 30
      - conditions: "{{ trigger.json.type == 'state' and trigger.json.status == 'menu' }}"
        sequence:
          - service: light.turn_on
            target:
              entity_id: light.living_room
            data:
              brightness_pct: 100
mode: queued
```

Each POST has 2 s and isn't retried: a late "playing" is worse than none. A failure (no
answer, or a status other than 2xx) is logged once per distinct error
(`ha: webhook: HTTP 404`). The webhook doesn't need MQTT; with both set, both run.

## Discord Rich Presence

Turn on `discord_enabled` (then restart) to show the current song as Discord Rich
Presence. It talks to the Discord desktop app directly; no companion app is needed.

### Ask to Join

With `discord_join` on as well (**Let Discord friends ask to join**, Settings > Online, then
restart), Discord friends join each other's games without typing addresses or codes. band3
uses Discord as the friend list and the invite; the game itself goes through
[Liveless](#liveless-online-play), so both players need **Play online** (`liveless`) on.

**Off by default for now:** it works against a stand-in for Discord on one PC, but hasn't
yet been tried between two real Discord accounts. Discord's documentation says only
approved apps get join events, so a friend's click may not reach their band3 yet.

**Hosting.** While your game can be joined, your Discord profile shows **Ask to Join** on
band3's activity. That's while you're in the menus (not during a song) with room in the
band, and band3 knows your public address: `liveless_external_ip`, the address the
router told band3 as it started (see [Port mapping](#port-mapping)), or the one a
[Rooms server](#liveless-rooms-joining-by-code) saw. Players over the internet reach you on
UDP `liveless_port` (9103), so that port has to be reachable, as for any Liveless host.

When a friend asks, band3 asks you in a **Join Request** box over the game, in the same
look as its pause menu (and over the pause menu or the settings, if they're open):

<img src="images/discord-join-request.png" alt="Over the darkened main menu, a Join Request box in Rock Band 3's pause container: Stagehand wants to join your band, a countdown to answer, and Accept and Decline" width="640">

- **Accept** (A) takes your game online if it isn't, as **Play on Xbox Live** in your
  overshell does (a "Going online..." banner at the top of the screen), then tells Discord
  yes, and your friend's band3 joins your band ("Stagehand is joining"). With Rock Band 3
  Deluxe its rule for going online applies (the standard four slots); if the game doesn't
  go online within 30 s the request is turned down and a banner says why.
- **Decline** (B) turns the request down. One request shows at a time; each goes after
  30 s unanswered, as Discord's do. A song starting turns down any request waiting.
- The d-pad moves between the choices, and the game reads no buttons while a request is
  showing.

The banners need no answer: they sit at the top of the screen without darkening the game
or taking the controller, two at most, for a few seconds (errors, in orange, for longer).

<img src="images/discord-join-going-online.png" alt="A banner at the top of the main menu: Discord, Going online..." width="400"> <img src="images/discord-join-joining.png" alt="The friend's game at its main menu, a banner at the top: Discord, Joining a Discord friend's game..." width="400">

**Joining.** Have band3 running, in the menus, then press **Ask to Join** on a friend's
band3 activity in Discord (band3 isn't started for you). When the host accepts, your band3
goes online by itself and joins (a "Joining a Discord friend's game..." banner). It joins over your local
network when you and the host share a public address, else over the internet. If **Play
online** is off, or a song is playing, a banner says so and the join is dropped; ask
again.

Then, as with any Liveless join, both pick Play Now → Quickplay → **Choose Songs**.

If Discord refuses the join events, band3 logs it once (`Discord: refused the join
events`) and carries on with presence alone. The log's `Discord:` lines follow each
request and join.

## Scrobbling (Last.fm, ListenBrainz)

band3 can tell [Last.fm](https://www.last.fm) and [ListenBrainz](https://listenbrainz.org)
the songs you play, in Settings > Other Apps > Scrobbling (then restart). When a song
starts it shows as "now playing". When it ends, it's scrobbled if you played it for
half its length or 4 minutes, whichever comes first (songs of 30 seconds or less never
count). That's the time from the song's start to its end, so a song you quit early
doesn't count.

- **Last.fm**: turn on `lastfm_enabled`, then select **Last.fm account** below it. Last.fm
  opens in your browser to ask whether band3 may scrobble to your account; allow it within
  10 minutes, and the row says "Signed in as" your Last.fm name. band3 keeps the session
  it's given in band3.toml (`lastfm_session`, with `lastfm_user`), so you sign in once.
  Select the row again to sign out, then sign in as another Last.fm user if you like.
  Signing in or out in game takes effect at once. With Last.fm on and no session at all
  (band3.toml edited by hand), band3 opens the browser by itself at the next start.
- **ListenBrainz**: turn on `listenbrainz_enabled` and paste your user token from
  [listenbrainz.org/settings](https://listenbrainz.org/settings/) into
  `listenbrainz_token`. **Check token** below it asks ListenBrainz whether the token is
  right, and shows whose account it's for.

If a service can't be reached, the listens are kept and sent again a minute later, then
at longer intervals. They're kept only while band3 runs, so listens still waiting when
you quit are lost. The log says what was sent (`Scrobbling: scrobbled 1 song to
Last.fm`) and why anything wasn't. It never shows your token or session.

Last.fm scrobbling needs a Last.fm API key. The nightly builds have band3's, which builds
get at configure time (`-DBAND3_LASTFM_API_KEY=... -DBAND3_LASTFM_API_SECRET=...`, see
[Building](building.md#lastfm-api-key)). For a build without one, or to scrobble through
an API account of your own, make one at
[last.fm/api/account/create](https://www.last.fm/api/account/create) and give its key and
shared secret in Settings > Advanced > Scrobbling (`lastfm_api_key`, `lastfm_api_secret`),
then restart and sign in again: a session belongs to the API account it was made with.
ListenBrainz needs no key.

## Web server

Turn on `http_enabled` (then restart) and band3 serves a web page on port 21070
(`http_port`) to this PC and the local network (`http_address` 127.0.0.1 keeps it to this
PC). The log says where to open it
(`Web server: listening on 0.0.0.0:21070, open http://192.168.1.20:21070/`), and the
Music Library shows it at the top, between its title and the profile's name: a QR code
a phone can scan, with the address beside it in the menu's font. `http_qr_code`
(`[http] qr_code`) turns that off; it isn't shown while the server listens on 127.0.0.1,
which a phone can't reach.

<img src="images/web-song-browser.png" alt="The web song browser" width="520">

The page lists the song library with album art and part difficulties, searchable and
sortable. Windows asks once whether to let band3 through the firewall; allow it on private
networks for other devices to reach it.

- **Select** highlights a song in the game's Music Library, which has to be open.
- **Filters** narrows it by parts (keys, pro, harmonies), difficulty, genre or decade.
  **Random** picks one of the songs showing.
- A banner says what the game is doing: during a song, which, how far in, and the score.
- **Duplicates** lists songs in more than one package ([Duplicate songs](#duplicate-songs)),
  and **RhythmVerse** searches custom songs to download ([RhythmVerse](#rhythmverse)).
- **History** lists the songs you've finished, and the library sorts and filters by them
  ([Score history](#score-history)).

It answers RB3Enhanced's API, so RB3E's page and tools written for it work too:

| Endpoint | |
|---|---|
| `/` | the page; an `rb3e_index.html` at `game:\` replaces band3's |
| `/list_songs` | every song, as `[shortname]` sections of `shortname=`, `title=`, `artist=`, `album=` and `origin=` lines |
| `/song_<id>` | one song's lines, by song ID |
| `/jump?shortname=<name>` | selects the song in the Music Library: 409 when it isn't open, 404 for a shortname no song has |
| `/execute?script=<dta>` | runs a DTA script, only with `http_allow_scripts` on (anyone on the network could run any script, so it's off by default) |
| `/jsonrpc` | `discordrp.json` at `game:\`, which Rock Band 3 Deluxe writes for Discord presence tools |

band3 adds its own, which RB3E doesn't have:

| Endpoint | |
|---|---|
| `/song_details` | every listed song's `genre` (as the Music Library names it), `year`, `length_ms`, `vocal_parts`, `origin` (the game it came from, as `/list_songs` gives it) and `tiers`, the difficulty of each part it has (`band`, `guitar`, `bass`, `drum`, `vocals`, `keys`, `real_guitar`, `real_bass`, `real_keys`) from 0 (Warmup) to 6 (Impossible), as JSON by shortname |
| `/library/duplicates` | the [duplicate songs](#duplicate-songs) as JSON: `reading` (the packages are being read; ask again), `read` and `total` packages, `unreadable` (packages whose songs.dta couldn't be read), `game` (the game's own songs were compared; false while it's busy, and just after it starts, until it has loaded them) and `groups`, each a `kind` (`same_file`, `song_id`, `shortname` or `similar`), its `key` and its `copies`: `shortname`, `song_id`, `title`, `artist`, `file` (the package; empty for the game's own songs), `songs_in_file`, `size`, `in_use` and `differs` (a copy band3 left out that isn't the size of the one it loads); and `set_aside`, each a `file` and `next_launch` (not done yet) |
| `POST /library/set_aside` | sets a package aside at the next launch: `{"file": "<path>"}`, one of the report's with one song or a copy band3 left out, or `{"left_out": true}` for every such copy left out (but those of another size); 409 for anything else |
| `POST /library/put_back` | `{"file": "<path>"}`, one of the report's `set_aside`: cancels it if it's waiting for the next launch, or renames it back |
| `/status` | what the game is doing, as JSON: `screen`, `in_library` (the Music Library is open, so `/jump` can select), `ha_state` (the [Home Assistant](#connection-state) connection) and `playing`, during a song its `shortname`, `title`, `artist`, `score`, `position_ms` (null until the song starts) and `length_ms`, else null |
| `/album_art?shortname=<name>` | the song's album art as a JPEG, read as the game reads it for the Music Library (from the ARK, or a loose file that replaces it); 404 when the song has none, or no song has that shortname |
| `/rv/search?text=<text>&page=<n>` | a page of 25 of [RhythmVerse](https://rhythmverse.co)'s Rock Band 3 (Xbox) songs matching the text, or its newest without, as JSON (`total`, `page`, `page_size`, `songs`). Each song has its `file_id`, details, `tiers` (as `/song_details`), `song_id`, `download` (band3 can download it), `downloaded` (its file is in the content folders), `in_library` (null while the game is busy) and `update` (`available`, `pending` or empty). Optional: `sort=` `newest`, `updated`, `downloads`, `title`, `artist` or `length`; `downloadable=1`; `has=` parts (`keys`, `real_guitar`...); `harmonies=1`; `genre=metal,rock`; `decade=1990,2000`; `cap=<part>:<tier>` for a part's difficulty at most |
| `POST /rv/download` | downloads `{"file_id": "<id>"}` from a search into the songs folder, or with `"update": true` the newer version of one band3 downloaded: 404 for a song no search has found, 409 for one RhythmVerse doesn't host, or has nothing newer of |
| `/rv/downloads` | this session's downloads as JSON: the `folder` they go to, and each one's `state` (`queued`, `downloading`, `done`, `failed`), `received`, `total`, `error`, `song_id`, `update` and `in_library` |
| `/rv/updates` | newer versions on RhythmVerse of the songs band3 downloaded, as JSON: `checking` (a check is running), `checked` (when the last one finished, in seconds since 1970; 0 for never), `error` (why the last one failed), `downloads` (how many songs band3 has downloaded) and `updates`, songs as `/rv/search` gives them, with `update` `available`, or `pending` once downloaded |
| `POST /rv/check` | checks RhythmVerse for those updates now (send `{}` as JSON); `/rv/updates` says when it's done |
| `/history/summary` | [score history](#score-history)'s played songs as JSON: `songs` by shortname, each with `plays`, `last` (seconds since 1970) and `parts` by `<part>:<difficulty>` (`real_drum:3`), each with `plays`, `last`, `best_score`, `best_stars` (6 is gold) and `best_pct`, the bests from runs that count (0 when none does). `{"enabled": false}` with `score_history` off, as for all three |
| `/history/runs?shortname=<name>` | that song's runs, newest first, as JSON (`runs`): each with `t`, `shortname`, `song_id`, `title`, `artist`, `part`, `diff` (0 easy to 3 expert), `score`, `stars`, `pct`, `streak`, `od_deploys`, `solo_pct` and `unison` (when the part has them), `band_size`, `speed` (percent), `modifiers`, `autoplay` (harness runs only), `shared_part` (players shared a part) and `counts` (toward bests). Optional: `part=`, `diff=` |
| `/history/recent?limit=<n>` | the last runs across all songs, newest first, as `/history/runs` gives them (50 by default, 500 at most) |

- `http_allow_cors` adds `Access-Control-Allow-Origin: *`, for pages served from elsewhere.
- Requests wait for the game's next frame, and get a 503 if it doesn't come within 5 s.
- Files at `game:\` are found as the game finds them: the user data root's `game` folder
  ([Folders](settings.md#folders)) first, then the game data root.

**Working on the page:** the page is `web/library.html`, which band3 builds in.
`python tools/web_preview.py` serves it without the game at http://127.0.0.1:21080/, with
songs read from the game data, and reads it on every request, so edits show on a refresh.
**Select** can't work there, `--status` (`menu`, `library` or `playing`) sets what `/status`
says, and RhythmVerse downloads and updates are made up, as is the score history. `--bot`
answers as band3-bot does, to see the page as a song-request bot serves it.

### Score history

With `score_history` on (the default), band3 keeps each player's results whenever a song is
finished: score, stars, notes hit, longest streak, overdrive deploys, solo and unison
results, the part and difficulty, the song's speed and the modifiers on. They're kept in
`score_history.jsonl` in the user data folder, one run a line, for every player, guests
included. A song quit or failed isn't kept, nor one played on autoplay.

- The web page's **History** tab lists the latest runs; a song's details show its best per
  part, its score over time and every run.
- The library sorts by **Last played**, **Most played** and **Least played**, and **Filters**
  gains **Never played**, **Played**, **Not gold-starred**, **Not played in 30 days** and a
  best-stars cap, judged on a part and difficulty you pick, or any.
- Bests count only runs at full speed without modifiers (No Fail, and RB3Enhanced's Force
  HOPOs, Mirror Mode, the shuffles and Double Bass Pedal), and from songs where players
  didn't [share a part](instruments.md#sharing-a-part-experimental); slowed, modified or
  shared runs still count as plays.
- The test harness never writes to it: a harness session keeps its runs, autoplay ones
  included, in `test_score_history`'s file if one is set (`tools/score_history_check.py`).

### Karaoke and live pages

`/karaoke` is a sing-along page for a screen facing the room, linked from the library page's
header. It shows the line being sung and the next, each syllable filling as it's sung, with
harmonies stacked and overdrive phrases on the gold lane, under a header with the band's
score. Between songs it shows the song's album art, genre, year and parts.

<img src="images/karaoke.jpg" alt="The karaoke page during 20th Century Boy" width="640">

- Its corner button sets the timing (for a TV's delay) and the text size, kept in that
  browser.
- A page over plain http can't keep a device awake, so turn the device's sleep off.
- It's drawn in the game's own font and menu art, read from your game files; band3 ships none
  of it. Where an asset can't be read it falls back to a plain look. The header's glass needs
  Rock Band 3 Deluxe's copy of its normal map.

Other pages can use the same endpoints, served only on your network:

| Endpoint | |
|---|---|
| `/game_asset/texture?path=` | a texture the game keeps as a file of its own (a `.png_xbox` or `.bmp_xbox` under `ui/` or `dx/`, such as `ui/image/gen/dx_blank_album_art_keep.png_xbox`) as a PNG; 404 for any other path or a format band3 doesn't decode |
| `/game_asset/font?name=` | a font in `ui/resource/fonts/gen/` (`pentatonic`, `pentatonic_bold`, `gangly`...): `{"cell": [w, h], "texture": [w, h], "base_kerning", "monospace", "glyphs": {"<character code>": [u, v, width, advance]}, "kerning": [[left, right, kerning]]}`; a glyph is at (u × texture width, v × texture height), width × cell width across and the cell's height down; widths, advances and kerning are in cell widths |
| `/game_asset/font.png?name=` | that font's texture: white, the glyphs in its alpha |
| `/game_asset/milo_texture?milo=&name=` | a texture inside one of the game's UI milos (`milo` a `.milo_xbox` under `ui/`, such as `ui/track/gen/track_shared.milo_xbox`; `name` the file its Tex records, such as `lyrics_bg_blue.png`) as a PNG; 404 for any other milo or name, a texture that isn't there, or a format band3 doesn't decode (the menus' BC5 normal maps); 503 while the game is busy |
| `/lyrics?shortname=` | the song's lyrics from its MIDI file: `{"shortname", "parts": [{"part": "lead" \| "harm1" \| "harm2" \| "harm3", "lines": [{"start_ms", "end_ms", "overdrive", "syllables": [{"start_ms", "end_ms", "text", "join", "spoken"}]}]}]}` (`overdrive`: an overdrive phrase covers the line, PART VOCALS' for the lead, HARM1's for the harmonies); 404 for a song without vocals, 503 while the game is busy |
| `/live/events` | server-sent events: `state` (`screen`, `in_game`, `paused`, `song` {`shortname`, `title`, `artist`, `length_ms`} or null, `vocals` `none` \| `lead` \| `harmonies`, `band`: four slots, each null or {`part` (as `/song_details` names parts), `difficulty` as the game gives it, 0 easy to 3 expert}) whenever it changes, and `clock` (`song_ms`, the game's song clock; `score`, the band's) four times a second during a song. Four streams at once: a fifth takes the place of the one open longest (a device asleep can keep its connection open), which gets `evicted` and stops; its page offers a tap to follow the game again |

`tools/web_preview.py` serves `/karaoke` without the game, over a made-up show
(`--karaoke-song <shortname>` for a song's own lyrics, `--vocals harmonies`).

### Duplicate songs

The same song often ends up in more than one package: a single and a pack, two versions
of a chart, a download and a copy made by hand. The Library tab's **Duplicates** reads
the `songs.dta` of every package band3 has (in the background, the first time, then only
new and changed packages; band3 keeps what it read in `band3_package_songs.json` in the
user data root) and lists four kinds:

- **Same file**: copies of one package, in two folders or under two names. Its content ID
  hashes its header and, through it, its contents, so band3 loads only the first it finds
  and the rest only take up space. A copy that isn't the size of the one loaded says
  **Another size**: look before setting it aside.
- **Same song ID**: the game takes the first of these it loads, in band3's order (the
  content folders' order, then by file name), and leaves the rest out without a word.
  The one it has is **In use**, the rest **Left out**.
- **Same shortname**, with different song IDs: the game has them all, but what finds a
  song by its shortname, as **Select** does, finds only one. A custom song that takes a
  disc song's shortname shows here too.
- **Same artist and title**, by letters and digits: other charts of the same song, maybe,
  which the game has all of.

**Set aside** takes a copy out. Nothing is deleted:

- At band3's next start the file is renamed to end in `.setaside`, which band3 passes over.
  Until then a `<name>.setaside-next` beside it marks it.
- Only a single-song package can be set aside, never a pack or the game's own songs. The
  exception is a **Same file** copy band3 already leaves out, pack or not.
- **Set aside the left-out copies** does it for every copy already left out (not those of
  another size), so nothing changes in the game. Setting aside the **In use** copy lets the
  next one take its place.
- What's set aside is listed at the end, with **Cancel** (before the next launch) and **Put
  back**. A RhythmVerse song shows **Download** again once set aside.

### RhythmVerse

The page's **RhythmVerse** tab searches [RhythmVerse](https://rhythmverse.co)'s custom
songs for Rock Band 3 on Xbox, with sorting and **Filters** (parts, difficulty, genre, decade,
and **Downloadable only**, on at first). Each song says whether you have it, however you got
it:

| Status | Means |
|---|---|
| **In library** | the game has a song with its song ID; **Select** selects it in the Music Library |
| **Downloaded** | its file is in the content folders, under RhythmVerse's name and size |
| **Not in game yet** | downloaded, but the game hasn't taken it in yet |
| **Similar in library** | a song with its artist and title is in the game, maybe another chart |

**Download** saves the package into `rhythmverse` in the first content folder
(`songs\rhythmverse` by default). The game takes it in without a restart, as it took in Xbox
store purchases: at once with the Music Library open, otherwise after the current song or on
the way into the Music Library. Songs copied in by hand join the same way once a search has
seen them.

- **Downloads directly:** songs RhythmVerse hosts, and links to a file on MediaFire, Google
  Drive, Dropbox or dingorb (also through bit.ly or tinyurl).
- **Opens the RhythmVerse page instead:** mega.nz, Drive folders, zipped uploads and official
  DLC.
- A download that isn't a Rock Band package is thrown away.

**Updates:** band3 checks the songs it downloaded half a minute after it starts (at most every
12 hours), or when you press **Check for updates**. Songs with a newer version are listed at
the top with **Update** and **Update all**.

- An update downloads beside the old file as `<name>.pending` and replaces it at band3's next
  start, keeping the old one as `<name>.replaced`. Nothing is deleted.
- Songs from other sites mostly have no hashes, so editing only a song's RhythmVerse page can
  show an update too.
- Songs you got some other way aren't checked.

Turn `http_rhythmverse` off (`[http] rhythmverse = false`) to leave the tab out. RhythmVerse's
API isn't documented, so a change on its side can break the tab until band3 follows.

## Song requests (Discord)

[band3-bot](https://github.com/idio-sync/band3-bot) is a Discord bot you run on your own
network (a Docker container, on Unraid or elsewhere). People on your Discord server ask for
RhythmVerse songs with `/request`, and every band3 paired with the bot downloads each one
the next time it's running. `/browse` gives a link to a page listing the songs your games
already have. Requests work without the web server: band3 only talks to the bot.

**Pairing (once per PC):**

1. Start the bot, on the same network as the PC (its Unraid template uses `br0`, so
   broadcasts reach it).
2. In band3, Settings > Online > **Discord song requests**: with **Song requests** on,
   **Request bot** says which bots answered. Select it (and pick a bot, if there are several).
3. It shows a 4-digit code. In Discord, someone with the bot's approver role (or the server's
   owner) types `/pair <code>`. The row turns to **Paired** by itself; the code lasts 5
   minutes.

band3 saves the pairing in `band3.toml`, so it's done once. Select **Request bot** again to
unpair; `/games` and `/unpair` in Discord remove a game from the bot's side.

**What happens to a request:** band3 asks the bot for new requests when it starts and then
every minute while the game runs. Each one is looked up on RhythmVerse and downloaded as the
[RhythmVerse tab](#rhythmverse)'s **Download** does, into `songs\rhythmverse`, and joins the
game without a restart. The request's message in Discord follows along: queued, downloading,
in the library, or why not.

- Only what RhythmVerse lists and band3 can download: songs it hosts, and files on MediaFire,
  Google Drive, Dropbox or dingorb. Anything else (mega.nz, zips, official DLC) shows in
  Discord as not downloadable.
- A song already in your content folders isn't downloaded again ("have").
- Every paired game gets every request, those from before it paired too. A request is
  handled once per game: a restart doesn't download it again, and one cut off by closing
  band3 starts again at the next launch.
- With **Share your song list** on, band3 sends the bot your song list (titles, artists, parts
  and difficulties) when it changes, at most every 5 minutes and never during a song, and the
  album art the bot asks for. The browse page and `/request` use it to show who has what.

**Settings:**

| Setting | Row | |
|---|---|---|
| `requests_enabled` | **Song requests** | on by default: unpaired, band3 only looks for bots (a UDP broadcast on port 21072 at launch, every 5 minutes, and while the settings show the row) |
| `requests_server` | **Bot address** | set by pairing. For a bot broadcasts don't reach (another network, or through a reverse proxy), type its address in (`http://host:port`): **Request bot** then pairs with that |
| `requests_share_library` | **Share your song list** | on by default |
| `requests_token`, `requests_bot_id` | | set by pairing; the token is never shown or logged |
| `requests_game_id` | | this PC's ID for the bot, made once |

**Troubleshooting:**

| What you see | |
|---|---|
| **None found** | the bot isn't running, or broadcasts don't reach it: Docker's default bridge network doesn't pass them, so use `br0` or host networking. A firewall must let band3 send and receive UDP on port 21072 |
| "This game already has codes waiting" | three codes are still open for this PC: wait 5 minutes, or use one of them |
| "The code ran out" | nobody typed it in 5 minutes, or it was typed wrong 5 times: select the row for a new one |
| "Couldn't reach the bot" | the paired address doesn't answer. band3 keeps trying, and broadcasts for the bot: if it answers from a new address (a new container IP), band3 takes that |
| "The bot doesn't know this game any more" | the game was unpaired in Discord, or the bot lost its data: pair again |
| A request says it isn't downloadable | it isn't on RhythmVerse, or it's somewhere band3 can't download from |

The log's `Song requests:` lines follow it: bots found, pairing, each request and what became
of it.

## GoCentral (Rock Central)

Rock Band 3's online features (leaderboards, Battles, setlists shared with friends,
Rock Central's goals) talked to Harmonix's Rock Central, which closed.
[GoCentral](https://github.com/ihatecompvir/GoCentral) is a fan-run, open source replacement.
Name the profile player 1 starts with after yourself ([Profiles](settings.md#profiles)), turn on `gocentral`
(**Leaderboards and battles**, Settings > Online), set `gocentral_address` (**Server**) to the
server you'll use, then restart; or do it in the [launcher](settings.md#the-launcher)'s
Settings and press Play. band3 then sends the game's Rock Central traffic to that server, as
RB3Enhanced does on a console with Xbox Live blocked.

band3 doesn't come with a server set. Use one you run yourself, from GoCentral's source, or
one whose operator has said band3 may connect. RBEnhanced's servers (GoCentral and Liveless
Rooms) are for RB3Enhanced on real consoles and the emulators they approve, and band3 is
neither: ask them before connecting to one.

GoCentral knows Xbox players by their name alone, with no password: anyone using
your name logs in as you. band3 won't connect while player 1's profile is named "User",
the first profile's name until you change it.

To see how a connection goes, turn on `log_net_calls` (Settings > Advanced > Logging): the log then
has each of the game's network calls and each step of its Rock Central login.

## Liveless (online play)

Rock Band 3 plays online over Xbox Live, which band3 doesn't have. Like RB3Enhanced's
Liveless, band3 plays straight from one player's game to another's, so band3 players can play
together (and probably with RB3Enhanced players, untested), on Windows or Linux: two games on a
Steam Deck have played a song together through Liveless Rooms. Only play on one PC and on a
local network has been tested so far.

**Setup:** turn on `liveless` (**Play online**, Settings > Online), name the profile player 1
starts with ([Profiles](settings.md#profiles)) as others should see you, then restart, or press Play on the
[launcher](settings.md#the-launcher).

**Playing:**

1. The host leaves `liveless_connect` at `127.0.0.1`. Each joining player sets it to the
   host's address: the local one on the same network, the public one over the internet.
   To join by code instead, see [Liveless Rooms](#liveless-rooms-joining-by-code).
2. Everyone presses Start for the overshell, picks **Play on Xbox Live**, backs out, then
   picks Play Now → Quickplay → **Find Xbox Live Players**. The host has to search too, or
   joining players are turned away.
3. Once the others show in the host's band, the host picks **Play With Current Lineup**.

There's no lobby: a search finds only the game at `liveless_connect`. Over the internet each
player needs `liveless_port` (UDP 9103) forwarded to their PC, which band3 asks the router
for ([Port mapping](#port-mapping)). `liveless_port` can also move the game to another port,
so two band3s on one PC can play each other, as [`tests/game/liveless.b3t`](../tests/game/liveless.b3t)
does.

### Port mapping

With `liveless` on, band3 asks the router to forward `liveless_port` to this PC (PCP, then
NAT-PMP, then UPnP), as RB3Enhanced does, but only while the game is online: while the port
is open, anyone on the internet can send packets to the game's 2010 network code, so band3
keeps it closed the rest of the time.

- **At start** band3 only asks the router its public address, which maps nothing (NAT-PMP's
  external address request, or UPnP's GetExternalIPAddress), so Discord's Ask to Join can
  hand it out from the menus. PCP has no such question; a router that speaks only PCP says
  its address when the game goes online and the port is mapped, and band3 keeps it from then on.
- **Going online** (Play on Xbox Live, or a join taking the game online) maps the port. The
  mapping lasts an hour and is renewed every half hour while the game stays online.
- **Leaving online** (Xbox Live Options > Play Locally, or every player dropping out) deletes
  the mapping a few seconds after the game closes its online socket. Joining a game closes it
  and opens it again at once, which keeps the mapping. Going online again maps it again.
- **Closing band3** deletes it too.

Turn `liveless_port_mapping` off (**Open the port on the router**, Settings > Online, then
restart) to leave the router alone.

The log's `port mapping:` lines show how it went, e.g. `port mapping: the router's public
address is 203.0.113.5 (asked by NAT-PMP); UDP 9103 stays closed until the game goes online`,
then `port mapping: UDP 9103 mapped by PCP, public address 203.0.113.5, for 3600 s` or
`not mapped:` and why, and `port mapping: UDP 9103 unmapped (PCP)` once the game leaves online.
With [Liveless Rooms](#liveless-rooms-joining-by-code), the port check waits for the mapping
(up to 10 s) before asking whether friends can reach you, so it doesn't find the port closed
before the router has opened it; the Rooms menu says "opening it on the router..." meanwhile.

**If it doesn't work:**

- band3 asks the router its address as it starts, and to map the port each time the game
  goes online. If the router or network came up after band3 started, leave online and go
  online again, or restart band3.
- Not mapped: forward the port by hand and set `liveless_external_ip` to your public IP.
- A router can forward a port to only one PC, so two PCs behind one router can't both use 9103.
- A router behind another router (a private address such as 192.168.x or 100.64-127.x) still
  forwards, but band3 doesn't hand out that address.
- The forward doesn't open Windows Firewall: if you declined its prompt, allow band3.exe for
  UDP in Windows Security → Firewall & network protection → Allow an app through firewall.
- After a crash, a mapping can linger until it lapses (an hour at most), or, on a router that
  only maps for good, until band3 next goes online and maps it. band3 leaves alone a mapping
  of the port to another PC or program, and logs whose it is.

The public address band3 hands out comes from, in order: `liveless_external_ip`, the Rooms
server, the router (asked at start, or told as the port was mapped), then this PC's local
address.

### Liveless Rooms (joining by code)

RB3Enhanced's Liveless Rooms joins players by a room code instead of an address: each game
logs in to a Rooms server and gets a code, and the server tells joining players where the
host's game is.

**Setup:** turn on `liveless` and `liveless_rooms` (**Play online** and **Rooms**, Settings >
Online), name player 1's [profile](settings.md#profiles), then restart. `liveless_rooms_server`
(**Rooms server**) is band3's own server, `rockband.idiosynchronic.com` (a band3-rooms, below),
unless you change it to one you run; everyone joining each other needs the same server. As with
[GoCentral](#gocentral-rock-central), ask RBEnhanced before using theirs. The server knows you
by your name alone, so band3 won't log in while it's blank or "User".

**Running a server:** [band3-rooms](https://github.com/idio-sync/band3-rooms) is a Rooms
server for band3 (and RB3Enhanced) small enough to run at home: a Docker image
(`ghcr.io/idio-sync/band3-rooms`), an Unraid template, or one program to build with Go.
Set its `ROOMS_ADDRESS` to the name players will reach it by and forward TCP 19532 to it.
Everyone then sets **Rooms server** to that name exactly as `ROOMS_ADDRESS` has it (with
`:port` if the server isn't on 19532): each game signs its login with the name it was
given, and the server turns away a login signed for another (`login refused`, below). The
server only tells games where to find each other: whoever hosts still needs UDP 9103
reachable, as without Rooms ([Port mapping](#port-mapping)), and band3-rooms checks that for
you ([Checking your port](#checking-your-port)). Its README has every setting.

**The Rooms menu** is drawn as band3's pause menu is: **YOUR CODE** and your code, large,
then **JOIN A FRIEND**, **CHECK PORT** (once online, with a server that checks ports) and
**CLOSE**, and small lines with the server and the connection's state, and whether friends
can reach your game (`Port 9103: open`). Open it with **F10** (`bind_liveless_rooms`), with **Rooms** in the pause menu
(Escape), or once online with **Xbox Live Options** → **Invite Friends** in the overshell.
Give your code to the players who'll join you. Codes are 1-8 letters and digits in either
case. While there's no code the menu says what the connection is doing (**CONNECTING...**,
**RECONNECTING IN 10 S**) or what went wrong.

<img src="images/rooms-menu.png" alt="Over the darkened main menu, Rock Band 3's pause container: YOUR CODE, HOST0001 in large yellow letters, JOIN A FRIEND selected, CLOSE, and 127.0.0.1, logged in" width="400"> <img src="images/rooms-code-entry.png" alt="Join a Friend in the same container: HOST00 typed so far over a 6 by 6 grid of letters and digits, then Delete and Done" width="400">

If the connection drops, band3 reconnects by itself (5 s, then 10, 30 and 60 s apart);
**RECONNECT**, in the menu while disconnected, tries now. It doesn't retry when the server
refused the login: that needs a fix on your side.

To join someone:

1. Open the menu and pick **JOIN A FRIEND**: an on-screen keyboard of letters and digits
   opens. Enter the host's code with the controller (or type it on a keyboard) and pick
   **Done** (Start, or Enter). Do it from the menus, not during a song.
2. The menu closes and a banner at the top of the screen follows the join ("Asking for
   HOST0001...", then "Joining host..."). If your game isn't online yet, band3 takes it
   online first, as **Play on Xbox Live** in your overshell does ("Going online to
   join..."). With Rock Band 3 Deluxe, its rule for going online applies: only with the
   standard four slots (guitar or keys, drums, vocals, guitar or keys), or it shows its
   warning in your overshell and the join stops. Fix the slots and join again.
3. Your game joins the host's band, as when accepting an invite on a console. Then
   you both pick the same mode: Play Now → Quickplay → **Choose Songs**. The host waits
   ("Waiting for Xbox LIVE Players...") until the player who joined picks it too.

- **With a controller:** the d-pad moves, A picks, and B goes back (to the pause menu, if
  you came from it). On the keyboard X deletes a character and B gives up. The game reads
  no buttons while the menu is open.
- **Ports:** joins by code always go to UDP 9103, as RB3Enhanced's do, so the host keeps
  `liveless_port` at 9103 (the menu warns otherwise), forwarded by band3
  ([Port mapping](#port-mapping)) or by hand. `liveless_external_ip` isn't needed: the server
  supplies the public address. Players behind the same public address join over the local
  network.

#### Checking your port

A friend's join fails on the friend's side when the host's UDP port is closed, so band3-rooms
checks it: each time your game goes online, once the router has been asked to open the port
([Port mapping](#port-mapping), up to 10 s), band3 asks the server to send one test datagram
to your public address on `liveless_port`, and the Rooms menu's bottom line says what came of
it:

| Line | |
|---|---|
| `Port 9103: checked once you're online` | not checked yet: it is when you go online |
| `Port 9103: opening it on the router...` | just online: band3 is asking the router to forward the port, and checks once it has (or 10 s on) |
| `Port 9103: checking...` | the server was asked; the datagram has 3 s to arrive |
| `Port 9103: open` | it arrived: friends elsewhere can reach your game |
| `Port 9103: closed` | it didn't. A banner says so too: "Friends can't reach you: UDP 9103 is closed. Forward it on your router." See [Port mapping](#port-mapping) |
| `Port 9103: this server can't check it` | the server isn't band3-rooms, or is an older one (RBEnhanced's has no check): band3 doesn't ask |

**CHECK PORT** in the menu checks again, after fixing the router say. The server takes one
check a game every 30 s, so a second one that soon waits (the menu says how long). The
check only goes to the address your game connected to the server from, never anywhere else,
and band3 keeps the datagram from the game. Through the server's own network (a band3-rooms
at home, played at home) the check reaches your game over the local network, so it says
open whatever the router does: it means something only for a server elsewhere.

The log's `rooms:` lines say each check and its result (`rooms: UDP port 9103 is open: the
server's datagram came in 41 ms`).

#### Errors

What the Rooms errors (in the menu, or a banner) mean (✓: band3 connects again by itself,
as above):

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
| `the game isn't online yet: Play on Xbox Live first` | a join while the game is offline: before Play on Xbox Live, or after leaving it |
| `a code is 1-8 letters and digits` | the code is empty, longer than eight characters, or contains something other than ASCII letters and digits |
| `no game with code <code>` | no one is logged in with that code: check it with the host, whose game must be running with Rooms on |
| `join denied (reason <n>)` | the server turned the join away for a reason band3 doesn't know |
| `the server gave no address for <user>` | the server found the host but gave no address to reach them at |
| `go online first: the check is of the port the game plays on` | **CHECK PORT** before going online, or after leaving it |
| `checked a moment ago: try again in <n> s` | **CHECK PORT** within 30 s of the last check, which the server would ignore |

The log's `rooms:` lines follow the connection: logging in, with the code and public
address, what each join did, and each port check.

## RB3Enhanced compatibility

### Script functions

band3 gives the game's scripts RB3Enhanced's functions, so mods written for RB3E (Rock
Band 3 Deluxe among them) can call them: `rb3e_get_song_name`, `rb3e_get_artist`,
`rb3e_get_album`, `rb3e_get_genre` and `rb3e_get_origin` (each takes a song ID),
`rb3e_get_song_count`, `rb3e_set_venue` (for this session; `forced_venue` keeps its
value), `rb3e_local_ip`, `rb3e_api_version` (1, the RB3E API band3 follows),
`rb3e_build_tag` (`built into band3 (API 1)`, which Deluxe's main menu shows after
"RB3Enhanced"), `rb3e_commit`, `rb3e_is_emulator` (1), `rb3e_send_event_string`,
`rb3e_change_music_speed`, `rb3e_change_track_speed` and their `rb3e_get_` pairs (the
`song_speed` and `track_speed` settings, for this session) and
`print_debug`, which logs its argument. API 1's queries read the song being played:
`rb3e_get_track_count`, `rb3e_get_track_type` (takes a track index) and
`rb3e_has_track_type` (a track type), and, for a track type and difficulty,
`rb3e_get_game_gem_count`, then for a gem of that list `rb3e_get_game_gem_time_ms`,
`rb3e_get_game_gem_time_tick` (a 5th argument of 1 gives when the gem's sustain ends)
and `rb3e_get_game_gem_slots`. 22-fret pro guitar and bass find the 17-fret track, as
on RB3E. Outside a song they give -1, and `rb3e_has_track_type` 0.
`rb3e_relaunch_game` starts band3 again with the same command line (a minimized test run
stays minimized; the new one waits for this one to close) and closes this one. `rb3e_delete_songcache` deletes the song cache the
game mounted (`songcache`, or Deluxe's `rbdxcache`, in the user data root) the next
time band3 starts, since the game has it open. With `http_allow_scripts` on, the web
server's `/execute` runs them, e.g. `{print_debug {rb3e_get_song_name 1009}}`.

### Rock Band 3 Deluxe

Rock Band 3 Deluxe only uses those functions when its scripts see `RB3E` defined, as
RB3E's loader does. With `rb3e_mode` (on unless you turn it off, then restart) band3
defines `RB3E` and `RB3E_HAS_VERSION`: Deluxe then shows its RB3E version line, offers its
party mode (which shows this PC's address for the web page above) and looks songs up
through these functions, and its "Clear and reboot game" after a Deluxe update clears the
song cache and restarts band3.

Deluxe checks `rb3e_api_version` first and, if it isn't the version it expects, says at
every start that RB3Enhanced needs updating and leaves those features off. band3
answers 1, as RB3E's nightlies have since 2026-10-11; Deluxe builds from before then
expect 0, so on those the prompt means Deluxe needs updating, not band3.

### Modifiers and options

band3 also adds RB3E's six modifiers to the game's (Options → Modifiers, and Deluxe's
menus), with or without `rb3e_mode`: Black Background (no venue), Force HOPOs, Mirror
Mode (green and orange, red and blue swapped), Gem Color Shuffle (gems drawn in random
colours), Gem Shuffle (each chord's lanes shuffled) and Double Bass (expert drums play
the 2x bass pedal notes).

As with RB3E, keys on guitar is always unlocked: the overshell's part list offers keys to
a guitar without the career unlock. (RB3E's other always-on patches are already in: the
8000-song limit, and the song blacklist, whose check TU5 itself no longer makes.)

As RB3E's `SongSort` does, the Music Library's sort by **Source** gives every song source
a heading of its own. The game only knows its own (Rock Band 3, 2 and 1, the Green Day and
LEGO games) and puts any other `game_origin`, Rock Band 3 Deluxe's Rock Band 4, Rivals,
Beatles and customs sources among them, under Newly or Previously Acquired. Each one now
sorts under its own heading, named as Deluxe names it, in the order songs with it
were first sorted. DLC and Rock Band Network songs (`rb3_dlc`, `ugc_plus`) stay where the
game puts them. The Song Source filter needs none of this: it lists every source either way.

RB3E's fixes for the game's own bugs are in too, always on
([src/Hooks/rb3e_fixes.cpp](../src/Hooks/rb3e_fixes.cpp)):

- a 22-fret pro guitar no longer overruns a debug count of the frets hit, which RB3E
  blames for the old random 22-fret crashes;
- talkies (spoken vocal phrases) can't get stuck unhittable for a whole song from vocal
  energy values the game leaves unset;
- the venue's lighting cues from a song restarted or quit partway are dropped when the
  next song starts, instead of holding up its lights (and the Stage Kits');
- the venue's fog reaches Stage Kits the game doesn't see as a controller, such as Picos;
- the pause menu shows when a controller plays a part it isn't made for.

So are RB3E's script checks: `{set}` of something that isn't a variable or property, and
`{elem}` or `{set_elem}` of something that isn't an array or at an index outside it, give 0
and log a warning once for the script line, where the game would read or write memory it
shouldn't.

Two of RB3E's options are settings too (Settings > Gameplay > Unlocks, both off by default):
`unlock_clothing` unlocks every piece of clothing, tattoo and face paint and the video
venues without earning them, and `gold_on_all_difficulties` lets gold stars be earned
below expert, from the next song.

### Scene objects, old meshes and custom characters

RB3E's Milo scene mods are in too ([src/Hooks/milo_scene.cpp](../src/Hooks/milo_scene.cpp),
[custom_characters.cpp](../src/Hooks/custom_characters.cpp)). Like other
[loose files](settings.md#loose-files-mods), each goes in the game data folder or the user data
root's `game` folder, and nothing changes without them.

- **One object of a scene.** A file at the scene's path without `.milo_xbox`, then the object's
  name, replaces that object (a mesh, texture, material...) as the scene loads:
  `char/main/shared/gen/prefabs/x.tex` replaces `x.tex` in `char/main/shared/gen/prefabs.milo_xbox`.
  The file is the object's data, as MiloEditor exports it. A scene inlined in another has its
  objects looked for under the outer file's folder: the overshell's player panel is in
  `overshell.milo_xbox`, so its objects go in `ui/overshell/gen/overshell/`. With
  `log_level = debug`, the log names each scene's folder once (`Scene objects: ...`), and each
  replaced object is logged as `Scene object: ...`. Objects saved little-endian (Guitar Hero 2
  and older) are read too.
- **Old meshes.** Meshes from Guitar Hero II (Xbox 360), Rock Band 1 and Rock Band 2, saved at
  revision 34, keep their shape instead of tearing.
- **Custom heads.** Some prefabs hide their head, being whole in one scene (Rock Band 3
  Deluxe's Big Smoke, Isaac and She-Ra among them). With
  `char/main/head/<male|female>/gen/head_custom.milo_xbox`, they wear that as their head.
- **Custom characters.** Each `char/main/custom/characters/gen/<name>.milo_xbox` becomes a
  session musician: it's in the overshell's Characters list, after the other prefabs and
  named as its file is, and can be picked for the band. Make one from a glTF model with
  [glTFMilo](https://github.com/ihatecompvir/glTFMilo) (`glTFMilo.exe <model.glb>
  prefab_<name>.milo_xbox xbox --type character`), and install the `char_hook.dta` script it
  ships as its instructions say: it hides the parts of a character's outfit that a glTFMilo
  character replaces.
  - The name must start with `prefab_`, as the game's prefabs do, and have only letters,
    digits, `_` and `-`, up to 63 of them. A name the game's prefabs already have is skipped,
    with a warning.
  - Its portrait is `gen/<name>.bmp_xbox` beside it. Rock Band 3 Deluxe's Characters list
    loads portraits itself, from `char/prefab/images/gen/<name>_keep.bmp_xbox`, so with
    Deluxe put a copy there.
  - A saved character description (a BandCharDesc) at `gen/<name>`, no extension, is read
    into it if there is one.
  - Each character's scene is loaded whole when it's on stage, into the game's memory, which
    a song can fill (see `main_heap_size` and `char_heap_size` in the
    [settings reference](settings-reference.md)): a few large characters at once may not fit.
  - Each one added is logged as `Custom character: <name>`.

### Hiding characters

The **Characters screen** (Settings > Game, in the launcher and in game) lists the characters
Rock Band 3 Deluxe and the custom characters folder add. A hides or shows one and saves; the
game's own 19 can't be hidden, so it can always fill its slots. Search and Show narrow the list,
and the two rows above it hide or show everyone listed. It fills in once the game has run: the
game writes `band3_characters.json` to the user data folder as it starts.

A hidden character (`hidden_characters`, names separated by `;`) stays in the game, as saved
characters are looked up by name:

- It's out of the game's character lists from the next time one opens.
- It isn't picked for the session musicians. If the slots hold one when it's hidden, they're
  picked again; a character already on stage stays until the game next updates its characters.
- A stand-in assigned in Manage Band shows a replacement of the same gender, the same one each
  time. The log says `Hidden characters: <name> shows as <replacement>`. Show it again and the
  slot's back. A player whose saved character is hidden starts as someone from the slots.
- Manage Band's list of stand-ins still names it, as that text is the save's.
- Hiding is yours alone: other players see their own choices, and a character of theirs you've
  hidden shows as its stand-in for you.

### Song source icons

As RB3E does (its `GameOriginIcons`), band3 shows an icon at the left of each song in
the song list for the game or pack the song came from: Rock Band 3, Rock Band 2, The
Beatles, a track pack, customs and so on, from the song's `game_origin`. It's on unless
`game_origin_icons` (**Song source icons**, Settings > Gameplay) is off, and needs two things
band3 doesn't ship:

- the icons, `ui/resource/game_origins/<origin>.png`, which Rock Band 3 Deluxe has (over
  a hundred of them). A song whose origin has no icon shows none.
- a song list with a mesh slot named `game_origin_icon` in its rows, which neither the
  game's nor Deluxe's has yet. RB3E's edit of the game's
  `ui/resource/list/gen/list_song_select_browser.milo_xbox` adds one; put it in the game
  data folder at that path, as a [loose file](settings.md#loose-files-mods).

The log says how many origins' icons it loaded each time the song list opens, and with
`log_level = debug`, the slots the loaded song list has. Turning the setting off takes the
icons away the next time the list redraws.

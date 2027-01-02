# Integrations

band3 implements much of [RB3Enhanced](https://github.com/RBEnhanced/RB3Enhanced)'s
behavior natively, so tools and mods written for RB3E (including
[Rock Band 3 Deluxe](https://github.com/hmxmilohax/rock-band-3-deluxe)) work with it. This
page covers Stage Kits, a CRT TV, Home Assistant, Discord, scrobbling, the web page and RB3E
compatibility; online play is in [Playing online](online.md).

The settings are in Settings > Lights and Settings > Other Apps, on the
launcher or in game, unless noted.
[Settings reference](settings-reference.md) lists every one. How things work, the web API and
the test tools: [Integrations internals](dev/integrations-internals.md).

## Network events (Stage Kit, song and venue info)

Set **Send RB3E events** (`events_enabled`, Settings > Lights > RB3E events) to **On** to send RB3Enhanced-compatible
events over UDP: Stage Kit lighting, the song, band, venue and screen, and Rock Band 3 Deluxe's
`rb3e_send_event_string` data. Existing receivers (Stage Kit lighting bridges, RB3E
dashboards) work unchanged.

**If receivers see nothing** (common with VPN or virtual adapters): set **Send to**
(`events_target`, 255.255.255.255, the local network, by default) to your subnet's broadcast
address (e.g. 192.168.1.255) or one device's IP, then restart. The port is `events_port`,
21070.

## Stage Kit lights

band3 lights Stage Kits itself, as YARG does, so a kit needs no RB3E Dashboard or bridge in
between. The game's lighting goes to every kit band3 can reach. Settings > **Lights** (on the
launcher and in game) lists them. Its **Test lights** page has the dashboard's test controls
(colors, fog, strobe, LED patterns, a chase), for one kit or all (**Kit to test**), until the
song's next lighting command.

- **USB** (**USB Stage Kits**, `stagekit_usb`, on by default): Santroller Stage Kits in HID
  mode and Xbox 360 Stage Kits. A kit isn't a player and doesn't take a controller's place,
  but an Xbox 360 kit does take one of Windows' four XInput slots, shared with Xbox 360
  instruments. A Santroller kit in HID mode takes none.
- **Wireless, Pico W** (**Wireless Stage Kits**, `pico_discovery`, on by default): the
  [RB3E Dashboard's](https://github.com/idio-sync/rb3e-stagekit-networked) Pico W firmware.
  Picos follow the game through the [network events](#network-events-stage-kit-song-and-venue-info),
  which band3 sends while a Pico is found (**Send RB3E events**' **Auto**, the default). A Pico answers
  whichever program found it last, so turn this off while the dashboard itself runs.

**Wi-Fi hotspot:** where there's no Wi-Fi for the Picos to join, band3 can run its own network
while it runs (**Wi-Fi hotspot**, `wifi_hotspot`, Settings > Lights). Set a **Password** of 8
to 63 characters (it doesn't start without one) and, if you like, a **Network name** (`band3`
by default). Phones can join it too: the Music Library's QR code then shows its name and
password.

- **Windows:** needs a Wi-Fi card that can cast to a wireless display, but no internet
  connection.
- **Steam Deck (Linux):** on 2.4 GHz, the only band a Pico W can join. The Deck leaves the
  network it was on until band3 quits or the hotspot is turned off, and the QR code can't show
  phones how to join.
- Not through Proton.

**Black background:** the kits' lighting comes from the venue, so with no venue (the Black
Background modifier, or `forced_venue = none`) they stay dark. **Lights with Black
Background** (`black_background_lights`, Settings > Lights) instead plays the song in a video venue drawn
black, with the band hidden, so the kits light as usual. It costs what a venue costs. A forced
venue still wins.

How it works: [internals](dev/integrations-internals.md#stage-kits).

## CRT TV (Groovy_MiSTer)

band3 can play on a CRT TV through a [MiSTer](https://github.com/MiSTer-devel) running the
[Groovy_MiSTer](https://github.com/psakhis/Groovy_MiSTer) core: it sends the game's picture
and sound over the network, and the MiSTer turns them into a real NTSC 480i or PAL 576i signal
(**Video standard**, `crt_video`). The PC's window keeps its own picture. The settings match
[MiSTer_GroovyRelay](https://github.com/idio-sync/MiSTer_GroovyRelay)'s, so a CRT already set
up for the relay needs the same values here. They're in Settings > Display > **CRT TV
(MiSTer)**, with the native renderer (`renderer native`, the Windows default).

1. Load the Groovy core on the MiSTer.
2. Turn on **Play on CRT TV** (`crt_output`) and set the **MiSTer address**
   (`crt_mister_address`). band3 keeps asking until the MiSTer answers.
3. Run the game's calibration again for the CRT, and save it as a
   [calibration preset](settings.md#calibration-presets) if you also play without it. While connected, the game runs at the CRT's
   59.94 fields a second (50 with PAL) in place of `frame_cap`, one frame a field as on a 360,
   and each frame reaches the TV a fixed delay after it's drawn.

**Fit to 4:3** (`crt_aspect`): Rock Band 3 has no 4:3 layout of its own. The default,
**Rearranged for 4:3** (`relayout`), fills the screen everywhere: the middle of the venue or of
the scene behind a menu, with the tracks, the HUD and the menus' pieces moved in and scaled to
fit inside the CRT's **Safe area** (`crt_safe_area`). **Letterbox** is what a 360 on a 4:3 TV
shows; **Crop** the middle 4:3; **Squeezed** (`anamorphic`) is for a 16:9 CRT.

<img src="images/crt-letterbox-vs-relayout.jpg" alt="20th Century Boy on the CRT at 4:3: letterboxed, everything at three quarters between bars, beside rearranged, the venue filling the screen and the track at full size with the meter, score, lyrics and title moved in from the 16:9 edges" width="640">

<img src="images/crt-relayout-4parts.jpg" alt="Four parts rearranged for 4:3: guitar, drums and keys tracks scaled to fit side by side, the vocals' strip across the top, the meter and score inside the safe area" width="320">

The CRT's picture as the TV shows it (480 lines at 4:3): one player letterboxed and
rearranged, and four parts rearranged.

- The picture's size and position (`crt_h_size`, `crt_v_size`, `crt_h_offset`,
  `crt_v_offset`) are the relay's `picture_h_size` and the rest. **Calibration pattern**
  (`crt_pattern`) shows the relay's grid and safe areas in place of the game while you set them.
- **Flicker filter** (`crt_flicker_filter`) softens thin lines on the interlaced picture, as a
  360 does. If moving pictures comb, try the other **Field order**.
- **Sound on the CRT** (`crt_audio`) sends the game's sound to the MiSTer too, in stereo. The
  PC still plays it; mute it (`audio_mute`) to hear the CRT's alone.
- band3's own menus (its pause menu, the in-game settings, the on-screen keyboard, the Rooms
  menu, online play's boxes and banners) show on the PC's window only.

How it works: [internals](dev/integrations-internals.md#crt-tv).

## Home Assistant

band3 can tell [Home Assistant](https://www.home-assistant.io) what the game is doing, as the
RB3E Dashboard does, without running the dashboard. Use either way, or both:

- **MQTT**: band3 shows up in Home Assistant as a device, "band3 (*your PC's name*)", with
  entities for the song, artist, venue, score, screen, band and more, found automatically.
  Home Assistant can also [control the game](#controlling-the-game) this way.
- **Webhook**: band3 POSTs the dashboard's webhook payloads when a song starts, ends or
  changes, so an automation written for the dashboard works unchanged.

The settings are in Settings > Other Apps > Home Assistant (`ha_*` in `band3.toml`, or
`[homeassistant]` without the `ha_` in the older `band3_config.ini`). All of them need a
restart.

### Setting up MQTT

1. In Home Assistant, install the **Mosquitto broker** add-on (Settings → Add-ons → Add-on
   store) and start it, then add the **MQTT** integration (Settings → Devices & services),
   which usually finds the broker by itself.
2. Make a Home Assistant user for band3 (Settings → People → Users). The Mosquitto add-on
   accepts Home Assistant's users.
3. In band3, set **MQTT broker** (`ha_mqtt_host`) to Home Assistant's address (e.g.
   `homeassistant.local` or `192.168.1.10`), and **MQTT user name** and **MQTT password** to
   that user's. Leave **MQTT port** (1883) and **Discovery prefix** (`homeassistant`) alone
   unless you changed them in Home Assistant.
4. Restart band3. The device appears under the MQTT integration.

The password is stored as plain text in `band3.toml`. The launcher and the in-game settings
mask it, and band3 never writes it to the log.

### Entities

Sensors for the song (with its artist, shortname and length as attributes), artist, venue,
score, screen, band (each player's part and difficulty) and song progress, and whether a song
is playing or paused. Home Assistant names them after the device, e.g.
`sensor.band3_desktop_abc_song` on a PC named DESKTOP-ABC. The song, artist and score keep the
last song's after it ends. The entities are unavailable while band3 isn't running, even after a
crash. Every entity and its MQTT topic: [internals](dev/integrations-internals.md#home-assistant-entities).

With **Stage Kit lights** (`ha_stagekit`) on, band3 also reports what it sends to a Stage Kit:
each color's lit LEDs, the strobe and the fog. These change many times a second during a
song, so keep them out of Home Assistant's recorder, in `configuration.yaml`:

```yaml
recorder:
  exclude:
    entity_globs:
      - sensor.band3_*_stage_kit_*
      - binary_sensor.band3_*_stage_kit_*
```

Turning **Stage Kit lights** off removes these entities the next time band3 connects.

### Controlling the game

With **Allow Home Assistant control** (`ha_commands`, on by default) these appear on
the same device too:

- **Pause** and **Resume**: pause the song as Start does (resume with Start on your
  instrument as always, or **Resume**). Resume doesn't close band3's own pause menu (Escape).
- **Pick song**: highlights a song in the Music Library, which has to be open, by its
  shortname (`everlong`) or its exact title. It doesn't start it.
- **Force venue**: the venue for every song from the next one, until band3 closes, like RB3E's
  `rb3e_set_venue`. Changing the venue in Settings replaces it.
- **Volume** and **Mute**: band3's own volume over everything it plays. Back to 100 % and
  unmuted at every start.
- **Quit band3**: closes band3, even mid-song. Only with **Allow quitting band3**
  (`ha_commands_quit`, off by default).
- **Last command**: how the last command went, e.g. `pause: no song playing`.

A command that can't run now (Pause outside a song) does nothing, and **Last command** says
why. band3 ignores commands published **retained**. Details:
[internals](dev/integrations-internals.md#home-assistant-commands). To browse the library from a
phone, band3's own [web page](#web-server) is better; a dashboard can link to it
(`http://<PC>:<http_port>/`).

An automation that pauses the song when the doorbell rings, if one's playing (the entity ids
are for a PC named DESKTOP-ABC):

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

Turning **Allow Home Assistant control** off removes these entities the next time band3
connects.

### Connection state

The web server's `/status` has the MQTT connection's state in `ha_state`:

- `off`: no MQTT broker set.
- `connecting`, then `connected`: all's well.
- `retrying in N s`: the broker couldn't be reached or the connection dropped. band3 keeps
  trying.
- `refused: <reason>`: the broker turned band3 away (`bad user name or password`, `not
  authorized`). Fix the setting and restart: band3 doesn't try again until then.

The log's `ha:` lines say when band3 connects, why it couldn't, and what went wrong with the
webhook. Retry timing: [internals](dev/integrations-internals.md#home-assistant-connection).

### Webhook

Set **Webhook URL** (`ha_webhook_url`) to a Home Assistant webhook,
`http://<home assistant>:8123/api/webhook/<webhook id>`, and restart band3. It POSTs these as
JSON, as the RB3E Dashboard does:

| When | Payload |
|---|---|
| a song starts | `{"type":"state","status":"playing"}` |
| a song ends (you leave its results) | `{"type":"state","status":"menu"}` |
| the song changes | `{"type":"song","name":"<title>"}`, sent before `playing` when a song starts |

The dashboard's `HomeAssistant/rb3e_lighting.yaml` automation, which dims a light during each
song, works unchanged with webhook id `rb3_event`; a copy is in
[home-assistant/rb3e_lighting.yaml](home-assistant/rb3e_lighting.yaml). The webhook doesn't
need MQTT; with both set, both run. A POST that fails isn't retried, and the log says why
(`ha: webhook: HTTP 404`).

## Discord Rich Presence

Turn on **Discord status** (`discord_enabled`, Settings > Other Apps > Discord, then restart)
to show the current song as Discord Rich Presence. It talks to the Discord desktop app
directly; no companion app is needed. Friends can also join your game from Discord:
[Ask to Join](online.md#ask-to-join).

## Scrobbling (Last.fm, ListenBrainz)

band3 can tell [Last.fm](https://www.last.fm) and [ListenBrainz](https://listenbrainz.org) the
songs you play (Settings > Other Apps > Scrobbling, then restart). When a song starts it shows
as "now playing". When it ends, it's scrobbled if you played it for half its length or 4
minutes, whichever comes first (songs of 30 seconds or less never count); a song you quit early
doesn't count.

- **Last.fm**: turn on **Last.fm** (`lastfm_enabled`), then select **Last.fm account** below
  it. Last.fm opens in your browser to ask whether band3 may scrobble to your account; allow it
  within 10 minutes, and the row says "Signed in as" your Last.fm name. You sign in once.
  Select the row again to sign out, or to sign in as someone else.
- **ListenBrainz**: turn on **ListenBrainz** (`listenbrainz_enabled`) and paste your user token
  from [listenbrainz.org/settings](https://listenbrainz.org/settings/) into **ListenBrainz
  token**. **Check token** below it asks ListenBrainz whether it's right, and whose it is.

If a service can't be reached, the listens are sent again later, but only while band3 runs:
those still waiting when you quit are lost. The log's `Scrobbling:` lines say what was sent and
why anything wasn't; they never show your token or session.

The nightly builds come with band3's Last.fm API key. A build of your own needs one at
configure time ([Building](building.md#lastfm-api-key)), or you can use an API account of your
own: make one at [last.fm/api/account/create](https://www.last.fm/api/account/create), give its
key and shared secret in Settings > Advanced > Developer settings (`lastfm_api_key`,
`lastfm_api_secret`), then restart and sign in again. ListenBrainz needs no key.

## Web server

Turn on **Web song browser** (`http_enabled`, Settings > Other Apps, then restart) and band3
serves a web page on port 21070 (`http_port`) to this PC and the local network. The Music
Library shows its address at the top, with a QR code a phone can scan (**QR code in Music
Library**, `http_qr_code`, turns that off). **Web access** (`http_address`) set to
**This PC only** keeps it to this PC, and hides the QR code. Windows asks once whether to let
band3 through the firewall: allow it on private networks for other devices to reach it.

<img src="images/web-song-browser.png" alt="The web song browser" width="520">

The page lists the song library with album art and part difficulties, searchable and sortable.

- **Select** highlights a song in the game's Music Library, which has to be open.
- **Filters** narrows it by parts (keys, pro, harmonies), difficulty, genre or decade.
  **Random** picks one of the songs showing.
- A banner says what the game is doing: during a song, which, how far in, and the score.
- **Duplicates** lists songs in more than one package ([Duplicate songs](#duplicate-songs)),
  and **RhythmVerse** searches custom songs to download ([RhythmVerse](#rhythmverse)).
- **History** lists the songs you've finished, and the library sorts and filters by them
  ([Score history](#score-history)).

It answers RB3Enhanced's API, so RB3E's page and tools written for it work too, and an
`rb3e_index.html` at `game:\` (the user data root's `game` folder, or the game data folder)
replaces band3's page. Two settings are in Settings > Advanced:
**Allow web scripts** (`http_allow_scripts`, off) lets the API run DTA scripts, which
anyone on the network could then do. **Other sites (CORS)** (`http_allow_cors`) is for pages
served from elsewhere. Every endpoint: [internals](dev/integrations-internals.md#web-api).

### Party queue

Run a Rock Band party from phones: guests scan a QR code to request songs and sign up for
instruments, and you manage the night from your phone.

1. Turn on **Party queue** (`party_queue`, Settings > Game > Party) and **Web song browser**
   (`http_enabled`, Settings > Other Apps), then restart if the web server was off.
2. Open `/host` on your phone and sign in with the **Host PIN** from Settings > Game > Party.
3. The game window displays the QR code and upcoming lineup (see below). For a second display,
   open `/board` at the same address.

Until a host signs in, guests can submit requests, but the game behaves normally -- no queue
screen, no locked menus, and no automatic song starts.

#### How guests request songs

- **Fair turns:** The next song comes from whichever guest has waited longest, so back-to-back
  requests from one person spread out as others join in. A guest signed up for the same instrument
  across several songs can have later slots reassigned to someone with fewer turns (their own
  requests, the next song up, and host picks are never reassigned). Guests can have up to 3 songs
  in the queue by default; all limits are configurable on `/host`.
- **Finding a song:** Guests search by title or artist and filter by instrument, difficulty, genre,
  and decade. **Surprise me** picks a random match, skipping songs already queued or played while
  other options remain.
- **Difficulty:** Guests can pick their difficulty when signing up; band3 remembers it per
  instrument and shows it next to their name.
- **"You're up!" alerts:** As the previous song ends (or when the host starts the next one),
  upcoming players see a full-screen "You're up!" prompt showing their instrument and bandmates
  (the TV shows this too, in case a phone is locked). Tapping **Alert me when I'm up** chimes on
  their turn and keeps the screen awake; if they lock the phone or switch apps, tap the page upon
  returning to re-enable it. Guests who joined [over the internet](#hosting--remote-access) get a
  notification instead, even with the phone locked.
- **Switching phones:** Names are tied to the phone that joined. If a guest switches devices or
  clears their browser, tap **Let them back in** next to their name on `/host` so they can reclaim
  it. Guests added manually by the host can claim their name right away.

#### Hosting & remote access

- **The host page (`/host`):** Start the next song (automatically exits results or the main menu
  and selects it), open the song list, pause, adjust volume and venue, reorder or remove songs,
  assign anyone to any instrument, add guests without phones, and block disruptive guests (blocked
  phones can't rejoin under another name).
- **Co-hosts:** Anyone with the Host PIN can sign in on up to 8 phones. **Sign out the others**
  disconnects other hosts, as does **New party**; host sessions don't carry over to another night.
- **Joining over the internet:** Normally guests need to be on your local network. With **Let
  guests join over the internet** (`party_online`, in Settings > Game > Party or on `/host`), the
  QR code opens the guest page through band3's relay server so phones can join without your Wi-Fi
  password:
  - Currently requires an access key (**Online access key**, `party_online_token`).
  - Guest names, song requests, and your song list pass through the server in memory while the
    party is active and are cleared when turned off (or 15 minutes after band3 closes). Album art
    isn't uploaded.
  - Anyone with the link can request songs. Enable **Ask me before someone new joins** on `/host`
    to approve newcomers, or press **New code** to invalidate the old link and QR code for anyone
    not already joined.
  - **Alert me when I'm up** sends a notification when it's a guest's turn, on Android and on
    computers. The phone gets a test one right away; until that has arrived, the page keeps to the
    chime. iPhones only chime for now. Notifications go through the browser maker's service (Google,
    Mozilla, Microsoft, or Apple), encrypted so that it can't read them.
  - `/host` stays local-only -- nobody can access host controls from the online guest page.
  - If the server connection drops for 30 seconds, the QR code falls back to your local network
    address, and guests on Wi-Fi get a link to continue under the same name.
  - band3 opens an outbound connection, so no router port forwarding is needed. Traffic is light
    (only diffs are sent -- roughly 4 MB across 60 phones in a stress test, mostly the cached page).
  - To self-host, run `band3-party` from
    [band3-rooms](https://github.com/idio-sync/band3-rooms) and set `party_online_server`.

#### How songs play & flow

- **Auto-starting songs:** The next queued song starts automatically 20 seconds after the results
  screen appears, or 20 seconds after a request arrives while on the song list. Requires a
  connected instrument/controller, won't leave the main menu (open the song list first), and pauses
  while the active player's overshell menu is open. Using the Remote or backing out of part select
  pauses auto-start until you start a song. Toggle **Start the next song automatically** or adjust
  the delay on `/host`.
- **Automatic parts & names:** When a queued song starts, band3 assigns each player their signed-up
  instrument and difficulty on a matching controller (anyone who didn't specify a difficulty picks
  it; unassigned controllers pick both). Two guitar controllers stick to whoever used them last, or
  default to guitar first and bass second. Vocals only assign to a mic controller; without one,
  band3 adds a vocalist automatically (like **All Instruments Mode**) so instrument players aren't
  forced onto vocals. Players can still back out and change their part while others are choosing.
  Guest names replace player profile names once parts are chosen and during songs.
- **Joining & dropping out:** With menus locked, pressing Start on an idle instrument joins the
  band -- even mid-song, letting them choose part and difficulty while others keep playing. Hold
  Start for 2 seconds to drop out (on the queue screen, Start opens the player menu with **Drop
  Out** instead). The host page also lets you join or drop any of the four slots (useful if a
  controller dies); the last player can't drop out. Host settings let you toggle mid-song join and
  whether joining pauses the song.
- **Idle players:** During part select, if a player does nothing for 30 seconds while someone else
  is ready, band3 warns on screen and then drops them so the song isn't held up. Configurable or
  disableable on `/host`.
- **Skipped songs:** If a song can't be started (for example, hidden by a library filter), band3
  retries once and then skips it. The TV notes the skip, and `/host` shows why with a **Put back**
  button.
- **No Fail:** Enabled automatically for queued songs unless turned off on `/host`. Like the game's
  own No Fail modifier, those runs don't count as personal bests in Score history.

#### On-screen queue & locked menus

- **The queue screen:** Whenever songs are queued, the queue screen replaces the song list (waiting
  until 3 seconds of no controller input so it doesn't interrupt browsing) and covers the results
  screen 12 seconds after a song ends. It displays the countdown to the next song, upcoming songs
  with estimated wait times, assigned and open instruments, and a large QR code. While over the
  song list, the next song's preview plays softly in the background (low-passed, without vocals).
  - Menus stay locked while the queue screen is visible (even if **Lock the menus** is off), though
    the bottom player panels still respond to Start for joining or opening profile/character/options
    menus.
  - Use **Hide the queue screen** on `/host` to return to the unlocked song list and pause
    auto-start, or **Show the queue screen** to display it even with an empty queue (either lasts
    until the next song). Any Remote button press also hides it for 12 seconds.
- **During a song:** A compact QR code and next-song ticker sit below the score; in the final
  minute, it switches to the next lineup so players can get ready. Toggle either overlay, move it
  to a corner, or resize it under the host page's Settings tab.
- **Locked menus:** Signing in as host locks menu navigation while songs are queued (an empty queue
  behaves normally). While locked, instruments and pads work during songs (except Start) and for
  joining, picking part/difficulty, and dropping out, but can't wander off into menus. Use
  **Remote** on `/host` to navigate menus as any connected player. The mouse still works everywhere
  except on the queue screen. Uncheck **Lock the menus** on `/host` -- or turn off Party queue in
  band3's settings (Escape) -- to unlock immediately.

#### Before guests arrive

- Join at least one instrument to the band before signing in as host (the Remote needs an active
  player to send button presses through).
- Test joining and dropping out mid-song on each instrument you'll have out.
- Start one song from `/host` and let it finish to confirm your setup works. If Remote presses don't
  register, set **Press as** on the Remote to an active player.

While Party queue is active, guests' phones can't access library **Select**, RhythmVerse downloads,
or scripts (this PC still can at `/library`). The queue survives restarts for up to 12 hours.

### Score history

With **Score history** (`score_history`) on, the default, band3 keeps each player's results
whenever a song is finished: score, stars, notes hit, longest streak, overdrive deploys, solo
and unison results, the part and difficulty, the song's speed and the modifiers on. They're kept
in `score_history.jsonl` in the user data folder, for every player, guests included. A song
quit or failed isn't kept, nor one played on autoplay.

- The web page's **History** tab lists the latest runs; a song's details show its best per
  part, its score over time and every run.
- The library sorts by **Last played**, **Most played** and **Least played**, and **Filters**
  gains **Never played**, **Played**, **Not gold-starred**, **Not played in 30 days** and a
  best-stars cap, on a part and difficulty you pick, or any.
- Bests count only runs at full speed without modifiers (No Fail, and RB3Enhanced's Force
  HOPOs, Mirror Mode, the shuffles and Double Bass Pedal), and from songs where players didn't
  [share a part](instruments.md#sharing-a-part-experimental) or play
  [Head to Head](instruments.md#head-to-head-experimental). Other runs still count as plays.

### Karaoke and live pages

`/karaoke` is a sing-along page for a screen facing the room, linked from the library page's
header. It shows the line being sung and the next, each syllable filling as it's sung, with
harmonies stacked and overdrive phrases on the gold lane, under a header with the band's score.
Between songs it shows the song's album art, genre, year and parts.

<img src="images/karaoke.jpg" alt="The karaoke page during 20th Century Boy" width="640">

- Its corner button sets the timing (for a TV's delay) and the text size, kept in that browser.
- A page over plain http can't keep a device awake, so turn the device's sleep off.
- It's drawn in the game's own font and menu art, read from your game files; band3 ships none
  of it. Where something can't be read it falls back to a plain look. The header's glass needs
  Rock Band 3 Deluxe's copy of its normal map.

Other pages on your network can use the same lyrics, live events and game art:
[internals](dev/integrations-internals.md#karaoke-and-live-endpoints).

### Duplicate songs

The same song often ends up in more than one package: a single and a pack, two versions of a
chart, a download and a copy made by hand. The Library tab's **Duplicates** reads every package
band3 has (in the background, the first time, then only new and changed ones) and lists four
kinds:

- **Same file**: copies of one package, in two folders or under two names. band3 loads only
  the first it finds; the rest just take up disk space. A copy whose size differs from the loaded
  one says **Different size**: check before setting it aside.
- **Same song ID**: the game loads the first copy (in content folder order, then by file name) and
  silently ignores the rest. The active copy says **In use**; the rest say **Unused**.
- **Same shortname**, with different song IDs: all copies appear in game, but selecting by
  shortname (as **Select** does here) only finds one. A custom song sharing a disc song's
  shortname shows here too.
- **Same artist and title**: likely different charts of the same song; all appear in game.

**Set aside** disables a copy without deleting it: on next launch, band3 renames the file to end
in `.setaside` and skips it. Only single-song packages can be set aside (plus unused **Same file**
copies), never built-in game songs. **Set aside unused copies** handles every already-ignored copy
at once (skipping any with a different size), so nothing changes in game; setting aside the **In
use** copy lets the next copy load instead. Set-aside files are listed at the bottom with
**Cancel** and **Restore**.

### RhythmVerse

The page's **RhythmVerse** tab searches [RhythmVerse](https://rhythmverse.co)'s custom songs
for Rock Band 3 on Xbox, with sorting and **Filters** (parts, difficulty, genre, decade, and
**Downloadable only**, on at first). **By <author>** in a song's details lists that author's
other songs. Each song says whether you have it, however you got it:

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

It downloads songs RhythmVerse hosts, and files on MediaFire, Google Drive, Dropbox or dingorb
(also through bit.ly or tinyurl). A `.zip` is unpacked: its Xbox 360 songs are kept, the rest is
thrown away. For mega.nz, Drive folders, `.rar` and `.7z` files and official DLC it opens the
RhythmVerse page instead. A download that isn't a Rock Band package is thrown away. A song set aside as a [duplicate](#duplicate-songs) shows **Download** again.

**Updates:** band3 checks the songs it downloaded soon after it starts (at most every 12 hours),
or when you press **Check for updates**. Songs with a newer version are listed at the top with
**Update** and **Update all**. An update replaces the old file at band3's next start, keeping
the old one as `<name>.replaced`. Songs you got some other way aren't checked; songs from other
sites mostly have no hashes, so editing only a song's RhythmVerse page can show an update too.

Turn **RhythmVerse downloads** (`http_rhythmverse`) off to leave the tab out. RhythmVerse's API
isn't documented, so a change on its side can break the tab until band3 follows.

## Song requests (Discord)

[band3-bot](https://github.com/idio-sync/band3-bot) is a Discord bot you run on your own
network (a Docker container, on Unraid or elsewhere). People on your Discord server ask for
RhythmVerse songs with `/request`, and every band3 paired with the bot downloads each one the
next time it's running. `/browse` gives a link to a page listing the songs your games already
have. Requests work without the web server: band3 only talks to the bot.

**Pairing (once per PC):**

1. Start the bot, on the same network as the PC (its Unraid template uses `br0`, so broadcasts
   reach it).
2. In band3, Settings > Other Apps > Discord: with **Discord song requests** on (the
   default), **Request bot** says which bots answered. Select it (and pick a bot, if there are
   several).
3. It shows a 4-digit code. In Discord, someone with the bot's approver role (or the server's
   owner) types `/pair <code>` within 5 minutes. The row turns to **Paired** by itself.

band3 saves the pairing, so it's done once. Select **Request bot** again to unpair; `/games` and
`/unpair` in Discord remove a game from the bot's side. For a bot broadcasts don't reach
(another network, or behind a reverse proxy), type its address (`http://host:port`) in
**Request bot's address** (`requests_server`), and **Request bot** pairs with that.

**What happens to a request:** while band3 runs, it downloads each new request as the
[RhythmVerse tab](#rhythmverse)'s **Download** does (so not mega.nz, `.rar` files or official DLC), and
the song joins the game without a restart. The request's message in Discord follows along:
queued, downloading, in the library, or why not. Every paired game gets every request, those
from before it paired too, once each; a song already in your content folders isn't downloaded
again, and one cut off by closing band3 starts again at the next launch.

With **Share your song list** (`requests_share_library`, on) band3 sends the bot your song list
(titles, artists, parts and difficulties) and the album art it asks for, so the browse page and
`/request` can show who has what.

**If it doesn't work:**

| What you see | |
|---|---|
| **None found** | the bot isn't running, or broadcasts don't reach it: Docker's default bridge network doesn't pass them, so use `br0` or host networking. A firewall must let band3 send and receive UDP on port 21072 |
| "This game already has codes waiting" | three codes are still open for this PC: wait 5 minutes, or use one of them |
| "The code ran out" | nobody typed it in 5 minutes, or it was typed wrong 5 times: select the row for a new one |
| "Couldn't reach the bot" | the paired address doesn't answer. band3 keeps trying, and takes the bot's new address if it answers from one (a new container IP) |
| "The bot doesn't know this game any more" | the game was unpaired in Discord, or the bot lost its data: pair again |
| A request says it isn't downloadable | it isn't on RhythmVerse, or it's somewhere band3 can't download from |

The log's `Song requests:` lines follow it: bots found, pairing, each request and what became
of it. Timing: [internals](dev/integrations-internals.md#song-requests).

## RB3Enhanced compatibility

### Script functions

band3 gives the game's scripts RB3Enhanced's functions (API 1), so mods written for RB3E,
Rock Band 3 Deluxe among them, can call them: song lookups, the venue and song speed, the
song's tracks and gems, relaunching the game and clearing its song cache. The full list:
[internals](dev/integrations-internals.md#script-functions).

### Rock Band 3 Deluxe

Rock Band 3 Deluxe only uses those functions when its scripts see `RB3E` defined, as RB3E's
loader does. With **RB3E mode** (`rb3e_mode`, on by default, in Settings > Advanced) band3 defines `RB3E` and
`RB3E_HAS_VERSION`: Deluxe then shows its RB3E version line, offers its party mode (which shows
this PC's address for the [web page](#web-server)) and looks songs up through these functions,
and its "Clear and reboot game" after a Deluxe update clears the song cache and restarts band3.

If Deluxe says at every start that RB3Enhanced needs updating, it's Deluxe that needs updating:
band3 answers API version 1, as RB3E's nightlies have since 2026-10-11, and Deluxe builds from
before then expect 0. Until it's updated, Deluxe leaves its RB3E features off.

### Modifiers and options

band3 adds RB3E's six modifiers to the game's (Options → Modifiers, and Deluxe's menus), with
or without **RB3E mode**: Black Background (no venue), Force HOPOs, Mirror Mode (green and
orange, red, and blue swapped), Gem Color Shuffle (gems drawn in random colors), Gem Shuffle
(each chord's lanes shuffled) and Double Bass (expert drums play the 2x bass pedal notes).

- As with RB3E, keys on guitar is always unlocked, and the 8000-song limit and song blacklist
  patches are in.
- As RB3E's `SongSort` does, the Music Library's sort by **Source** gives every song source a
  heading of its own (Rock Band 3 Deluxe's Rock Band 4, Rivals, Beatles and customs sources,
  named as Deluxe names them), where the game would put them under Newly or Previously
  Acquired. DLC and Rock Band Network songs stay where the game puts them.
- RB3E's fixes for the game's own bugs are always on, among them the random 22-fret pro guitar
  crashes and talkies stuck unhittable for a whole song ([the full list](dev/integrations-internals.md#rb3e-fixes)).
- Two of RB3E's options are settings (Settings > Gameplay > Unlocks, both off by default):
  **Unlock all clothing** (`unlock_clothing`) unlocks every piece of clothing, tattoo and face
  paint and the video venues, and **Gold stars on every difficulty**
  (`gold_on_all_difficulties`) lets gold stars be earned below expert, from the next song.

### Scene objects, old meshes and custom characters

RB3E's Milo scene mods are in too. Like other [loose files](settings.md#loose-files-mods), each
goes in the game data folder or the user data root's `game` folder, and nothing changes without
them.

- **One object of a scene.** A file at the scene's path without `.milo_xbox`, then the
  object's name, replaces that object (a mesh, texture, material...) as the scene loads:
  `char/main/shared/gen/prefabs/x.tex` replaces `x.tex` in
  `char/main/shared/gen/prefabs.milo_xbox`. The file is the object's data, as MiloEditor
  exports it. A scene inlined in another goes under the outer file's folder (the overshell's
  player panel, in `overshell.milo_xbox`, under `ui/overshell/gen/overshell/`).
- **Old meshes** from Guitar Hero II (Xbox 360), Rock Band 1 and Rock Band 2 keep their shape
  instead of tearing.
- **Custom heads.** Prefabs that hide their head (Rock Band 3 Deluxe's Big Smoke, Isaac and
  She-Ra among them) wear `char/main/head/<male|female>/gen/head_custom.milo_xbox` if it's
  there.
- **Custom characters.** Each `char/main/custom/characters/gen/prefab_<name>.milo_xbox` (letters,
  digits, `_` and `-`) becomes a session musician you can pick, at the end of the overshell's
  Characters list. Make one from a glTF model with
  [glTFMilo](https://github.com/ihatecompvir/glTFMilo): its program is `MiloGLTFUtils.exe`, and
  it takes named options (`MiloGLTFUtils.exe --input_path prefab_<name>.glb --output_path
  prefab_<name>.milo_xbox --platform xbox --type character`, plus `--ignore_tex_size_limits`
  to keep textures over 512x512). Name the model file like the prefab, as the scene is named
  after it, and run it from an empty folder, as it writes its textures to the current one; it
  exits 0 even when it fails, so look for its `[SUCCESS]` line. It names each mesh after its
  glTF node and adds nothing, so name the mesh nodes `gltf_...`. Its portrait is
  `gen/<name>.bmp_xbox` beside it; with Deluxe, put a copy at
  `char/prefab/images/gen/<name>_keep.bmp_xbox`. A saved character description (a
  BandCharDesc) at `gen/<name>`, no extension, is read into it; one with the head hidden keeps
  the game's stock head off a model that has its own (a custom head, above, still goes on),
  so glTFMilo's `char_hook.dta` isn't
  needed (band3 can't run it from files anyway). A character shows its prefab's
  name unless `char/main/custom/characters/names.txt` names it: one line per character,
  `prefab_<name>`, a tab, then the name shown (UTF-8, up to 100 bytes, no quotes or braces);
  lines starting with `#` are comments. A pack of characters can bring its own
  `names_<pack>.txt` in the same folder instead, so two packs don't overwrite each other's
  names; `names.txt` is read first and wins over them. A few large characters on stage
  at once may not fit in the game's memory (`main_heap_size`, `char_heap_size` in the
  [settings reference](settings-reference.md)).
- **A custom character's own bone lengths.** The game poses every character on Rock Band 3's
  bone lengths, so a model bound to a body of other proportions is pulled out of shape at the
  joints. A `gen/<name>.lengths` beside the scene gives its skeleton's joints their own offsets
  instead: a text file whose first line (after `#` comments) is `band3-lengths 1`, then one
  joint per line, `bone_<joint>.mesh x y z`, its position in its parent's frame in inches (as
  the joint was bound in the model). band3 sets them when the character's body is shaped,
  before the game measures the pelvis height and the arms for its hand IK, so the clips' pelvis
  height and the hands on the instrument follow the character's own legs and arms. Rock Band
  3's body animations only turn the limb joints, so they keep working. On drums the character
  keeps Rock Band 3's pelvis height: the throne doesn't move with leg length, so short legs
  would sink it into the seat and long ones float it above (the feet still reach the pedals).
  The pelvis line's height is what stands the character on the floor, so a model whose feet
  reach below its bind's leg joints (hooves) can carry a taller one. A character without the
  file is posed as before.
- **A custom character's blink.** A `blink_scale <s>` line in the same file (after the
  `band3-lengths 1` line; s from 0.1 to 6) makes the character's blinks turn the eyelids s
  times as far as Rock Band 3's (16 degrees for women, 27 for men), for lids that open wider
  than Rock Band 3's. Without it the character blinks as the game's. Older band3 builds skip
  the line with a warning in the log.

Name rules and log lines: [internals](dev/integrations-internals.md#scene-objects-and-custom-characters).

### Hiding characters

The **Characters screen** (Settings > Game, in the launcher and in game) lists the characters
Rock Band 3 Deluxe and the custom characters folder add, once the game has run. A hides or
shows one; Search and Show narrow the list, and the two rows above it hide or show everyone
listed. The game's own 19 can't be hidden, so it can always fill its slots.

A hidden character is out of the game's lists and isn't picked for the session musicians. It
stays in the game, though, as saved characters are looked up by name: one assigned in Manage
Band shows a stand-in of the same gender (the same one each time), and a player whose saved
character is hidden starts as someone from the slots. Show it again and the slot's back.
Hiding is yours alone: a character of another player's you've hidden shows as its stand-in for
you only. More: [internals](dev/integrations-internals.md#hiding-characters).

### Song source icons

As RB3E does (its `GameOriginIcons`), band3 shows an icon at the left of each song in the song
list for the game or pack it came from: Rock Band 3, Rock Band 2, The Beatles, a track pack,
customs and so on. It's on unless **Song source icons** (`game_origin_icons`, Settings >
Gameplay, shown only with Rock Band 3 Deluxe) is off, and needs two things band3 doesn't ship:

- the icons, `ui/resource/game_origins/<origin>.png`, which Rock Band 3 Deluxe has (over a
  hundred of them). A song whose origin has no icon shows none. The one icon band3 has of its
  own is the robot for songs charted by [Autochart](https://github.com/dvar0/autochart); an
  `autochart.png` among the icons above is shown instead.
- a song list with a slot for them, which neither the game's nor Deluxe's has yet. RB3E's edit
  of the game's `ui/resource/list/gen/list_song_select_browser.milo_xbox` adds one; put it in
  the game data folder at that path, as a [loose file](settings.md#loose-files-mods).

Autochart's songs are told by its mark or charter credit in `song.ini`, or by the author in its
Rock Band 3 packages, and have **Autochart** as their source. A package of its that was in your
library before band3 knew this keeps its old source until the song cache is cleared (Deluxe's
"Clear and reboot game").

If no icons show, the log says how many origins' icons it loaded each time the song list opens.

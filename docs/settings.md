# Settings, folders and songs

## If band3 doesn't start

- **Says the processor isn't supported:** band3 needs AVX2 (an Intel Core from 2013 or newer,
  an AMD Ryzen or a 2015 or newer AMD).
- **Windows says a DLL is missing** (`MSVCP140.dll`, `VCRUNTIME140.dll`): install the
  [Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe).
- **The launcher can't find the game, or says it needs a version:** see [Setting up the
  game](#setting-up-the-game). The launcher says what's wrong with a copy it's pointed at, down
  to an ARK part (`main_xbox_3.ark`) that's missing or only partly copied.
- **It closes at start saying Rock Band 3 couldn't read a file:** the copy is damaged or
  missing files in a way the launcher's checks don't cover. Copy the `.iso` or Games on Demand
  copy again, or extract the whole disc again if you play from a folder. If the copy is on
  another drive, check it's still connected.
- **It crashes:** the next start says so and offers to [report it](#reporting-a-bug). If it
  happened with a frozen or wrong picture, try **Renderer** Emulated
  ([native renderer](native-renderer.md)).
- **Anything else:** pick **Report a Bug** in the launcher or the [pause
  menu](#pause-menu-and-in-game-settings).

## Reporting a bug

**Report a Bug** asks what happened and which session it was. Press **Send report** and
you get its number. You don't need an account, and nothing is sent until you press it.

- It has what you wrote, band3's log from that session, the crash report if it crashed, and the
  settings you've changed (which you can exclude).
- band3 takes out your profile names, Xbox IDs, network and email addresses, passwords and keys,
  and your account's name in folder paths. What you type is left as it is. **Preview files**
  opens the report as a file, so you can look first.
- It goes through band3's server to a private GitHub repository that only band3's developer can
  see. Its files are deleted after 90 days. The server keeps your network address in memory for a
  day, to limit reports to 5 a day, and doesn't save it or pass it on.
- **How to reach you** is optional: a Discord name or an email address, in case there's a question.
- If band3 left a crash dump, you can add it. It's part of band3's memory, so private details
  can't be taken out of it. It's excluded unless you include it.
- In the launcher it picks the last time you played, not the launcher's own log.

**Use GitHub public form instead** makes a file and opens the form in your browser: drag the file
into its **Log** box and press **Create**. You need a GitHub account, and anyone can see the report
and the file. band3 offers this too if sending fails. The file is `band3-report-<time>.zip`, in the
`logs` folder beside band3, and never has the crash dump or how to reach you. The newest five are
kept. To have only this form, set `report_url` to nothing.

## Setting up the game

band3 plays your own Xbox 360 copy of Rock Band 3. The first time it starts, the launcher asks
for your copy, its version and, with no instrument plugged in, your controls. The first two can be
changed later in Settings > Game, under **Game files**, and the controls in Settings >
Controllers.

**1. Your copy.** The launcher looks for one on this PC's drives, or you can pick it yourself:

- **An `.iso`** of the disc.
- **A Games on Demand copy**: its package, or the folder it's in (`45410914` or `00007000`).

Either is played as it is: nothing is extracted, copied or changed, so it has to stay where it
is. If it's on a removable drive, keep the drive connected while you play.

band3 can't play a zipped copy. If the launcher finds a `.zip`, `.7z` or `.rar` that looks like the
game, **Open folder** shows you where it is. Unzip it, then choose **Search again**.

If you've already extracted the disc, **Use an extracted folder** takes the folder with
`default.xex` and `gen` in it.

**2. The version.** band3 can't run the game as it was first sold on disc, so a disc copy needs
one of these. The launcher skips this step when the copy already has one.

- **Title Update 5**, the last official update. **Download** gets it (5 MB, or 17 MB when your
  copy doesn't have the original disc's `default.xex`). Or pick a zip or folder you have, with
  `default.xex`, `gen/patch_xbox.hdr` and `gen/patch_xbox_0.ark`. The update as an Xbox 360
  downloads it (`tu00000001_00000000`, zipped or not) works too, as long as your copy has the
  original disc's `default.xex`.
- **Rock Band 3 Deluxe**, a mod by MiloHax. Download its Xbox 360 zip from [its releases
  page](https://github.com/hmxmilohax/rock-band-3-deluxe/releases), then pick the zip in the
  launcher; there's no need to unzip it. To update it, add the newer zip the same way. The one
  before it is kept, so you can go back.

This project isn't affiliated with or endorsed by MiloHax. If you use Deluxe with band3, don't go
to them for help or support: report problems [here](https://github.com/idio-sync/slopband3/issues)
instead.

You can add both and switch between them with **Game version**. They're kept in `game_versions`
in the [user data folder](#folders), so your copy is never written to. **Automatic** uses the
copy's own version when band3 can run it, then Title Update 5, then Deluxe.

**3. Your controls.** Choose what you play guitar and bass on: a gamepad's shoulder buttons,
its face buttons, or the keyboard. The shoulder buttons are already chosen when a gamepad is plugged
in. Each one shows its button for every fret. With **Auto-strum** on you only press the frets. The
keyboard uses 1 to 5 for the frets and Up and Down to strum. The launcher skips this step when an
instrument is plugged in, or if you've played before.

**4. Ready to play.** This lists what you picked. You can change any of it here, or press **Play**.

**Add songs**, on the same screen, is optional:

- **Songs folder** opens the folder to copy your DLC and custom songs into.
- **Another folder** uses a folder that already has songs in it.
- **Rock Band 1 and 2** imports the songs from your own Xbox 360 copies. The launcher lists the
  ones it finds on this PC, or you can choose one. For their venues, characters and sounds, use
  [Content Import](#content-import).

**Steam**, on the same screen, [adds band3 to your Steam library](#adding-band3-to-steam).

## The launcher

The launcher is band3's setup screen, laid out like Rock Band 3's own menus. It opens in the
game window before the game starts, with **Play**, **Settings**, **Music Videos**, **Test
Controllers**, **Report a Bug** and **Quit**. A card beside the menu says whether Rock Band 3
was found, which version it plays, how many songs there are and which controllers are
connected. If the game can't be played yet, **Set Up Rock Band 3** comes first ([Setting up the
game](#setting-up-the-game)), and Play stays grayed out until it's done.

**Controls:** the d-pad, left stick or arrow keys move, A (Enter) picks, B (Esc) goes back and
Start (F5) plays. A guitar's frets and a kit's pads work as the face buttons. The mouse works
too: a click picks, a right click goes back. The bar along the bottom says what each button does.

- **Settings** has a category per topic. LB and RB (Shift+Tab and Tab) switch category, X (/)
  searches every setting, and Y (R) puts the picked one back to its default. A panel on the
  right says what it does. Changes apply as you make them, and leaving Settings saves them.
  [Every setting](settings-reference.md) is listed with its default.
- **Test Controllers** draws every controller and instrument band3 sees, live, as the game will
  read it.
- **Music Videos** opens the [music videos](#music-videos) screen.

**When it opens:** the first time band3 starts, when the game isn't set up or its copy can't be
found, when Shift is held as band3 starts (Windows) or with `--launcher`, and after that only
if **Open launcher at startup** (Settings > Game) is on. It's off by default, so after the
first Play band3 goes straight into the game. To get it back, do one of those. On a Steam Deck in
Game Mode, add `--launcher` to band3's launch options in Steam for one start.

**What it saves:** leaving Settings, or Play, writes `band3.toml` beside the executable with
only the settings that differ from their defaults. Saving over a file that has comments keeps
the old one as `band3.toml.bak`. A setting given on the command line or by a `REX_*` environment
variable is shown locked.

A few settings worth knowing about:

- **Settings > Game** has the [game files](#setting-up-the-game), the [folders](#folders), the
  [profile](#profiles) and, for nightly builds, **Check for updates**: when it's on, the menu
  shows **Update now** while a newer nightly is out. It downloads the nightly, installs it over the build you have and restarts
  band3 on the menu; your settings, saves and game files aren't touched. Where band3 can't do
  that (for example, its folder can't be written to), the menu shows **Get update** instead,
  which opens the nightly's page on GitHub, and says why. After an update, **Go back to
  `<commit>`** under Check for updates puts back the build you had before, and you can switch
  between the two that way.
- **Settings > Graphics > Renderer** is Native (the default on Windows and on a Steam Deck) or
  Emulated (the default on other Linux machines). Changing to or from Native restarts band3 at
  Play. See [which settings apply](native-renderer.md#which-settings-apply).
- **Settings > Display > Picture shape** at **Fill** (the default) draws the game at the
  window's shape with no black bars ([details](native-renderer.md#filling-the-window)).
- **Settings > Display > Smoothness** has the settings that trade lag ([Playing with the least
  lag](#playing-with-the-least-lag)).
- **Settings > Online** and **Other Apps** turn on online play and the [integrations](integrations.md).
- **Settings > Audio > Song mix** has a level for each part of a song's recording: drums, bass,
  guitar, keys, vocals and backing ([details](#song-mix)).
- Some rows open a page of their own, and Back returns from it: **VR headset** and **CRT TV**
  (Display), **Song mix** (Audio), **Gamepad buttons**, **Keyboard keys** and **Controller delay**
  (Controllers), and **Test lights** (Lights).
- **Settings > Advanced** has the settings most players never need, grouped by where they'd
  otherwise be. Its last rows open **Developer settings**, band3's internal settings named as in
  `band3.toml`, and [**SDK settings**](#the-sdks-own-settings).
- A row shows only when it does something: a setting of the other renderer's, or of a feature
  that's off, is hidden. A row that stands for several settings shows **Custom** when `band3.toml`
  sets them to a mix it doesn't offer.

A device (a mic, a MIDI port, a monitor) is picked from a list of what's connected. A saved
device that isn't plugged in shows as "(not connected)" and stays chosen.

### Adding band3 to Steam

**Settings > Game > Add to Steam** puts this band3 in your Steam library as Rock Band 3 (Windows,
and Linux with Steam installed as a normal package). Ready to play offers it too, while it isn't
there. band3 asks first. Then it:

1. downloads the artwork, about 6 MB, from [SteamGridDB](https://www.steamgriddb.com/game/5266955).
   Without a connection it's added with band3's own icon, and picking the row again gets the
   artwork later.
2. closes Steam if it's running, which stops its downloads and closes games started from it. Steam
   only reads its list of added games as it starts. If Steam hasn't closed after 30 seconds, band3
   leaves everything as it was.
3. adds the entry for the account that's signed in, or that was last, and starts Steam again. Your
   other games aren't changed, and the list as it was is kept beside it as
   `shortcuts.vdf.band3-backup`.

The row says **In your library** once it's there, and **Update** if you've moved band3's folder,
which points the entry at the new place. To take it out, or change its name or artwork, use Steam.

Starting from Steam does the same as starting band3 yourself: it opens the launcher only [when it
otherwise would](#the-launcher). If band3 was started from Steam, start it from its folder instead
to use this row, as closing Steam could close band3 too.

If an instrument shows up as a gamepad when you start band3 from Steam, turn off Steam Input for
Rock Band 3: right-click it in Steam, then Properties > Controller.

The artwork is by crystalpepsi (cover and logo), Jeremy (banner and hero) and saturday99 (icon).

## Playing with the least lag

Rock Band 3 judges each hit on the game's frames, so the game's frame rate, not the display's,
sets how finely hits are timed: within 16.7 ms at 60 fps, 8.3 ms at 120 and 4.2 ms at 240.
Settings > Display > **Smoothness** has the settings that trade lag:

- **Frame rate cap** (`frame_cap`) paces the game, up to 240, and can run it faster than the
  display: each refresh then shows the newest frame, so a higher cap also means a fresher
  picture.
- **Smooth frame pacing** (`native_present_pacing`, native renderer, on by default, in Settings >
  Advanced) hands each frame to the window a steady delay after it's made, so motion steps evenly. Off is about 3 to
  4 ms sooner at 120 fps, with the occasional uneven step. It only holds frames with the cap
  under 1.5 times the display's refresh rate and not `auto`.
- **Set lowest delay** sets the cap to the most whole refreshes' worth of frames up to 240 (240
  on a 60 or 120 Hz display, 144 on a 144 Hz one), and over 160 Hz turns smooth frame pacing
  off too; Y (R) then undoes it. If the game can't hold that rate, lower the cap.

The **FPS counter** (`debug_overlay` and `fps_counter_style`, off by default) sits in a corner
of the window (**FPS counter position**). It shows the game's frame rate, the one hit timing
follows, and turns amber when the game falls more than 5% short of its frame rate cap, red past
20%. Pick what it shows:

- **Simple:** the game's frame rate alone.
- **Detailed:** also the frame time, the rate the game should hold (**Target**), the window's
  rate (held back by the display's refresh rate) and, with the native renderer, **To screen**:
  how long a frame waits before it's shown. On a 60 Hz display that wait was 12.6 ms at a 120
  cap with smooth frame pacing, 9.0 ms without, and 7 to 8 ms at 240. Under those, the
  computer's: band3's **CPU** (as a share of every core, as Task Manager shows it) and **RAM**,
  the **GPU**'s load and **GPU memory** (dedicated and shared together, since a laptop's or the
  Steam Deck's GPU keeps almost all of it in shared memory). On Windows the GPU lines are
  band3's own, from the counters Task Manager reads; on Linux they're the whole GPU's, and
  only with an AMD GPU. They're read once a second, and only while Detailed shows.

After changing any of these, run the game's calibration again (in its Options). If you switch
between headphones, a TV or a receiver, save a [calibration preset](#calibration-presets) for each.

None of these change how the characters' hair and clothes move: band3 runs their physics at the
console's 30 steps a second whatever the frame rate, and draws the pose between steps so it
stays smooth (Advanced > Developer settings > `console_hair_physics`, on by default).

## Pause menu and in-game settings

Press **Escape**, hold both stick clicks on a controller for a second, or pick **PC Menu** in a
player's overshell menu (Start) to open band3's pause menu, a box over the game like Rock Band
3's: **Resume**, **Settings**, **Profiles** ([Profiles](#profiles)), **Calibration**
([Calibration presets](#calibration-presets)), **Instrument Lab**,
**Rooms** (with [Liveless Rooms](online.md#liveless-rooms-joining-by-code) on; **LAN Play**, the
[LAN's games](online.md#lan-play-joining-on-the-local-network), with only Play online on), **RhythmVerse**
or **Song Browser** (with the [web page](integrations.md#web-server) on: opens it in the browser,
at its RhythmVerse tab when that's on), **Report a Bug** and **Quit Game**.

- **PC Menu** is the way in from a guitar, drums or keys. It's in the overshell's options in the
  menus, above **Leave**, and in a song's pause options.
- During a song it pauses the song too; **Resume** (or Escape, B or Start) resumes it. In the
  game's menus nothing is paused, but the game reads no input while the menu is open.
- **Instrument Lab** opens the [Instrument Lab](instruments.md#instrument-lab) (also both stick
  clicks and LB, held a second, or F6).
- **Report a Bug** is the launcher's too: see [Reporting a bug](#reporting-a-bug). The song stays
  paused while you write.

`bind_pause_menu` changes the Escape key. The stick-click chords need a controller connected as
a player (instruments don't count, since their solo frets and pads send stick clicks too).
`menu_shortcut` (**Pause menu stick shortcut**, Settings > Controllers > Menus) turns
them off.

**Settings** opens the launcher's Settings screen over the dimmed game, with the same
categories and controls. B or Escape goes back to the pause menu, and Start straight back to the
game.

- Changes apply as you make them, or the next time the game loads what they affect. A row that
  needs a restart says **Applies when band3 restarts**, and leaving Settings with such changes
  lists them.
- The folders the game took as it started are locked: **Change this from the launcher**.
- Test Controllers and the mic level meters aren't here, since the game is using the devices.
  Use the Instrument Lab (F6).
- **SDK settings** (Advanced) shows a warning, then the SDK's own settings as a page of
  rows (see [The SDK's own settings](#the-sdks-own-settings)).

### Calibration presets

Headphones, a TV and a receiver each need their own calibration, and the game keeps only one.
**Calibration** in the pause menu saves the one you have under a name, so you can go back to it
without calibrating again:

1. Run the game's own calibration (in its Options) for what you're playing through.
2. Open the pause menu, pick **Calibration**, then **Save this calibration**, and name it.
3. Do the same for each of the others. To switch, pick a preset and **Use**.

- The screen shows the game's audio and video lag now and which preset has the same numbers. If
  you calibrate again, the preset keeps its old numbers until you pick it and **Update with current
  calibration**. **Rename** and **Delete** are there too.
- In the menus a preset applies at once. During a song, paused or not, it applies when the song
  is over. The game saves it as it saves its own calibration, so it's still there next time.
- A preset remembers the audio device, the display and whether **Play on CRT TV** was on when you
  saved it. When exactly one preset matches what's plugged in and you're using another, band3 says
  so at the top of the screen. It never switches by itself.
- Over Remote Desktop, band3 can't tell which device or display you're on, so it says nothing. With
  `pipewire_audio` on (Linux), it goes by the display alone.

They're kept in `calibrations.toml` in the user data folder, with the lags in milliseconds.

### The SDK's own settings

Advanced > **SDK settings**, in the launcher and in game, asks first (**Show them**
or **Back**), then shows the recompiler's low-level settings: every setting the SDK registers
but those a band3 setting sets for you (the window and video mode sizes, which **Window size**
sets; the draw resolution scales, which **Render scale** sets; `gpu_plugin`, which
**Renderer** picks; `query_occlusion_fake_sample_count`, which `native_query_sample_count`
answers for; the keyboard as a controller, in Controllers > **Keyboard keys**), a section per SDK
category, labeled with its own name, with the key binds (band3's and the
SDK's) in **Keys**. They're for testing and troubleshooting; some can stop band3 starting, or
break the picture or the sound, and Reset (Y, or R) puts one back. B goes back to Advanced.

- They save as the rest do, on leaving Settings, and only what you changed: a value band3
  set by itself while running (the display's refresh rate) is never written to `band3.toml`.
- Settings read only as band3 starts can be changed in the launcher, where they say **Applies
  the next time band3 starts**; in game they're read-only.
- The launcher lists what's registered when it opens: the emulated GPU's settings show only
  in game, while the renderer is emulated or both.
- A key bind's row waits for a key when selected: the next key pressed, Escape too, becomes
  its key (B on a controller, or a click, cancels). While it waits, the key doesn't reach the
  game or the other binds. A key another bind uses is allowed, and the row says which.
- A controller key (Controllers > Keyboard keys, once **Play with keyboard** is on) has a list of keys, each maybe with Shift, Ctrl or Alt (`Shift+Down`),
  pressed only with exactly those held. Selected, it waits for a key: pressed with what's
  held, it comes out of the list if it's there, and goes in if not. Reset puts the default
  list back.

## Song mix

**Settings > Audio > Song mix**, in the launcher or in game, sets how loud each part of a song's
recording plays, from 0% (silent) to 100% (the recording's own level, the default). Turn Vocals
down to hear yourself sing, or one instrument down to play it yourself.

- Left and right step a bar by 5%, the mouse drags it, and A types a number. **Reset mix**
  puts every part back.
- In game, the song is paused while you're there, so you hear the change when it resumes.
- **Vocals** is the singer on the recording, not your mic. **Backing** is whatever isn't one of
  the other parts.
- It depends on how the song was made. Songs keep their parts in separate tracks, but a custom
  song with a single full mix has only Backing, and one without a keys part has its keys in
  Backing.
- The crowd singing along in a live recording follows Rock Band 3's own Crowd volume. The
  game's other volume settings apply on top, and a missed note still mutes your part.

In `band3.toml` they're `mix_drums`, `mix_bass`, `mix_guitar`, `mix_keys`, `mix_vocals` and
`mix_backing`.

## Surround sound

Rock Band 3 mixes its sound in 5.1: the crowd in the rear speakers, and parts of the song in the
center one. You hear it in 5.1 when your default sound device is set up with surround speakers,
and mixed down to stereo otherwise.

On Windows, **Settings > Audio > Speakers** shows which. To get 5.1 over HDMI or from a sound
card's own outputs, run `mmsys.cpl`, pick the device under Playback, choose **Configure** and
**5.1 Surround**, then restart band3. An optical cable normally carries stereo only: band3
doesn't encode Dolby Digital, so 5.1 over one needs a sound card that does (Dolby Digital Live).

On Linux, band3 sends 5.1 to the system's sound server (PipeWire or PulseAudio), which mixes it
down for stereo devices, so **Speakers** says **Set by your system**. To get 5.1, choose a 5.1
surround profile for the device in your desktop's sound settings, or under Configuration in
`pavucontrol`. `pipewire_audio` always plays in stereo.

The game's own **Dolby Digital** switch (System Settings) did nothing on a PC, so band3 takes it
out of the menu.

## Fullscreen

**Alt+Enter** switches between the window and fullscreen, in the launcher and in game. Fullscreen
is borderless, or exclusive if `fullscreen_exclusive` is on. The key can't be changed, and it
isn't available to the keyboard's controller binds.

**Window mode** (Settings > Display > Screen) sets what band3 starts in. Alt+Enter alone doesn't
write that to `band3.toml`, but saving Settings afterwards keeps the mode the window is in.

**Launcher window** (`launcher_window`, Settings > Game > Startup) can keep the launcher in a window while the
game plays fullscreen: on **Windowed**, the game switches to its own **Window mode** when you
press Play. Alt+Enter in the launcher then switches only the launcher, and is never saved.

## Mouse and keyboard in menus

### Mouse in menus

In the game's menus, pointing at a button or a list's row highlights it, a left click presses
A (select), a right click B (back), and the wheel presses the d-pad up or down. The presses
join the controller of the first player in the band, or player 1's before anyone joins, so the
mouse works with nothing plugged in. `mouse_menus` (**Mouse in menus**, Settings > Controllers >
Menus) turns it off.

Limits:

- It stops while a song is played, where A and B would be frets. The loading screen, pause
  menu and results take it.
- Pointing highlights only what a controller could move to. Music library headers can't be
  pointed at, and buttons are found by their text, so pointing beside it misses.
- A list's rows highlight only where the list doesn't scroll; the wheel scrolls to the others.
  A carousel only scrolls with the wheel.
- While a player's overshell menu is open, clicks go to that menu. Clicks on band3's or the
  SDK's windows (the pause menu, F6, F10) stay with them.

### Hiding the pointer

`mouse_cursor` (**Mouse pointer**, Settings > Controllers > Menus) hides the mouse pointer over the
game: **Hide when still** (`idle`) a few seconds after the mouse stops, until it moves again, and
**Always hide** (`hide`) for good. The launcher, the pause menu and band3's other windows still
show it. The mouse works in the game's menus either way; turn off **Mouse in menus** to stop that
too.

### Typing to search songs

On the song list, start typing and Rock Band 3 Deluxe's search opens with what you typed, as
RB3Enhanced does on the Xbox 360 and RPCS3. It needs a Deluxe with keyboard search (one with
`dx_keyboard.dta`). `keyboard_search` (**Type to search**, Settings > Controllers > Menus) turns it
off.

- On the song list, letters, digits, space and punctuation type instead of pressing their
  bound buttons. The arrows, Enter, Backspace and the function keys keep their binds;
  `` ` `` opens Deluxe's console.
- The first key of a search is read as on a US keyboard; the rest follow your layout.
- While typing: left and right move the caret, up and down go through earlier searches, Enter
  searches, Tab stops typing, and ctrl+a, c, x and v work.
- Escape always opens band3's pause menu. Nothing changes during a song.

## Config files

`band3.toml` next to the executable holds band3's settings; the launcher and the in-game
settings write it. Any setting can also be passed on the command line (`--forced_venue=arena_04`)
or by a `REX_*` environment variable. The [settings reference](settings-reference.md) lists
every one, with its default and what it does, generated from the build.

band3 saves only the settings you changed and keeps every other key in the file. A file the
SDK's old settings window saved ("Save to config", in builds before the SDK's settings became
rows) still reads as before.

`band3_config.ini` is the settings file from before `band3.toml`. band3 still reads it (in its
working directory, then beside the executable), but releases no longer include it and it has
only [some of the settings](settings-reference.md#band3_configini). It also marks the folder
that relative paths start from ([Folders](#folders)). Where a setting is set in more than one
place, the first of these wins:

1. the command line
2. `REX_*` environment variables
3. `band3.toml`
4. the [Steam Deck](#steam-deck) settings, on a Deck
5. `band3_config.ini`
6. the defaults

## Folders

| Setting | Default | Holds |
|---|---|---|
| `game_data_root` | `assets` | your copy of the game: a folder, an `.iso` or a Games on Demand copy; never written |
| `user_data_root` | `Documents\band3` | saves, profiles, added game versions and the `game` folder |
| `cache_root` | `cache` in the user data folder | the shader cache |

Set them on the launcher (Settings > Game), in `band3.toml` or in `band3_config.ini`. A relative path
is relative to the ini's folder, or the executable's without one, so `user_data_root =
user_data` makes a portable install.

Files the game writes to its own folder (`game:\`) go to `game` in the user data root. Rock Band
3 Deluxe keeps its settings, modifiers and playlists there (`dx_settings.dta` and so on), so
deleting that folder resets them.

A few of Deluxe's settings are band3's instead, and band3 takes them out of Deluxe's settings
menu so each is in one place: **Venue FPS** (band3's **Venue frame rate**, Settings > Graphics),
Deluxe's **FPS counter** (band3's **FPS counter**, Settings > Display), **Controller Input
Offsets** (**Controller delay**, Settings > Controllers), the **intro movie** (**Intro
movie**, Settings > Game) and **Song speed** (**Song speed**, Settings > Gameplay).
Deluxe's per-instrument track speeds stay in Deluxe. The first time band3 starts with Deluxe,
what you had changed in those Deluxe settings is carried into band3's.

## Profiles

Each player can have a profile of their own, as on a 360: their own band, career, characters and
progress, in a save of its own. A player without one plays as a guest, whose progress isn't kept.

- **Player 1** starts with the profile used last.
- **Players 2-4** sign in when they join. When a profile is free, joining asks No Profile,
  Choose Profile or Swap to User, as on a console. **Choose Profile** opens band3's sign-in
  screen over the game; pick a profile with the controller you're signing in, or make a new one
  there. **Swap to User** swaps controllers with another signed-in player, to change instruments.
- **Going online without a profile** asks you to choose one, and opens the same screen.
- **The sign-in screen** also lists the profiles on other controllers: one on a controller
  whose player dropped out moves to yours when you pick it; one whose player is still in the
  band is dimmed, since taking it would drop them.
- **The pause menu's Profiles** lists who's signed in on each controller. Pick a player to switch
  their profile, sign them out, or sign them in. Profiles don't change during a song.
- **Settings > Game > Profile** lists the profiles: pick one to rename or delete it, or add one
  with **New profile**. A name is up to 15 letters, digits and spaces. Deleting moves the
  profile's save to `save_backups` in the user data folder; the first profile always stays.

When every profile is signed in, a player who joins plays as a guest without being asked
(`skip_profile_prompt`, **Auto-join as guest**; turn it off to be asked anyway).

The profiles are listed in `profiles.toml` in the user data folder, and each one's save is in
the folder named after its ID (`<user data>/<ID>/45410914/`). The first profile is the one
band3 had before it had profiles, so its save stays where it was. The song cache and the game's
global options are shared by every profile. Online play goes by the name of the profile player 1
starts with; switching player 1's profile changes it at the next start.

### Save backups

Each time the game starts, band3 copies every profile's save to `save_backups` in the user data
folder before the game opens it, and keeps the last 10 copies of each profile (about 4.4 MB
each). A save that hasn't changed since its last backup isn't copied again, so starting without
playing pushes nothing out. A save that's damaged isn't copied either, and the older backups stay.

If progress goes missing, use Settings > Game > Profile > **Restore a backup**. The list shows
when each save was last written, whose it is, and whether it's an automatic backup or one made
before an import. The one you pick replaces your save the next time the game starts, in the
profile it came from unless you pick another; the save it replaces is backed up first.

band3 only deletes the automatic copies. Backups made before an import or a restore, and deleted
profiles, stay until you delete them.

## Xbox 360 saves

Settings > Game > Profile > **Import Xbox 360 save** brings your Rock Band 3 progress over from a
360. The save isn't tied to the console, so the game reads it as it is. With more than one
[profile](#profiles), you pick which one's save it replaces.

1. On the 360, copy the Rock Band 3 save to a USB stick (Settings > System > Storage). The 360
   formats the stick its own way (FATX), which Windows can't read, so copy the save off it with
   Horizon, Velocity or FATXplorer. The save is a package named `band3`, in
   `Content/<profile>/45410914/00000001/`.
2. Pick that package, or the `save.dat` taken out of it. band3 checks it's Rock Band 3's save and
   one the game reads (save revisions 0x8F to 0x98), and says why if not.
3. The import replaces your save the next time the game starts: press Play on the launcher, or,
   in game, restart band3 when it asks.

The save it replaces is kept with the other [save backups](#save-backups), and **Restore a
backup** puts it back. Only the profile is imported: the song cache and the game's global options
stay this PC's.

## DLC and custom songs

band3 reads DLC and custom songs (Xbox 360 `CON`, `LIVE` and `PIRS` packages, Rock Band and
Rock Band 2 DLC included) straight from the folders `content_folders` names (Settings > Game;
`songs` beside the ini by default). Nothing is installed.

To add songs, **drag them onto band3's window**, in the launcher or while the game runs
([below](#dropping-songs-on-band3)). Or put the files in one of the folders yourself and start
band3 again: **Add DLC and songs** (Settings > Game, in the launcher or the pause menu) opens the
first of the folders, and makes it if it isn't there.

- Separate folders with `|`. Subfolders count, and relative folders work as above.
- Changes apply at the next launch, except songs dropped on band3 and those the web page's
  [RhythmVerse](integrations.md#rhythmverse) tab downloads or finds, which the game takes in as
  it runs. A song taken out stays listed until the next launch.
- A local folder is safer and faster than a network one: songs stream from their package as
  they play, and a library that takes over a minute to read isn't listed that session.

### Dropping songs on band3

Drop song files, folders or `.zip` files on band3's window. It finds the songs in them (Xbox 360
packages, Clone Hero and YARG songs), copies them to `added` in the first of your song folders
and says what it added. The game takes them in without a restart, and Clone Hero and YARG songs
once they're converted. Your own files aren't changed or moved.

- During a song you can drop files too: band3 copies them in the background and tells you when the
  song is over.
- Songs you already have are left out, and so is another version of a song you have.
- A folder with more than 50 songs or 5 GB, or a whole drive, is asked about first: band3 can use
  the folder in place (starting next launch) or copy the songs.
- Songs dropped from one of your song folders are taken in where they are.
- Extract `.rar` and `.7z` files first. PS3 and Wii songs don't work.
- If nothing happens when you drop files on Windows, band3 may be running as administrator:
  Windows doesn't let you drop files on such a program. Start it normally.

### Clone Hero and YARG songs

Songs made for Clone Hero and YARG in the same folders (a folder holding `song.ini` and
`notes.mid` or `notes.chart`, or a `.sng` file) are converted into packages in the background
and appear in the Music Library, with Clone Hero and YARG as their source ([Autochart](integrations.md#song-source-icons)
for songs it charted).

- Each song is converted once, into a package of its own under
  `<user data>\imports\clonehero\songs\`. The songs themselves are never changed. A song changed
  later is converted again; one taken out of the folders is removed at the next start.
- A song that's already in your library (same song id or short name) isn't converted again.
- Converting needs the same one-time Python download as [Content Import](#content-import), and
  band3 asks before it starts.
- **Settings > Content Import > Clone Hero and YARG songs** shows how many are converted and lists
  any left out with the reason (choosing one opens its folder). **Pause converting** holds off a
  big library dropped in at once; **Rebuild all** converts every song again at the next start,
  and scores stay.
- Vocals whose phrases run over several lines (or that have none), as some generated charts
  have, get phrases made from the pauses in the singing, so lyrics show and score a line at a
  time.
- Songs without a venue of their own get one made when they're converted, in the style of Rock
  Band 3's own songs: camera cuts, lighting (and with it Stage Kit lights and fog), and the
  band's and crowd's moods.
- Turn on [open and tap notes](#open-and-tap-notes-experimental) to play the charts' open and tap
  notes too.

### Open and tap notes (experimental)

Charts made for Clone Hero, YARG and Guitar Hero can have open notes and tap notes on guitar
and bass, which Rock Band 3 doesn't have. With **Settings > Gameplay > Song list and charts
> Open and tap notes** on (`open_and_tap_notes`), band3 plays them on `PART GUITAR` and
`PART BASS` (not keys):

- **Open notes** are strummed with no frets held. One that's a HOPO can also be hit by letting
  go of every fret just before it, or strummed. Holding a fret when one comes is a miss, and
  pressing one during an open note's sustain ends the sustain. Easy has none.
- **Tap notes** are hit by fretting them, without strumming, whether or not the note before was
  hit. They can be strummed too.

A song only changes if its MIDI file has them, so Rock Band songs play as they always have.
band3 reads them the ways those games do:

| | How it's written |
|---|---|
| Open notes as notes | notes 95 (expert), 83 (hard) and 71 (medium), with an `[ENHANCED_OPENS]` text event on the track |
| Open notes as sysex | every lone green note between `50 53 00 00 <difficulty> 01 01` and `50 53 00 00 <difficulty> 01 00` (difficulty `00` easy to `03` expert, `FF` all) |
| Tap notes | the same sysex with `04` in place of `01`, or note 104 over the notes on every difficulty |

An open note in a chord with fretted notes is left out of it. On the track an open note is the
drums' kick bar, in purple, across the middle, and its sustain the yellow lane's; a tap looks
like its lane's HOPO. The purple bar is flat, without the gems' shading, and stays purple in
Overdrive; a drummer's kick bar keeps its color. Hitting an open note flashes the strikeline
the way a kick does on drums, in purple, instead of lighting green's fret; a held open note has
no flame. A track with widgets named `gem_open.wid`, `gem_open_hopo.wid`,
`gem_open_star.wid`, `gem_open_star_hopo.wid` or `gem_<color>_tap.wid` (`gem_green_tap.wid`...)
draws those instead. It's off while the band is online, where other players would have other
notes, and applies to songs loaded after it's turned on. The log says what it found in each
song (`Open and tap notes: ...`).

## Music videos

<img src="images/music-video.jpg" alt="No One Knows played with Queens of the Stone Age's music video behind the highway, the band hidden: the video's own band in place of the venue" width="640">

With `music_videos` on (the default), a song's own music video plays in the video venues in
place of their background clips, in time with the song, through pauses, restarts and practice
sections. Put the video in the `videos` folder beside the ini (or `music_videos_folder`), named
after the song's shortname: `20thcenturyboy.mp4` for 20th Century Boy. The log names the
shortname as a song starts (`No music video for 20thcenturyboy in music_videos_folder`).

FFmpeg decodes `.mp4`, `.m4v`, `.mov`, `.mkv`, `.webm`, `.avi` and `.wmv` in H.264, HEVC, VP9,
AV1 and most other codecs, so YouTube downloads play as they are. A video's sound isn't played.
A video that can't be decoded is logged (`Music video ...`), and the venue keeps its clips.

The settings are in Settings > Music Videos, and [the settings reference](settings-reference.md)
describes each. The ones most worth knowing:

| Setting | Default | |
|---|---|---|
| `music_video_venue_chance` | `100` | how often, in percent, a song with a video goes to one of the video venues. A forced venue and the Black Background modifier win. `forced_venue = video` puts every song in one |
| `music_video_hide_band` | on | the band isn't drawn while a video plays |
| `music_video_fit` | `fit` | a video that isn't 16:9: `fit` with black bars, `fill` cutting its edges, or `stretch` |
| `music_video_full_rate` | on | draws the venue every frame while a video plays, so 24, 25, 30, 50 and 60 fps videos show every frame. Costs about twice the venue's drawing |

### Syncing a video

A video's start is set by `video_start_time = <milliseconds>` in `<shortname>.ini` beside it
(Clone Hero's key). A positive value starts the video that far in; a negative one starts it that
far into the song.

- **Automatically** (`music_video_auto_sync`, on): when a song with its video is picked, band3
  matches the song's audio against the video's soundtrack before the song starts. When a match
  isn't clear nothing is written and the log gives the best guess (`Music video auto-sync: ...`).
  An offset already in the `.ini` is never replaced. Its working files are in a `.sync` folder
  beside the videos. Deleting it loses no offset, but most downloaded videos have no sound of
  their own, so syncing one again then downloads its sound again (a few MB) with yt-dlp.
- **A video cut otherwise than its song** (a skit, a radio edit, an extended intro) gets a map
  of its parts: `video_start_time` is the first part's offset, and `video_segments` the rest,
  each part's start in the song and its offset in milliseconds, or `gap` for a part the video
  hasn't (`video_segments = 61500:4100, 143000:gap`).
- **A video at another speed** than its song (NTSC's 29.97 fps runs 0.1% slow) gets
  `video_rate`: the video's seconds a second of the song (`video_rate = 0.998855`).
- **By hand:** while a video plays, `[` shows it 50 ms earlier and `]` 50 ms later; each press is
  saved to the `.ini`, and a note at the top of the screen shows the new offset.
- **On the [Music Videos screen](#music-videos-screen):** left and right move a song's offset
  10 ms, Y syncs it again.

### Finding videos

band3 finds and downloads songs' videos with [yt-dlp](https://github.com/yt-dlp/yt-dlp), which
it doesn't come with: set `music_video_ytdlp_path` (**yt-dlp program**, in Settings > Advanced) to `yt-dlp.exe`, or put
it on PATH. For YouTube, yt-dlp also needs a JavaScript runtime: [Deno](https://deno.com) or
Node.js (Bun and QuickJS work too), on PATH or beside yt-dlp or band3. A game started from
Steam on Linux (a Steam Deck) has none of these on its PATH, so band3 also looks in
`~/.deno/bin`, `~/.bun/bin` and `~/.local/bin`, where their installers put them. The Music Videos screen
warns when there's none; without one, YouTube refuses some videos (HTTP Error 403). Y on **Find
videos for every song** runs `yt-dlp -U`, worth doing now and then, as an old yt-dlp stops
finding videos.

- **Search for its video** looks on YouTube for "<artist> <title> official music video", checks
  the likeliest results by their sound against the song's, and saves the first sure match as
  `<shortname>.<ext>`, synced. Of equally likely uploads, the sharpest is tried first.
- **Only official videos are taken without asking:** the upload YouTube Music lists as the
  song's official video, the artist's own "official video", or an upload on the artist's own
  verified channel titled just "<artist> - <title>" (only when its sound can be matched with the
  song's). The artist's own "official video" goes before one YouTube Music lists on a channel
  that's neither the artist's nor verified. Otherwise the song is marked
  **No official video**, with its candidates and why each was passed over: **Choose from results**
  or **Search again**. One whose official video couldn't be downloaded is marked **Failed**
  instead, and tried again by the next batch search; with the network down or the disk full, the
  search pauses at that song.
- **Choosing:** **Choose from results** lists the top matches with each video's length compared to
  the song (Y opens it in your browser). Or **Paste URL** for any video yt-dlp supports, or
  **Choose file**. Manually chosen videos are kept: batch searches never replace them.
- **Many at once:** **Find missing videos** finds videos for songs without one, one at a time in
  the background, after showing an estimated download size (about 90 MB per song at 1080p). It
  pauses if a song's drive (such as an SD card) isn't connected. `music_video_ytdlp_args` adds
  yt-dlp options, such as `--cookies-from-browser firefox` for videos that require sign-in. Each
  song's status is kept in `band3_music_videos.json` in the user data folder.
- **Videos downloaded earlier** are checked against YouTube Music in the background while the
  launcher is open, and any that aren't the official video are flagged.
- **A video whose audio doesn't match the song** is flagged too. If band3 can't read a song's
  audio ahead of time, it checks once the song has played for at least a minute. Manually chosen
  videos and ones with a manual offset aren't flagged.
- **Flagged videos** have a yellow dot, and **Show** > **Flagged** lists them. Each offers **Find
  official video** (replaces it once found and synced) or **Keep current**.

### Music Videos screen

Open it from the launcher's menu, or Settings > Music Videos (in game too). Each song shows its
video status and resolution, and the right panel shows the selected song's thumbnail and offset.
LB and RB jump by letter, **Sort by** orders by title or artist, X finds a song's video, and A
opens its options (**Play video**, **Sync again**, **Search again**, **Choose from results**,
**Paste URL**, **Choose file**, **Delete video**).

**Show** filters the list: no video, has video, not synced, not sure, under 720p, to review, no
official video, flagged, failed, and unmatched files (misnamed videos). Two of the filters add a
batch action row:

- **Not synced:** **Sync unsynced videos** matches each video's audio against its song. Nothing is
  re-downloaded (only audio if the `.sync` cache entry is missing).
- **Under 720p:** **Find sharper copies** searches for higher-resolution uploads whose audio
  matches, keeping the old video until the replacement is ready. Manually chosen videos are
  skipped.

## Visualizers

With `visualizers` on, a video venue can show a music visualizer in place of its background
clips, drawn from the song as it plays. It's separate from music videos: a song whose music
video is picked to show keeps it, and every other song is put in a visualizer venue
`visualizer_venue_chance` percent of the time (Never, 25%, 50%, 75%, or
Always). `forced_venue = visualizer` puts every song in one. A forced venue and the Black
Background modifier win, as they do over music videos.

What it draws from, read as the song is picked:

- **The chart**: its beats and bars, its practice sections (a new section can change the
  look), each part's notes on Expert (the drums' kicks, snares and cymbals apart), and the
  lead vocals' lines.
- **The audio**: how loud each part is through the song, from the channels its songs.dta
  gives each part (`tracks`), so the drums, bass, guitar, keys, vocals and backing move apart.
  The game's own songs, and an encrypted song band3 can't decrypt, follow the mix's lows, mids
  and highs as it plays instead.
- **The album art**: its strongest colors make the palette. A song without art gets colors
  of its own, the same each time.
- **The game as it plays**: the venue's lights (the Stage Kit's colors, strobe and fog), a
  player's overdrive, and a broken streak.

The styles (`visualizer_style`):

| Style | |
|---|---|
| `album_art` | the album art, big and blurred, drifting and pulsing on the kick, a ring out from the middle on each beat |
| `band` | a light for each part where its player stands, swelling with its part and flaring, with a beam, on its notes |
| `warp` | swirling trails pushed by the drums and bass, with a ring each beat in the palette's colors |
| `lyrics` | the lead vocals' line, big and faint, lit as it's sung, with the next line under it |
| `led_wall` | a stage's LED wall, in the venue's light colors, its pattern changing every eight bars and each section |
| `spectrum` | an arena screen's bars, a group in each part's color, with falling peaks |
| `milkdrop` | MilkDrop presets, played by projectM ([below](#milkdrop-presets)) |

`auto` (the default) picks one for each song from its genre, the same each time, and with the
band shown leaves out the warp, lyrics and MilkDrop, which are too busy behind characters. **Backslash**
(`bind_visualizer_style`) changes the style showing to the next and saves it for the song as
`visualizer = <style>` in `<shortname>.ini` in the videos folder.

Every style is kept behind the highways: their part of the screen and the vocals' lane are
dimmed, and with the band shown it's dimmer still. `visualizer_hide_band` leaves the band out,
`visualizer_intensity` sets how much it moves (calm, normal, wild), and
`visualizer_no_flashing` keeps its brightness from rising more than three times a second, and
the venue's strobe off it. With `music_video_full_rate` on, it's drawn at 60 fps. The log says
what it found for each song (`Visualizer for ...`).

### MilkDrop presets

The `milkdrop` style plays MilkDrop presets (`.milk` files) through
[projectM](https://github.com/projectM-visualizer/projectm), which comes with band3 on Windows
and Linux. band3 doesn't come with presets: MilkDrop presets were shared freely but almost never
under a license, so each stays its author's to hand out. To add some:

1. Download [Cream of the Crop](https://github.com/projectM-visualizer/presets-cream-of-the-crop)
   (**Code > Download ZIP**), projectM's own pick of about 10,000 of the best presets, or any
   other pack of `.milk` files.
2. Unzip it into a folder named `milkdrop` beside `band3_config.ini` (beside `band3.exe` if
   there's no ini), folders and all; or anywhere, with `visualizer_presets_folder` naming it.
3. Many presets draw with pictures of their own: download the
   [texture pack](https://github.com/projectM-visualizer/presets-milkdrop-texture-pack) too and
   put its textures in a `textures` folder inside that one. band3 looks for them there and in
   the presets folder itself.

The presets folder is read as each song starts, so presets added while band3 runs show from the
next song.

- **When presets change**: at the song's practice sections, no sooner than 12 seconds after the
  last change (so a run of short sections is one preset), or every 16 bars in a song without
  sections, blending over 2.5 seconds. Each song goes through the presets in an order of its
  own, the same each time it's played.
- **In time with the song**: presets react to the game's mix as it plays, and move by the song's
  clock, so a pause holds them.
- **Slash** (`bind_visualizer_preset`) changes to the next preset and keeps it for the song, as
  `visualizer_preset = <its path in the folder>` in `<shortname>.ini` in the videos folder.
- A preset that fails to load, or takes over 22 ms a frame, is skipped for the rest of the
  session, and the log says so (`MilkDrop preset ...`).
- Presets go through the same dimming behind the highways as the other styles, and
  `visualizer_no_flashing` holds their brightness in check too. Many presets flash hard, so
  it's worth turning on for anyone sensitive to it.

It needs OpenGL 3.3, in a context of its own off screen whatever renderer band3 runs (EGL on
Linux, WGL on Windows); it isn't on macOS yet. Without projectM, an OpenGL context or presets,
the warp style shows in its place, and the log says why (`MilkDrop: ...`). On other platforms,
band3 looks for the system's libprojectM-4; projectM 4.1 works on Linux, with the presets on
projectM's own clock.

## Loose files (mods)

As with RB3Enhanced, a file on disk replaces the same file in the ARK, so mods such as custom
characters install without rebuilding the ARK. Put the file in the user data root's `game` folder
([Folders](#folders)) at its path inside the ARK, with its Xbox name (`gen` folders and `_xbox`
extensions). Files packaged for RB3Enhanced go in as they are, `(..)` folders included.

- If you play from an extracted folder, files in it replace ARK files too. An `.iso` or Games on
  Demand copy is never changed, so mods for one go in the `game` folder.
- So do files in `assets\imports` beside `band3.exe`, laid out like the `game` folder
  (`assets\imports\char\...`, `assets\imports\world\...`): a place for add-ons, such as converted
  Rock Band 1/2 or Guitar Hero content, that go with the install rather than the user data. When
  two folders have the same file, the user data's `game` folder wins, then `assets\imports`, then
  the game data.
- band3 lists these folders as it starts: a new file is used from the next launch, a changed
  one the next time the game loads it.
- A path over 250 characters is left out, with a warning, since the game can't open it.
- Each replaced file is logged as `NewFile: <path>`. If a mod doesn't show up, set `log_level =
  debug` to also list every file read from the ARK, marked `(ARK)`.
- A loose file can also replace one object inside a scene, and add custom characters and heads:
  see [Integrations](integrations.md#scene-objects-old-meshes-and-custom-characters).

## Content Import

![Settings > Content Import showing imported Guitar Hero World Tour, Guitar Hero: Aerosmith, and Guitar Hero III copies](images/content-import.png)

**Settings > Content Import** (available in both the launcher and in-game settings) converts
content from your own Xbox 360 copies of **Rock Band 1**, **Rock Band 2**, **Guitar Hero II**,
**Guitar Hero III**, **Guitar Hero: Aerosmith**, **Guitar Hero World Tour**, **Guitar Hero:
Metallica**, **Guitar Hero: Van Halen**, **Guitar Hero 5**, **Guitar Hero: Warriors of Rock**, and
**Band Hero** right on your PC, without sharing or downloading any game files. It also shows the
[Clone Hero and YARG songs](#clone-hero-and-yarg-songs) found in your song folders.

### Adding copies

Pick **Add a copy...** and choose a Games on Demand folder (either the title-ID folder, `00007000`,
or `<hash>.data`), a `.iso` disc image, or an extracted Xbox 360 disc folder. Picking a folder
holding several copies adds them together. This page doesn't search your drives for copies.

The first time you add or import a copy, band3 asks before doing a one-time download of a pinned
Python 3.11 runtime and its required packages (NumPy, Pillow, and Embree — verified by SHA-256
and kept in `<user data>\runtime\`).

### What each game imports

- **Songs** (Rock Band 1 & 2): builds individual disc-song packages under
  `<user data>\imports\<game>\songs\`. Any song you already have in `content_folders` (such as an
  official Export Pack) is skipped automatically. Newly imported songs added in game appear in
  Quickplay right away without restarting.
- **Venues** (Rock Band 1: 41 venues including 9 theaters; Rock Band 2: 56 venues including 11
  theaters): converts the clubs, arenas, and theaters with their crowd reactions, theater crowd
  loops, and band-name sign fonts. Use **Settings > Gameplay > Venue** (**Pick venues from**
  and **Venue**) to pick them.
- **Characters** (Rock Band 2, requires **Clothes**): adds the 99 classic stock Rock Band 1 and 2
  characters to the character roster (**Settings > Game > Profile > Characters screen** and in-game).
- **Clothes** (Rock Band 2): adds 241 classic Rock Band 2 tops, hair, hats, bandanas, and gloves
  to the character creator's shops.
- **In-game sounds** (Rock Band 1 and 2): builds the classic misses, overdrive, fail-out, and
  count-in sound bank (**Settings > Audio > In-game sounds: Classic**). When both games are added,
  Rock Band 2 supplies the shared bank.
- **Intro and credits movies** (Rock Band 1 and 2): copies the intro cinematic and end credits videos
  (**Settings > Game > Movies**).
- **Characters** (Guitar Hero II: 19 characters; Guitar Hero III: 23 characters; Guitar Hero:
  Aerosmith: 6 characters; Guitar Hero World Tour: 28 characters — 10 guest rockers and 18 story
  characters; Guitar Hero: Metallica: 16 characters; Guitar Hero: Van Halen: 8 characters; Guitar
  Hero 5: 15 characters; Guitar Hero: Warriors of Rock: 22 characters; Band Hero: 17 characters):
  converts each character's model, textures, hair/cloth physics, baked lighting, bone-length
  sidecar, and portrait into selectable custom characters (**Settings > Game > Profile > Characters
  screen** and in-game).

### Rebuilding, removing, and shadowed files

- Each game's converted files stay isolated under `<user data>\imports\<game>\` (mounted read-only
  between `<user data>\game\` and your Rock Band 3 game data). **Manage > Remove** deletes only
  band3's converted folder and never touches your Xbox 360 copy.
- When you change game-layer imports (venues, movies, sounds, clothes, characters) or rebuild
  existing imports while the game is running, band3 stages the change and applies it cleanly at the
  next start.
- If you previously copied a manual drop-in into `<user data>\game\` or `assets\imports`, Content
  Import detects those overlapping files and offers **Resolve file conflicts**, moving only the
  shadowing files to `<user data>\imports\shadowed_backup_<date>\` while leaving your settings and
  other mods untouched.

## Laptops and other low-powered systems

An integrated GPU shares the system's memory, and its power, with the CPU. band3 does what it
can there by itself, the picture the same:

- The [native renderer](native-renderer.md#settings) draws each world frame's venue ahead
  (`native_world_ahead`) by itself on an integrated GPU and on a Steam Deck. On a laptop's
  Radeon 680M at 1920x1200, 60 Hz, latency fell from 22.5 to 17.5 ms and repeated frames by a
  sixth.
- It draws the common venue materials with smaller versions of its shader
  (`native_view_shader_variants`, on by default): on that laptop repeated frames went from 83
  to 52 a minute.
- band3 also saves the CPU some work: the game's audio effects are skipped while all they do
  is process silence (`audio_idle_bypass`), and the songs' Vorbis decoding runs natively
  (`native_vorbis`), both on by default. The [settings reference](settings-reference.md#game-code)
  has the details.

The rest is the system's. On that laptop, with Windows' processor performance boost mode set to
Disabled, the processor package drew 11-12 W instead of sitting at its 22-24 W limit, repeated
frames fell from 24-48 to 6-15 a minute and the GPU's slowest frames from 27-51 ms to 13-18 ms:
the CPU's boost had been taking the GPU's share of the power budget. To try it, from an
elevated (administrator) prompt:

```
powercfg /setacvalueindex SCHEME_CURRENT SUB_PROCESSOR PERFBOOSTMODE 0
powercfg /setactive SCHEME_CURRENT
```

That's the setting for when it's plugged in, and it holds the CPU at its base clock for every
program (2.7 GHz on that laptop, rather than up to 4.5). `PERFBOOSTMODE 2` (Aggressive), set
the same way, puts it back. On a Steam Deck, `gpu_clock` holds the GPU's clock
([below](#steam-deck)); the CPU's boost is yours to set, with the Decky PowerTools plugin's
toggle.

## Steam Deck

On a Steam Deck, band3 defaults to:

- fullscreen and letterboxed (the game is 16:9, the screen 16:10);
- `frame_cap` 60 with vsync on, and the FPS counter off (Steam's overlay does that job);
- the [native renderer](native-renderer.md), which holds 60 fps in a song where the emulated
  GPU managed 48.

These fill in only what `band3.toml` and the command line leave unset, but win over
`band3_config.ini`. Turn `steam_deck_defaults` off (**Steam Deck settings** in Settings >
Display, then restart) to go back to the ini's. Keep `resolution_scale` at 1: the screen can't
show more than 720p, and scaling costs a lot of GPU time.

If songs drop a frame now and then, at camera cuts most of all, hold the GPU at one clock:
**GPU clock** in Settings > Display (`gpu_clock`, in MHz; 1600 is the Deck's fastest). Left to
itself the GPU slows down whenever it can, and a cut to a busy shot catches it slow. It does what
the Quick Access menu's Manual GPU Clock does, but checks that the GPU took it and shows a banner
if it didn't: Steam's can stay on in the menu while the GPU runs at its own clock. band3 puts back
what was there when it closes, also after a crash. It uses more battery, and needs the Linux build
on SteamOS.

To play in Game Mode, start band3 in Desktop Mode once and use [Add to
Steam](#adding-band3-to-steam).

Instruments on a Deck:

- The Deck has one USB-C port, so more than one instrument or dongle needs a hub.
- For PlayStation and Wii dongles, install the
  [udev rules](instruments.md#playstation-and-wii-instruments-experimental) from Desktop
  Mode. SteamOS has no password for `sudo` until you set one with `passwd`.
- The log says what type each controller reports and what it plays as (for example
  "A controller reports type 1 (gamepad); playing as 7 (guitar)"). If an instrument
  shows up as a gamepad, turn off Steam Input for band3 (its controller settings in
  Steam) and try again, and include the log line if you report it.

# slopband3: an AI-assisted band3_recomp experiment

A static recompilation of Rock Band 3 (Xbox 360) into a native PC game for Windows, Linux, and
(experimentally) macOS. Built on the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk).

Current status: very much playable, still a work in progress. This project is mostly for my own
use. I wanted to stop lugging my 360 to parties and add a bunch of things to the game I thought
would be cool. It felt like a waste to keep to myself, so if you enjoy it too, awesome.

AI disclaimer: this is a fork of [ihatecompvir/band3_recomp](https://github.com/ihatecompvir/band3_recomp)
where Claude/Qwen3.8-27B wrote the vast majority of the repo-specific code under my supervision and
direction. It builds on countless hours of work from the Rock Band and Harmonix community (see
[Credits](#credits)), but is not affiliated with or endorsed by any of the upstream maintainers.
Because of that, online multiplayer does not connect to the wider community and is hosted
independently. Do not go to them for help or technical questions with this project. I will never
take donations; if you want to support anybody, direct your gratitude toward the community and
maintainers who made this possible.

## Getting started

1. Download the latest nightly from [Releases](https://github.com/idio-sync/slopband3/releases/latest)
   and unzip it. On Windows, install the
   [Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe). The
   Apple Silicon macOS (`mac-arm64`) and 64-bit ARM Linux and Windows (`linux-arm64`,
   `win-arm64`) zips are experimental: nobody has run them yet, so expect problems. On a Mac, see
   the zip's `README.txt` first.
2. Bring your own copy of Rock Band 3 for Xbox 360: an `.iso` or a Games on Demand copy, played as
   it is with nothing to extract. No game files are included.
3. Start band3. The launcher opens on first run and sets the game up: pick your copy, then the
   version to play. A disc copy needs Title Update 5, which the launcher can download, or
   [Rock Band 3 Deluxe](https://github.com/hmxmilohax/rock-band-3-deluxe/releases), which you
   download yourself. [Setting up the game](docs/settings.md#setting-up-the-game) has the details,
   including how to use a folder you've already extracted.

The nightlies also have an experimental [Android app](docs/android.md), played by tapping the notes.

On x86-64, requires an AVX2 CPU (Intel Core 4th gen / 2013 or newer, AMD Ryzen, or 2015+ AMD). If
it doesn't start, see [If band3 doesn't start](docs/settings.md#if-band3-doesnt-start). To build it
yourself, see [Building](docs/building.md).

## Features

**Gameplay & Modes**
- **Local multiplayer**: up to four players, each with their own profile, band, career, and save
  like on console, plus two players on the same part in Quickplay (two guitarists, two drummers,
  etc.)
- **[Head to Head](docs/instruments.md#head-to-head-experimental) (experimental)**: Rock Band 1's
  Score Duel and Tug of War for two players on the same part
- **[Blitz](docs/instruments.md#blitz-experimental) (experimental)**: Rock Band Blitz-style solo
  mode on a gamepad or keyboard; play the whole band on two lanes, switch between drums, bass,
  guitar, and keys with LB/RB, and build each part's multiplier across checkpoints
- **Party mode**: hide Career, Options, Quit, and other menu items while guests play
- **Gameplay tweaks**: adjustable hit window timing (can stop windows from shrinking on fast notes),
  forced venue, song and highway speed, Harmony fallback to lead vocals on songs without harmonies,
  and experimental [open and tap notes](docs/settings.md#open-and-tap-notes-experimental) on guitar
  and bass
- **Song mix**: per-part volume sliders (drums, bass, guitar, keys, vocals, and backing) in the
  launcher or mid-song ([details](docs/settings.md#song-mix))
- **Calibration presets**: save named audio and video lag presets per display and audio output (TV,
  headphones, receiver, CRT) and get notified when your current setup matches one
  ([details](docs/settings.md#calibration-presets))

**Songs, Backgrounds & Mods**
- **32,000 song limit**: reads Xbox 360 DLC and custom songs (`CON`/`LIVE`/`PIRS`) straight from
  folders with nothing to install
- **Drag-and-drop & Clone Hero / YARG**: drop files, folders, or `.zip` archives onto band3's window
  even while running ([details](docs/settings.md#dropping-songs-on-band3)), and drop in Clone Hero
  and YARG songs (`song.ini` folders and `.sng` files) for automatic background conversion
  ([details](docs/settings.md#clone-hero-and-yarg-songs))
- **Rock Band 3 Deluxe & RB3Enhanced**: full Deluxe support plus built-in RB3E network events, web
  API, script functions, and modifiers
- **Music videos**: found, downloaded, and synced automatically as venue backgrounds, including
  auto-install for Beatles and Green Day Rock Band song venues
  ([details](docs/settings.md#music-videos))
- **Visualizers**: reactive venue backgrounds (including MilkDrop presets) driven by the chart,
  instruments, album art, and lighting ([details](docs/settings.md#visualizers))

<img src="docs/images/music-video.jpg" alt="No One Knows played with Queens of the Stone Age's music video behind the highway, in place of the venue" width="400"> <img src="docs/images/music-video-band.jpg" alt="Herald of Darkness by Old Gods of Asgard: guitar, drums and keys highways and the vocals over the song's music video" width="400">

**Instruments & Controls** ([details](docs/instruments.md))
- **Console & PC instruments**: Xbox 360 and PC/XInput instruments and gamepads (including CRKD
  guitars in PC mode and Santroller adapters), Xbox One instruments on Windows, and PS3, Wii, PS4,
  PS5, and Guitar Hero World Tour PC guitars, drums, keyboards, and Pro Guitars (including PDP
  Riffmaster and CRKD) via their USB dongles, with native Rock Band and Guitar Hero detection
- **MIDI instruments**: electronic drum kits and MIDI keyboards as Pro Drums and Keys
- **Microphones**: USB microphones (including harmonies), with optional low-latency direct
  monitoring (~30 ms instead of ~80 ms)
- **Gamepads & keyboard**: play guitar or bass with remappable frets/strum or auto-strum
  ([details](docs/instruments.md#playing-guitar-on-a-gamepad-or-the-keyboard)), or use
  [Two lanes](docs/instruments.md#two-lanes-experimental) (experimental) with no strumming
- **Menus & touch**: mouse and keyboard in menus (point, click, and type on the song list to
  search), plus experimental [touch controls](docs/android.md) to tap notes directly on the highway
  (made for the Android version, untested on a phone yet)
- **Instrument Lab (F6)**: a virtual instrument and live view of what the game reads from each
  controller

**Online & LAN Play** ([details](docs/online.md))
- **Rooms, Discord & direct IP**: join friends by room code on an independently hosted Rooms server
  (or host your own), via Discord's **Ask to Join**, or direct by IP/address with no server at all
- **GoCentral**: leaderboards and Battles on an independently hosted
  [GoCentral](https://github.com/ihatecompvir/GoCentral) server
- **LAN Play**: PCs in the same room find each other without a code or server, and the host's
  speakers play audio for everyone with synced game clocks so timing stays tight (online play
  doesn't do this)

<img src="docs/images/discord-join-request.png" alt="A friend's request over the main menu, in the pause menu's style: JOIN REQUEST, Stagehand wants to join your band, with ACCEPT and DECLINE" width="400"> <img src="docs/images/rooms-menu.png" alt="The Rooms menu: YOUR CODE HOST0001 in large type, then JOIN A FRIEND and CLOSE" width="400">

**Web, Lights & Integrations** ([details](docs/integrations.md))
- **Companion web page**: browse the library from your phone, queue the next song, check score
  history, and download customs from [RhythmVerse](https://rhythmverse.co) without restarting
- **[Party queue](docs/integrations.md#party-queue)**: guests scan a QR code to request songs and
  sign up for instruments (on your Wi-Fi or over the internet) while you run the queue from your
  phone
- **Karaoke web page**: pull up synced lyrics on a second screen or tablet
- **Stage Kit lights**: USB Stage Kits, or wireless Pico W kits on the game's built-in Wi-Fi hotspot
- **Discord, scrobbling & smart home**: Discord Rich Presence, song requests from a Discord server,
  Last.fm and ListenBrainz scrobbling, and Home Assistant integration

<img src="docs/images/web-song-browser.png" alt="band3's web song browser: the library with album art and part difficulties, and the song now playing" width="400"> <img src="docs/images/web-rhythmverse.png" alt="The web page's RhythmVerse tab: custom songs with their part difficulties and Download buttons" width="400">

<img src="docs/images/karaoke.jpg" alt="The karaoke page during 20th Century Boy: the line being sung and the next, under the song's album art and the band's score, with each player's part along the bottom" width="640">

**Graphics** ([details](docs/native-renderer.md))
- **Native renderer**: runs the game's shaders directly with no GPU emulation; about twice as fast,
  and checked pixel by pixel against the original 360 renderer
- **Resolution & aspect ratio**: renders at your window resolution (1080p, 4K, etc.) instead of
  720p, and fills ultrawide, 16:10, 4:3, and other aspect ratios with more of the venue while
  keeping the HUD and highways at normal size
- **High refresh rate**: runs at your display's refresh rate (tested up to 240 fps), with a separate
  setting for the venue refresh rate
- **Optional visual upgrades**: supersampling, AMD FSR 1 upscaling, MSAA/FXAA, higher-resolution
  soft shadows, per-pixel drum kit lighting, sharper crowd, and 16-bit/dithered gradients

![20th Century Boy in a 21:9 window: the crowd and the lit stage fill the sides, the highway and HUD at their usual size in the middle](docs/images/ultrawide.jpg)

**Extra Content & Characters** ([details](docs/settings.md#content-import))
- **Content Import** (Settings, in both the launcher and in-game): convert your own Xbox 360 copies
  locally, with nothing downloaded or shared:
  - Rock Band 1 and 2: disc songs, venues (including theaters), 99 classic characters, 241 classic
    clothing items, classic in-game sounds, and intro/credits movies
  - Guitar Hero II, III, Aerosmith, World Tour, Metallica, Van Halen, 5, Warriors of Rock, and Band
    Hero: their characters (19, 23, 6, 28, 16, 8, 15, 22, and 17) as selectable band members, with
    their own proportions, lighting, hair and cloth physics, and portraits
- **Character customization & list**: grouped character list with Recent, Favorites, and hide
  options, **Face and Body** editing for existing characters, and drop-in custom characters (more
  games coming)

**Launcher, Saves & Quality of Life** ([details](docs/settings.md))
- **Launcher & pause menu**: launcher styled like Rock Band 3's menus, with the same settings
  in-game from the pause menu (Escape)
- **Xbox 360 saves & automatic backups**: import your existing Xbox 360 Rock Band 3 save right from
  Settings ([details](docs/settings.md#xbox-360-saves)), with automatic per-profile save backups on
  startup and in-app restore ([details](docs/settings.md#save-backups))
- **Portable & Steam-friendly**: Steam Deck defaults, portable installs, configurable save, cache,
  and song folders, and one click to add band3 to your Steam library with artwork
- **Updates & bug reports**: optional auto-updates for new releases, plus built-in **Report a Bug**
  that gathers redacted logs and crash reports without needing a GitHub account
  ([details](docs/settings.md#reporting-a-bug))

**Experimental**
- Real guitars with a hexaphonic MIDI pickup (Fishman TriplePlay, Roland GK) played as Pro Guitar
- [VR](docs/vr.md) through OpenXR (Windows)
- CRT TV output through a [MiSTer](https://github.com/MiSTer-devel) running
  [Groovy_MiSTer](https://github.com/psakhis/Groovy_MiSTer)

## Documentation

| Page | Covers |
|---|---|
| [Settings, folders and songs](docs/settings.md) | launcher and pause menu, calibration presets, Song mix, profiles and Xbox 360 saves, DLC and custom songs, Clone Hero and YARG songs, music videos, mods, Content Import, Steam Deck |
| [Settings reference](docs/settings-reference.md) | every setting, its default, and what it does |
| [Instruments and microphones](docs/instruments.md) | dongles, Xbox One, MIDI drums/keyboards/guitars, mics, controller lag, Head to Head, Blitz |
| [Playing online](docs/online.md) | room codes, joining by address, LAN Play, port forwarding, Discord's Ask to Join, GoCentral |
| [Integrations](docs/integrations.md) | Stage Kits, web page, party queue, Discord, scrobbling, Home Assistant, CRT TV, RB3Enhanced |
| [Native renderer](docs/native-renderer.md) | renderer settings, filling the window, what still differs |
| [VR](docs/vr.md) | experimental: setting up a headset, where you stand, the track and HUD, known issues |
| [Android](docs/android.md) | experimental: building and installing the app, touch controls, what's missing |
| [Building](docs/building.md) | building on Windows and Linux, tests, profiling |
| [band3 and milo-native-engine](docs/milo-native-engine.md) | how band3 compares to the other native Rock Band 3 project |

Contributor docs (test harness, render checks, internals) are in [docs/dev](docs/dev/).

## Credits

This recomp stands on the work of these projects:

**Recompilation**
- [band3_recomp](https://github.com/ihatecompvir/band3_recomp) by ihatecompvir and contributors:
  the original Rock Band 3 recompilation this fork builds on.
- [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk): the Xbox 360 recompiler and runtime band3
  is built with.

**Decompilations**
- [rb3-xenon](https://github.com/freeqaz/rb3-xenon) by freeqaz: decompilation of the Xbox 360 TU5
  executable. Function names come from its symbol map (`tools/import_rb3xenon_names.py`), and its
  source is the reference for hooks, instrument handling, and the renderer.
- [dc3-decomp](https://github.com/rjkiv/dc3-decomp) (MiloHax's Dance Central 3 decompilation):
  source of rb3-xenon's Milo engine code.
- [rb3](https://github.com/DarkRTA/rb3) (Wii Rock Band 3 decompilation): source of rb3-xenon's game
  code.
- [milo-native-engine](https://github.com/freeqaz/milo-native-engine) by freeqaz: reference for the
  native renderer.

**Rock Band community**
- [RB3Enhanced](https://github.com/RBEnhanced/RB3Enhanced): network event format, web API, script
  functions, modifiers, and custom song IDs.
- [Rock Band 3 Deluxe](https://github.com/hmxmilohax/rock-band-3-deluxe) by MiloHax: supported as a
  mod, and the source of the song source icons.
- [PlasticBand](https://github.com/TheNathannator/PlasticBand) and
  [PlasticBand-Unity](https://github.com/TheNathannator/PlasticBand-Unity) by TheNathannator:
  documentation behind Xbox 360, PlayStation, Wii, and Xbox One instrument support, plus
  [RB4InstrumentMapper](https://github.com/TheNathannator/RB4InstrumentMapper) as a reference for
  Xbox One support.
- [jloe01](https://www.youtube.com/@jloe01) on YouTube: venue recordings of The Beatles: Rock Band
  and Green Day: Rock Band, offered as background videos on the Music Videos screen.

**Emulators**
- [RPCS3](https://github.com/RPCS3/rpcs3): MIDI drum support is adapted from its emulated MIDI Pro
  Adapter.
- [Xenia](https://github.com/xenia-canary/xenia-canary): reference for textures, mip tails, and the
  gamma ramp in the native renderer, plus ucode dumps used by the shader research tools.

**Visualizer**
- [MilkDrop](https://www.geisswerks.com/milkdrop/) by Ryan Geiss: the visualizer whose `.milk`
  presets are used by MilkDrop mode.
- [projectM](https://github.com/projectM-visualizer/projectm) (LGPL-2.1): open-source MilkDrop
  reimplementation that plays those presets, loaded at runtime next to band3
  (`tools/build_projectm.sh`).

**Libraries**
- [RtMidi](https://github.com/thestk/rtmidi) (MIDI input),
  [inih](https://github.com/benhoyt/inih) (INI parsing),
  [miniupnpc](https://github.com/miniupnp/miniupnp) (UPnP port mapping),
  [stb_image_write and stb_truetype](https://github.com/nothings/stb) (album art and visualizer
  lyrics),
  [libvorbis](https://xiph.org/vorbis/) and [libogg](https://xiph.org/ogg/) (inverse MDCT and
  codebook decoding matching the game's audio),
  [QR Code generator](https://github.com/nayuki/QR-Code-generator) (web page QR code),
  [OpenXR](https://github.com/KhronosGroup/OpenXR-SDK) headers (experimental VR; loads the system
  runtime's own loader at runtime),
  [doctest](https://github.com/doctest/doctest) (unit tests),
  AMD [FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR) (MIT;
  `native_fsr` upscaling in `src/Render/shaders/ffx/`),
  [Tracy](https://github.com/wolfpld/tracy) (profiling), and SDL3 through the ReXGlue SDK.

Rock Band 3 is a trademark of Harmonix Music Systems. This project is not affiliated with or endorsed
by Harmonix, MTV Games, or Microsoft.

## License

[GPL-2.0](LICENSE.md).

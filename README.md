# slopband3: an AI-assisted band3_recomp experiment

A static recompilation of Rock Band 3 (Xbox 360) into a native PC game for Windows, Linux and
(experimentally) Mac OS. Built on the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk). 

Current status: very much playable but still a work in progress. This project is primarily for my usage. I wanted to stop having to lug my 360 to parties and also add a bunch of things to the game that I thought would be cool. If you enjoy it as well, awesome, because it felt like a waste to keep to myself.

AI disclaimer: this is a fork of [ihatecompvir/band3_recomp](https://github.com/ihatecompvir/band3_recomp) where Claude/Qwen3.8-27B wrote the vast majority of the repo specific code under my supervision and direction. It builds on the countless hours the dedicated individuals in the Rock Band and Harmonix community have put in (see [Credits](#credits)) but is not affiliated with nor endorsed by the maintainers of the upstream projects referenced here. Due to this, online multiplayer does not connect with the wider community and is instead hosted independently. Do not go to them for help or technical questions with this project. I will never take donations, if you wish to support anybody direct your gratitude towards the community and maintainers that this recomp takes so heavily from and who made this possible. 

## Getting started

1. Download the latest nightly from [Releases](https://github.com/idio-sync/slopband3/releases/latest)
   and unzip it. On Windows, install the
   [Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe).
2. Bring your own game. You need Title Update 5's or Rock Band 3 Deluxe's `default.xex` (the
   disc's won't run) and the `gen` folder with the `main` and `patch` ARKs. No game files are
   included. Rock Band 3 Deluxe is highly recommended.
3. Start band3. The launcher opens on the first run, and **Find Rock Band 3** locates the game's
   folder.

Needs a processor with AVX2: an Intel Core from 2013 (4th generation) or newer, or an
AMD Ryzen or a 2015 or newer AMD. If it doesn't start, see
[If band3 doesn't start](docs/settings.md#if-band3-doesnt-start). To build it yourself, see
[Building](docs/building.md).

## Features

**Playing**
- Up to four local players, each with their own profile, band, career and save as on console
- Two players on the same part (two guitarists, two drummers) in Quickplay
- [Head to Head](docs/instruments.md#head-to-head-experimental) (experimental): Rock Band 1's
  Score Duel and Tug of War for two players on the same part
- Picking Harmony for a song without harmonies sings its lead vocals instead of refusing the
  part, and Harmony stays your pick for the next song that has them
- Adjustable hit window timing setting (can stop the game shrinking windows on fast notes)
- Party mode: hide Career, Options, Quit and other menu items while guests play
- 32,000 song limit, DLC and custom songs (`CON`/`LIVE`/`PIRS`) read straight from folders with nothing to install
- Clone Hero and YARG songs (`song.ini` folders and `.sng` files) in the same folders, converted
  in the background ([details](docs/settings.md#clone-hero-and-yarg-songs))
- Open notes and tap notes from Clone Hero, YARG and Guitar Hero charts on guitar and bass
  ([experimental](docs/settings.md#open-and-tap-notes-experimental), in Settings > Gameplay)
- Rock Band 3 Deluxe support and built in RB3Enhanced functionality
- Mouse and keyboard in menus: point and click, and type on the song list to search it
- Forced venue, song speed and highway speed
- Music videos as the venue background, found, downloaded and synced automatically
  ([details](docs/settings.md#music-videos))
- Music visualizers as the venue background, drawn from each song's chart, instruments, album
  art and lights, some or all of the time, MilkDrop presets included
  ([details](docs/settings.md#visualizers))

<img src="docs/images/music-video.jpg" alt="No One Knows played with Queens of the Stone Age's music video behind the highway, in place of the venue" width="400"> <img src="docs/images/music-video-band.jpg" alt="Herald of Darkness by Old Gods of Asgard: guitar, drums and keys highways and the vocals over the song's music video" width="400">

**Instruments** ([details](docs/instruments.md))
- Xbox 360 instruments and gamepads
- PS3, Wii, PS4 and PS5 guitars, drums, keyboards and Pro Guitars through their USB dongles
- Xbox One instruments (Windows)
- Controllers natively detected as Rock Band or Guitar Hero, etc.
- Electronic drum kits and MIDI keyboards, played as pro drums and keys
- USB microphones, harmonies included
- The **Instrument Lab** (F6): a virtual instrument, and a live view of what the game reads from
  each controller

**Playing online** ([details](docs/online.md))
- Join friends by room code, through an independently hosted Rooms server (or server you run)
- Leaderboards and Battles through an independently hosted [GoCentral](https://github.com/ihatecompvir/GoCentral)
  server
- Joining a friend from Discord with **Ask to Join** (avoids hosted online infrastructure)
- Or join by address, with no server at all
- **LAN Play**: PCs in one room find each other with no code or server, and the host's speakers
  play the song for everyone. Game clocks are synchronized so game timing between players is as
  close as possible (online play does not do this).

<img src="docs/images/discord-join-request.png" alt="A friend's request over the main menu, in the pause menu's style: JOIN REQUEST, Stagehand wants to join your band, with ACCEPT and DECLINE" width="400"> <img src="docs/images/rooms-menu.png" alt="The Rooms menu: YOUR CODE HOST0001 in large type, then JOIN A FRIEND and CLOSE" width="400">

**Integrations** ([details](docs/integrations.md))
- RB3Enhanced-compatible network events, web API, script functions and modifiers, so Deluxe's
  RB3E features work
- Stage Kit lights over USB, or wireless Pico W kits on the game's own Wi-Fi hotspot
- A web page for your phone: browse the library, queue the next song, see score history, and
  download custom songs from [RhythmVerse](https://rhythmverse.co) without a restart
- Song requests from a Discord server
- A [party queue](docs/integrations.md#party-queue): guests scan a QR code to ask for songs and
  sign up for instruments, and you host from your phone, with the instruments locked out of the
  menus
- A karaoke web page you can pull up on a second screen, tablet, etc.
- Discord Rich Presence, Last.fm and ListenBrainz scrobbling, and Home Assistant integrations

<img src="docs/images/web-song-browser.png" alt="band3's web song browser: the library with album art and part difficulties, and the song now playing" width="400"> <img src="docs/images/web-rhythmverse.png" alt="The web page's RhythmVerse tab: custom songs with their part difficulties and Download buttons" width="400">

<img src="docs/images/karaoke.jpg" alt="The karaoke page during 20th Century Boy: the line being sung and the next, under the song's album art and the band's score, with each player's part along the bottom" width="640">

**Graphics** ([details](docs/native-renderer.md))
- A native renderer that draws the game's own shaders with no emulated GPU: about twice as fast,
 and meticulously checked pixel by pixel against the original 360 renderer's picture
- Draws at the window's resolution (1080p, 4K, etc.), not the console's 720p
- Fills ultrawide and 16:10, 4:3, etc. windows with more of the venue, keeping the HUD and highways at
  their usual size
- Runs at the display's refresh rate (tested up to 240 fps) with a separate setting for the venue refresh 

![20th Century Boy in a 21:9 window: the crowd and the lit stage fill the sides, the highway and HUD at their usual size in the middle](docs/images/ultrawide.jpg)

**Extra Content** ([details](docs/settings.md#content-import))
- **Content Import** (Settings, in the launcher and in game): convert your own Xbox 360 copies on
  your PC, with nothing downloaded or shared:
  - Rock Band 1 and 2: their disc songs, venues (theaters included), 99 classic characters, 241
    classic clothing items, classic in-game sounds, and intro and credits movies
  - Guitar Hero II, III, Aerosmith, World Tour, Metallica, Van Halen, 5, Warriors of Rock and Band
    Hero: their characters (19, 23, 6, 28, 16, 8, 15, 22 and 17) as selectable band members, with
    their own proportions, lighting, hair and cloth physics, and portraits
- A character list in sections, with Recent and Favorites at the top, and any character can be
  hidden
- Change a character's face and body after making it: **Face and Body** in Customize Character
- Custom characters as drop-ins (more games coming)
- Auto install option for Beatles and Green Day Rock Band venue background videos per song

**Settings** ([details](docs/settings.md))
- A launcher styled like Rock Band 3's menus, and the same settings in game from the pause menu
  (Escape)
- Steam Deck defaults, portable installs, and configurable save, cache and song folders
- Optional auto update when new releases are published

**Experimental**
- Real guitars with a hexaphonic MIDI pickup (Fishman TriplePlay, Roland GK), played as a Pro
  Guitar
- [VR](docs/vr.md) through OpenXR (Windows)
- Playing on a CRT TV through a [MiSTer](https://github.com/MiSTer-devel) running
  [Groovy_MiSTer](https://github.com/psakhis/Groovy_MiSTer)

## Documentation

| Page | Covers |
|---|---|
| [Settings, folders and songs](docs/settings.md) | the launcher and pause menu, folders, profiles, DLC and custom songs, Clone Hero and YARG songs, music videos, mods, Content Import, Steam Deck |
| [Settings reference](docs/settings-reference.md) | every setting, its default and what it does |
| [Instruments and microphones](docs/instruments.md) | dongles, Xbox One, MIDI drums, keyboards and guitars, mics, controller lag, Head to Head |
| [Playing online](docs/online.md) | room codes, joining by address, LAN Play, port forwarding, Discord's Ask to Join, GoCentral |
| [Integrations](docs/integrations.md) | Stage Kits, the web page, Discord, scrobbling, Home Assistant, CRT TV, RB3Enhanced |
| [Native renderer](docs/native-renderer.md) | renderer settings, filling the window, what still differs |
| [VR](docs/vr.md) | experimental: setting up a headset, where you stand, the track and HUD, known issues |
| [Building](docs/building.md) | building on Windows and Linux, tests, profiling |
| [band3 and milo-native-engine](docs/milo-native-engine.md) | how band3 compares to the other native Rock Band 3 project |

Contributor docs (test harness, render checks, internals) are in [docs/dev](docs/dev/).

## Credits

This recomp stands on the work of these projects:

**Recompilation**
- [band3_recomp](https://github.com/ihatecompvir/band3_recomp) by ihatecompvir and its
  contributors: the original Rock Band 3 recompilation this fork builds on.
- [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk): the Xbox 360 recompiler and
  runtime band3 is built with.

**Decompilations**
- [rb3-xenon](https://github.com/freeqaz/rb3-xenon) by freeqaz: a decompilation of the
  same Xbox 360 TU5 executable. Function names are imported from its symbol map
  (`tools/import_rb3xenon_names.py`), and its source is the reference for this project's hooks,
  instrument handling and renderer.
- [dc3-decomp](https://github.com/rjkiv/dc3-decomp), the MiloHax decompilation of Dance
  Central 3: the source of rb3-xenon's Milo engine code.
- [rb3](https://github.com/DarkRTA/rb3), the decompilation of the Wii version of Rock
  Band 3: the source of rb3-xenon's game code.
- [milo-native-engine](https://github.com/freeqaz/milo-native-engine) by freeqaz: a
  reference for the native renderer.

**Rock Band community**
- [RB3Enhanced](https://github.com/RBEnhanced/RB3Enhanced): This project follows its network
  event format, web API, script functions, modifiers and custom song IDs.
- [Rock Band 3 Deluxe](https://github.com/hmxmilohax/rock-band-3-deluxe) by MiloHax:
  supported as a mod, and the source of the song source icons.
- [PlasticBand](https://github.com/TheNathannator/PlasticBand) and
  [PlasticBand-Unity](https://github.com/TheNathannator/PlasticBand-Unity) by
  TheNathannator: the documentation behind the Xbox 360, PlayStation, Wii and Xbox One
  instrument support, and [RB4InstrumentMapper](https://github.com/TheNathannator/RB4InstrumentMapper),
  which the Xbox One support was checked against.
- [jloe01](https://www.youtube.com/@jloe01) on YouTube: the recordings of The Beatles: Rock
  Band and Green Day: Rock Band's venues that the Music Videos screen offers as those songs'
  background videos.

**Emulators**
- [RPCS3](https://github.com/RPCS3/rpcs3): MIDI drum support is adapted from its emulated MIDI Pro Adapter.
- [Xenia](https://github.com/xenia-canary/xenia-canary): the native renderer reads
  textures, mip tails and the gamma ramp as Xenia does, and the shader research tools
  read its ucode dumps.

**Visualizer**
- [MilkDrop](https://www.geisswerks.com/milkdrop/) by Ryan Geiss: the music visualizer whose
  presets (`.milk` files) the visualizer's MilkDrop look plays.
- [projectM](https://github.com/projectM-visualizer/projectm) (LGPL-2.1): the open-source
  reimplementation of MilkDrop that plays those presets, loaded at run time beside band3
  (`tools/build_projectm.sh`).

**Libraries**
- [RtMidi](https://github.com/thestk/rtmidi) (MIDI input),
  [inih](https://github.com/benhoyt/inih) (INI parsing),
  [miniupnpc](https://github.com/miniupnp/miniupnp) (UPnP port mapping),
  [stb_image_write](https://github.com/nothings/stb) (album art) and stb_truetype (the
  visualizer's lyrics),
  [libvorbis](https://xiph.org/vorbis/) and [libogg](https://xiph.org/ogg/) (the songs' inverse
  MDCT and codebook decoding, as the game's copies compute them),
  [QR Code generator](https://github.com/nayuki/QR-Code-generator) (the web page's QR code),
  the [OpenXR](https://github.com/KhronosGroup/OpenXR-SDK) headers (VR, experimental; the
  loader is the runtime's own, loaded at run time),
  [doctest](https://github.com/doctest/doctest) (unit tests),
  AMD [FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR) (MIT;
  the native renderer's `native_fsr` upscaling, `src/Render/shaders/ffx/`),
  [Tracy](https://github.com/wolfpld/tracy) (profiling), and SDL3 through the ReXGlue SDK.

Rock Band 3 is a trademark of Harmonix Music Systems. This project is not affiliated with
or endorsed by Harmonix, MTV Games or Microsoft.

## License

[GPL-2.0](LICENSE.md).

# slopband3: an AI-assisted band3_recomp experiment

A static recompilation of Rock Band 3 (Xbox 360) into a native PC game for Windows, Linux and
the Steam Deck, built on the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk). Playable,
still a work in progress.

This is a fork of [ihatecompvir/band3_recomp](https://github.com/ihatecompvir/band3_recomp).
Claude/Qwen3.8-27B wrote the vast majority of the code specific to this fork. I wanted Rock Band
on my Steam Deck and laptop instead of lugging a 360 to parties, so this has the features I
wanted. Other recomp projects lean on AI far less, if you'd rather use one of those. If you like
this one, awesome. If not, I get it. Either way, rock on.

It builds on the countless hours the Rock Band and Harmonix community has put in (see
[Credits](#credits)).

## Getting started

1. Download the latest nightly from [Releases](https://github.com/idio-sync/band3_recomp/releases/latest)
   and unzip it. On Windows, install the
   [Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe).
2. Bring your own game. You need Title Update 5's or Rock Band 3 Deluxe's `default.xex` (the
   disc's won't run) and the `gen` folder with the `main` and `patch` ARKs. No game files are
   included. Rock Band 3 Deluxe is highly recommended.
3. Start band3. The launcher opens on the first run, and **Find Rock Band 3** locates the game's
   folder.

band3 needs a processor with AVX2: an Intel Core from 2013 (4th generation) or newer, or an
AMD Ryzen or a 2015 or newer AMD. If it doesn't start, see
[If band3 doesn't start](docs/settings.md#if-band3-doesnt-start). To build it yourself, see
[Building](docs/building.md).

## Features

**Playing**
- Up to four local players, each with their own profile, band, career and save
- DLC and custom songs (`CON`/`LIVE`/`PIRS`) read straight from folders, nothing to install
- Rock Band 3 Deluxe support
- Mouse and keyboard in menus: point and click, and type on the song list to search it
- Forced venue, song speed and highway speed
- Music videos as the venue background, found, downloaded and synced automatically
  ([details](docs/settings.md#music-videos))

<img src="docs/images/music-video.jpg" alt="No One Knows played with Queens of the Stone Age's music video behind the highway, in place of the venue" width="400"> <img src="docs/images/music-video-band.jpg" alt="Herald of Darkness by Old Gods of Asgard: guitar, drums and keys highways and the vocals over the song's music video" width="400">

**Instruments** ([details](docs/instruments.md))
- Xbox 360 instruments and gamepads
- PS3, Wii, PS4 and PS5 guitars, drums, keyboards and Pro Guitars through their USB dongles
  (experimental)
- Electronic drum kits and MIDI keyboards, played as pro drums and keys
- USB microphones, harmonies included (experimental)
- The **Instrument Lab** (F6): a virtual instrument, and a live view of what the game reads from
  each controller

**Playing online** ([details](docs/online.md))
- Join friends by room code, through band3's own Rooms server or one you run
- Or join by address, with no server at all
- **LAN Play**: PCs in one room find each other with no code or server (LAN Play in each
  player's overshell), and the host's speakers play the song for everyone, the other PCs'
  notes kept in step with them
- Leaderboards and Battles through a [GoCentral](https://github.com/ihatecompvir/GoCentral)
  server: band3's own, `rockband.idiosynchronic.com`, by default, or one you run

<img src="docs/images/discord-join-request.png" alt="A friend's request over the main menu, in the pause menu's style: JOIN REQUEST, Stagehand wants to join your band, with ACCEPT and DECLINE" width="400"> <img src="docs/images/rooms-menu.png" alt="The Rooms menu: YOUR CODE HOST0001 in large type, then JOIN A FRIEND and CLOSE" width="400">

**Integrations** ([details](docs/integrations.md))
- RB3Enhanced-compatible: network events, web API, script functions and modifiers, so Deluxe's
  RB3E features work
- Stage Kit lights over USB, or wireless Pico W kits on band3's own Wi-Fi hotspot
- A web page for your phone: browse the library, queue the next song, see score history, and
  download custom songs from [RhythmVerse](https://rhythmverse.co) without a restart
- Song requests from a Discord server
- A karaoke page for a screen facing the room
- Discord Rich Presence, Last.fm and ListenBrainz scrobbling, and Home Assistant

<img src="docs/images/web-song-browser.png" alt="band3's web song browser: the library with album art and part difficulties, and the song now playing" width="400"> <img src="docs/images/web-rhythmverse.png" alt="The web page's RhythmVerse tab: custom songs with their part difficulties and Download buttons" width="400">

<img src="docs/images/karaoke.jpg" alt="The karaoke page during 20th Century Boy: the line being sung and the next, under the song's album art and the band's score, with each player's part along the bottom" width="640">

**Graphics** ([details](docs/native-renderer.md))
- A native renderer (the default on Windows and the Steam Deck) that draws the game's own
  shaders with no emulated GPU: about twice as fast, and checked pixel by pixel against the
  original picture
- Draws at the window's resolution (1080p, 4K), not the console's 720p
- Fills ultrawide and 16:10 windows with more of the venue, keeping the HUD and highways at
  their usual size
- Runs at the display's refresh rate

![20th Century Boy in a 21:9 window: the crowd and the lit stage fill the sides, the highway and HUD at their usual size in the middle](docs/images/ultrawide.jpg)

**Settings** ([details](docs/settings.md))
- A launcher styled like Rock Band 3's menus, and the same settings in game from the pause menu
  (Escape)
- Steam Deck defaults, portable installs, and configurable save, cache and song folders
- Optional notice when a newer nightly is out

**Experimental**
- Two players on the same part (two guitarists, two drummers) in Quickplay
- Xbox One instruments (Windows)
- Real guitars with a hexaphonic MIDI pickup (Fishman TriplePlay, Roland GK), played as a Pro
  Guitar
- Joining a friend from Discord with **Ask to Join**
- [VR](docs/vr.md) through OpenXR (Windows)
- Playing on a CRT TV through a [MiSTer](https://github.com/MiSTer-devel) running
  [Groovy_MiSTer](https://github.com/psakhis/Groovy_MiSTer)

## Documentation

| Page | Covers |
|---|---|
| [Settings, folders and songs](docs/settings.md) | the launcher and pause menu, folders, profiles, DLC and custom songs, music videos, mods, Steam Deck |
| [Settings reference](docs/settings-reference.md) | every setting, its default and what it does |
| [Instruments and microphones](docs/instruments.md) | dongles, Xbox One, MIDI drums, keyboards and guitars, mics, controller lag |
| [Playing online](docs/online.md) | room codes, joining by address, LAN Play, port forwarding, Discord's Ask to Join, GoCentral |
| [Integrations](docs/integrations.md) | Stage Kits, the web page, Discord, scrobbling, Home Assistant, CRT TV, RB3Enhanced |
| [Native renderer](docs/native-renderer.md) | renderer settings, filling the window, what still differs |
| [VR](docs/vr.md) | experimental: setting up a headset, where you stand, the track and HUD, known issues |
| [Building](docs/building.md) | building on Windows and Linux, tests, profiling |
| [band3 and milo-native-engine](docs/milo-native-engine.md) | how band3 compares to the other native Rock Band 3 project |

Contributor docs (test harness, render checks, internals) are in [docs/dev](docs/dev/).

## Credits

band3 stands on the work of these projects:

**Recompilation**
- [band3_recomp](https://github.com/ihatecompvir/band3_recomp) by ihatecompvir and its
  contributors: the original Rock Band 3 recompilation this fork builds on.
- [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk): the Xbox 360 recompiler and
  runtime band3 is built with.

**Decompilations**
- [rb3-xenon](https://github.com/freeqaz/rb3-xenon) by freeqaz: a decompilation of the
  same Xbox 360 TU5 executable. band3's function names are imported from its symbol map
  (`tools/import_rb3xenon_names.py`), and its source is the reference for band3's hooks,
  instrument handling and renderer.
- [dc3-decomp](https://github.com/rjkiv/dc3-decomp), the MiloHax decompilation of Dance
  Central 3: the source of rb3-xenon's Milo engine code.
- [rb3](https://github.com/DarkRTA/rb3), the decompilation of the Wii version of Rock
  Band 3: the source of rb3-xenon's game code.
- [milo-native-engine](https://github.com/freeqaz/milo-native-engine) by freeqaz: a
  reference for the native renderer.

**Rock Band community**
- [RB3Enhanced](https://github.com/RBEnhanced/RB3Enhanced): band3 follows its network
  event format, web API, script functions, modifiers and custom song IDs.
- [Rock Band 3 Deluxe](https://github.com/hmxmilohax/rock-band-3-deluxe) by MiloHax:
  supported as a mod, and the source of the song source icons.
- [PlasticBand](https://github.com/TheNathannator/PlasticBand) and
  [PlasticBand-Unity](https://github.com/TheNathannator/PlasticBand-Unity) by
  TheNathannator: the documentation behind band3's Xbox 360, PlayStation, Wii and Xbox One
  instrument support, and [RB4InstrumentMapper](https://github.com/TheNathannator/RB4InstrumentMapper),
  which the Xbox One support was checked against.
- [jloe01](https://www.youtube.com/@jloe01) on YouTube: the recordings of The Beatles: Rock
  Band and Green Day: Rock Band's venues that the Music Videos screen offers as those songs'
  background videos.

**Emulators**
- [RPCS3](https://github.com/RPCS3/rpcs3): band3's MIDI drum support is adapted from its
  emulated MIDI Pro Adapter.
- [Xenia](https://github.com/xenia-canary/xenia-canary): the native renderer reads
  textures, mip tails and the gamma ramp as Xenia does, and the shader research tools
  read its ucode dumps.

**Libraries**
- [RtMidi](https://github.com/thestk/rtmidi) (MIDI input),
  [inih](https://github.com/benhoyt/inih) (INI parsing),
  [miniupnpc](https://github.com/miniupnp/miniupnp) (UPnP port mapping),
  [stb_image_write](https://github.com/nothings/stb) (album art),
  [libvorbis](https://xiph.org/vorbis/) and [libogg](https://xiph.org/ogg/) (the songs' inverse
  MDCT and codebook decoding, as the game's copies compute them),
  [QR Code generator](https://github.com/nayuki/QR-Code-generator) (the web page's QR code),
  the [OpenXR](https://github.com/KhronosGroup/OpenXR-SDK) headers (VR, experimental; the
  loader is the runtime's own, loaded at run time),
  [doctest](https://github.com/doctest/doctest) (unit tests),
  [Tracy](https://github.com/wolfpld/tracy) (profiling), and SDL3 through the ReXGlue SDK.

Rock Band 3 is a trademark of Harmonix Music Systems. This project is not affiliated with
or endorsed by Harmonix, MTV Games or Microsoft.

## License

[GPL-2.0](LICENSE.md).

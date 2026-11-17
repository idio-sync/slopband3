# slopband3: an AI-assisted band3_recomp experiment

A static recompilation of Rock Band 3 (Xbox 360, Title Update 5, or Rock Band 3 Deluxe)
into a native PC game, built on the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk).
Playable, still a work in progress.

![A full band playing 20th Century Boy at 1080p on the native renderer: guitar, drums and keys highways below the vocal harmonies, the drummer behind them](docs/images/gameplay.jpg)

This is a fork of [ihatecompvir/band3_recomp](https://github.com/ihatecompvir/band3_recomp).
Claude/Qwen3.8-27B has created the vast majority of repo specific code here. I wanted to have
something I could keep on my Steam Deck/laptop so I didn't have to lug my 360 to parties
anymore. There are other recomp projects that have not utilized AI as much as this one 
has, if you'd rather go with one of those. This one was put together by me with features 
I wanted to see and use, for my personal use. If you like it, awesome. If not, I get it 
and don't blame you at all. Either way, rock on.

This project heavily builds on the work done by the Rock Band/Harmonix community, and 
would not have been possible without the countless hours of work done by others. 

You need your own copy of the game; no game files are included. RB3 Deluxe is highly recommended.
band3 needs a processor with AVX2: an Intel Core from 2013 (4th generation) or newer, or an
AMD Ryzen or a 2015 or newer AMD. Intel Pentiums and Celerons from before about 2020 lack it.

## Features

**Playing**
- Local multiplayer: up to four players, each controller its own player
- Profiles for every player, as on a 360: each their own band, career and save, signed in when
  they join and switched from the pause menu ([details](docs/settings.md#profiles))
- Players can share a part, such as two guitarists or two drummers, in Quickplay (experimental;
  [details](docs/instruments.md#sharing-a-part-experimental))
- DLC and custom songs (`CON`/`LIVE`/`PIRS`) read straight from folders, nothing to install
- Rock Band 3 Deluxe support
- A Quit button on the main menu
- The mouse in menus: point at a button or a song to highlight it, click to pick it, right click to go back
- Type on the song list to search it, with a Rock Band 3 Deluxe that has keyboard search
- Runs at the display's refresh rate (`frame_cap`)
- Forced venue, song speed and highway speed
- Music videos: a song's own video plays as the video venues' background, in time with the song
  - Found, downloaded and synced automatically, for one song or the whole library
    ([yt-dlp](https://github.com/yt-dlp/yt-dlp), not included), or fine-tuned with `[` and `]`
  - YouTube's VP9 and AV1 WebM, MP4 and more, through FFmpeg
    ([details](docs/settings.md#music-videos))
- Steam Deck defaults: fullscreen, letterboxed, vsync

<img src="docs/images/music-video.jpg" alt="No One Knows played with Queens of the Stone Age's music video behind the highway, in place of the venue" width="400"> <img src="docs/images/music-video-band.jpg" alt="Herald of Darkness by Old Gods of Asgard: guitar, drums and keys highways and the vocals over the song's music video" width="400">

**Instruments**
- Xbox 360 instruments and gamepads, through SDL or XInput
- PS3, Wii, PS4 and PS5 Rock Band guitars and drums (and PS3/Wii keyboards and Pro Guitars) through their USB dongles, and Xbox One
  ones on Windows (experimental)
- Electronic drum kits over MIDI, played as pro drums without a MIDI Pro Adapter
- MIDI keyboards, played as the keytar for Keys and Pro Keys, menus, pausing and overdrive included
- Real guitars with a hexaphonic MIDI pickup (Fishman TriplePlay, Roland GK), played as a Pro Guitar,
  menus included (experimental, untested with a real guitar; [controls](docs/instruments.md#midi-guitars-experimental))
- USB microphones, including harmonies (experimental)
- Pro Keys and Pro Guitar data
- Per-type controller lag
- The **Instrument Lab** (F6): a virtual instrument and a view of what the game reads from each one

**Playing online** (no Xbox Live)
- Join friends from Discord: press **Ask to Join** on a friend's Discord activity, they accept
  in band3, and your game goes online and joins their band by itself. Needs Discord, **Play
  online** and the host's UDP 9103 reachable (experimental, off by default;
  [how](docs/integrations.md#ask-to-join))
- Join by room code through a Liveless Rooms server: band3's own,
  `rockband.idiosynchronic.com`, by default, or a
  [band3-rooms](https://github.com/idio-sync/band3-rooms) you run at home or on a small VPS. The
  Rooms menu (F10, or Escape > Rooms) shows your code, joins a friend's, and with band3-rooms
  tells you if friends can't reach your game
- Or join by address, with no server at all ([Liveless](docs/integrations.md#liveless-online-play))
- Rock Central's online features (leaderboards, Battles) through a
  [GoCentral](https://github.com/ihatecompvir/GoCentral) server you run or are allowed to use
  (none is set; RBEnhanced's servers are for RB3Enhanced, so
  [ask them first](docs/integrations.md#gocentral-rock-central))

<img src="docs/images/discord-join-request.png" alt="A friend's request over the main menu, in the pause menu's style: JOIN REQUEST, Stagehand wants to join your band, with ACCEPT and DECLINE" width="400"> <img src="docs/images/rooms-menu.png" alt="The Rooms menu: YOUR CODE HOST0001 in large type, then JOIN A FRIEND and CLOSE" width="400">

**Integrations** (RB3Enhanced-compatible)
- Network events over UDP: Stage Kit lighting, song, band and venue info
- Stage Kits lit directly: Santroller and Xbox 360 Stage Kits plugged in by USB, and the Pico W wireless kits from [rb3e-stagekit-networked](https://github.com/idio-sync/rb3e-stagekit-networked) found and tested from Settings > Lights, with a Wi-Fi hotspot of band3's own for them to join
- A web page for browsing the song library from a phone and picking the next song (a QR code in the Music Library opens it), plus the RB3E web API
- Score history: every finished song's results, with played and stars filters and a History tab on that page
- Searching [RhythmVerse](https://rhythmverse.co) for custom songs from that page, and downloading them into the game without a restart
- Song requests from Discord: songs asked for on a Discord server through a [band3-bot](https://github.com/idio-sync/band3-bot) on your network are downloaded from RhythmVerse the next time the game is running
- A karaoke page for a screen facing the room: the lyrics as they're sung, in the game's own font and art
- Script functions, modifiers and unlock options, so Deluxe's RB3E features work
- Song source icons in the song list, from Deluxe's icons
- Discord Rich Presence: the song you're playing on your Discord profile
- Scrobbling to Last.fm and ListenBrainz
- Home Assistant: what the game is doing, and the Stage Kit lights, over MQTT or a webhook

<img src="docs/images/web-song-browser.png" alt="band3's web song browser: the library with album art and part difficulties, and the song now playing" width="400"> <img src="docs/images/web-rhythmverse.png" alt="The web page's RhythmVerse tab: custom songs with their part difficulties and Download buttons" width="400">

<img src="docs/images/karaoke.jpg" alt="The karaoke page during 20th Century Boy: the line being sung and the next, under the song's album art and the band's score, with each player's part along the bottom" width="640">

**Settings**
- A launcher laid out like Rock Band 3's menus, shown on the first run (Shift at startup brings it back on Windows): Play, Settings in twelve categories, Music Videos, Test Controllers, Report a Bug, and Find Rock Band 3 to look for the game's folder
- A pause menu (Escape, or both stick clicks) that pauses a song, with Resume, Settings, the
  Instrument Lab, Report a Bug and Quit Game
- In-game settings (the pause menu's Settings): the launcher's Settings over the running game,
  saved to `band3.toml`; Every SDK setting opens the SDK's own menu
- Configurable save, cache and song folders, including a portable install
- The nightlies tell you when a newer one is out (opt in; [details](docs/settings.md))

**Graphics**
- A native renderer, the default on Windows and on a Steam Deck: band3 draws each frame itself with the game's
  own shaders and no emulated Xbox 360 GPU, checked pixel by pixel against the emulated GPU
  - Faster: uncapped in a song, 442 fps against 234 on the emulated GPU; at 60 Hz the GPU
    is 13% busy against 28%
  - Sharper: it draws at the window's size (1080p, 4K), not the console's 720p
  - Fills ultrawide and 16:10 windows: the game draws at the window's shape, more of the
    venue to the sides or above and below, with the HUD and highways at their size in the
    middle and no black bars ([Filling the window](docs/native-renderer.md#filling-the-window))
  - `renderer` picks `native`, `emulated` (the default on Linux other than a Steam Deck) or
    `both` (F8 switches pictures); F9 opens its debug view
  - Played on Windows (Direct3D 12) and a Steam Deck (Vulkan, RADV); other Linux drivers are
    untested
  - Performance settings for slower GPUs and the Steam Deck: post effects, shadows, render
    size, drawing ahead
  - [Native renderer](docs/native-renderer.md) has the settings and what still differs
- VR (experimental, Windows): play in a headset through OpenXR (`vr`), with the venue
  in 3D around a 3D track ([settings](docs/settings-reference.md#native-renderer))
- CRT TV (experimental): play on a CRT through a [MiSTer](https://github.com/MiSTer-devel) running
  [Groovy_MiSTer](https://github.com/psakhis/Groovy_MiSTer), the picture as NTSC 480i or PAL 576i locked to the
  CRT and the sound with it, songs rearranged for 4:3 (`crt_output`,
  [details](docs/integrations.md#crt-tv-groovy_mister))

![20th Century Boy in a 21:9 window: the crowd and the lit stage fill the sides, the highway and HUD at their usual size in the middle](docs/images/ultrawide.jpg)

**Development**
- A scriptable test harness, render checks against the game's own picture, unit tests and CI
- Tracy profiling zones on RB3's engine systems

## Quick start

1. Get the [ReXGlue SDK v0.10.1](https://github.com/rexglue/rexglue-sdk/releases/tag/v0.10.1)
   and unpack its platform folder to `.rexglue-sdk` in the repository root.
2. Put the game's `default.xex` and `gen` folder (with the `main` and `patch` ARKs) in `assets/`.
   The xex must be Title Update 5's or Rock Band 3 Deluxe's: the disc's is a different build,
   which band3 refuses at startup.
3. Build (Windows, from a Visual Studio developer prompt):
   ```
   rexglue codegen band3_manifest.toml
   cmake --preset win-amd64-release
   cmake --build --preset win-amd64-release
   ```
4. Run `out\build\win-amd64-release\band3.exe` from the repository root. The launcher opens
   on the first run.

See [Building](docs/building.md) for the full requirements, the Linux steps, the checks
CI runs and profiling.

## Documentation

| Page | Covers |
|---|---|
| [Building](docs/building.md) | requirements, Windows and Linux builds, unit tests, compile check, profiling |
| [Settings, folders and songs](docs/settings.md) | the launcher, the pause menu and in-game settings, config files, where band3 keeps things, DLC and custom songs, music videos, loose-file mods, Steam Deck |
| [Settings reference](docs/settings-reference.md) | every setting: its default, the values it takes and what it does, generated from the build |
| [Instruments and microphones](docs/instruments.md) | Instrument Lab, PlayStation/Wii dongles, Xbox One instruments, MIDI drums, keyboards and guitars, USB mics, pro instruments, controller lag |
| [Integrations](docs/integrations.md) | network events, Stage Kit lights and the Wi-Fi hotspot, a CRT TV through a MiSTer, Home Assistant, Discord, scrobbling, the web server and its API, Discord song requests, GoCentral, Liveless online play, RB3Enhanced and Deluxe compatibility |
| [Test harness](docs/test-harness.md) | `band3ctl`: driving the game from scripts, and the game tests |
| [Native renderer](docs/native-renderer.md) | the native renderer, render checks, capture replay and parity measurement |

## band3 and milo-native-engine

[milo-native-engine](https://github.com/freeqaz/milo-native-engine) takes the other route
to a native Rock Band 3: a port. Decompiled source (rb3-xenon's, for the Xbox 360 version)
is rebuilt as native 64-bit C++ and linked against a shared engine that renders with WebGPU
and provides audio, input and file access. band3 instead runs the game's own executable,
statically recompiled.

| | band3 | milo-native-engine |
|---|---|---|
| Game code | the Xbox 360 executable, recompiled from PowerPC; it runs in an emulated 32-bit address space, on ReXGlue's implementation of the Xbox kernel | the decompiled source, rebuilt as native 64-bit C++ |
| What it needs | only the executable: every function runs, decompiled or not | a complete, working decompilation |
| Rendering | a native renderer, which reproduces the game's own shaders and is checked against the game's picture pixel by pixel | WebGPU, with shaders of its own |
| Platforms | wherever ReXGlue runs: Windows and Linux | Windows, Linux, Mac and the web |
| Pros | playable now; the whole game runs as it shipped, so gameplay, timing, DLC and Deluxe behave as on a 360; the picture aims to match the 360's exactly | runs anywhere, the web included; the game can be changed at the source; no emulation layer, and ordinary C++ to debug |
| Cons | the emulated address space and kernel stay; changing the game means hooking recompiled functions; limited to ReXGlue's platforms | playable only once the decompilation is complete; the game behaves as the original only where the decompilation matches it; its own shaders don't reproduce the 360's picture |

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

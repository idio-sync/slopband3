# Android (experimental)

band3 as an Android app, with the touch screen as the instrument: tap the notes where they reach
the bottom of the highway. There's no strumming.

**Nobody has played it on a phone yet.** It builds, and the touch controls are unit tested, but
how it runs, how fast, and how the taps feel are unknown. Expect to find problems.

It needs a 64-bit ARM phone or tablet with Android 14 or newer and Vulkan.

## Installing

Get the `android-arm64-release` zip from the [latest nightly](https://github.com/idio-sync/slopband3/releases/latest),
unzip it on the phone and open `slopband3.apk`. Android asks first whether to allow apps from
outside its store. A nightly goes out without the zip when the Android build fails, so if it's
missing, look in an older one, or [build it yourself](#building).

To update, install a newer one over it; band3's own update check isn't in the Android version. If
Android says the signature doesn't match, copy the folder below to a computer before uninstalling
the old one: it has your save.

No game files are included. To add your own copy of Rock Band 3:

1. Start slopband3 once, so Android makes its folder, then close it.
2. Connect the phone to a computer over USB, in file transfer mode, and copy these into
   `Android/data/io.github.idio_sync.slopband3/files/band3` on it:
   - your `.iso` of the game
   - Rock Band 3 Deluxe's Xbox 360 zip, or Title Update 5
     ([what each one is](settings.md#setting-up-the-game))
   - any songs, in a folder of their own
3. Start slopband3 again. The launcher looks in that folder for the game, and its **Choose a file**
   screens start there.

If the computer can't open that folder, `adb` can. Files it copies have to be made readable:

```
D=/storage/emulated/0/Android/data/io.github.idio_sync.slopband3/files/band3
adb push rb3.iso $D/
adb shell chmod -R 777 $D
```

Uninstalling the app deletes the folder, your save included.

## Touch controls

**In a song:**

| Playing | Touch |
|---|---|
| Guitar, bass | Tap a lane to fret and strum together. Tap lanes together for a chord. Keep a finger down to hold a sustain, and slide it up or down for the whammy bar. |
| Drums | Tap the four lanes for the pads. For the kick, tap below the lanes. |
| Keys (five lanes) | Tap a lane, and keep the finger down to hold the note. |

Two buttons at the top pause and use overdrive. Android's Back pauses too.

A chord's fingers don't have to land at exactly the same moment: the strum goes at the first one,
and the game itself waits a moment for the rest of the frets.

**In menus,** tap something to choose it and drag a list to scroll it. There are also buttons for
back, up, down, start and a few more. The one with an instrument's name changes which instrument
the screen is, so pick that before joining the band. It always plays as player 1.

**Settings > Controllers > Touch screen** has these:

- **Touch controls** (`touch_controls`) turns all of this off, to play with a controller. It's on
  by default only on Android. Windows and Linux PCs with a touch screen can turn it on.
- **Touch instrument** (`touch_instrument`) is the same choice as the button in the menus.
- **Touch lanes** (`touch_layout`): **On the highway** puts the lanes where the game draws them
  with one player. **Across the screen** makes five bigger lanes along the bottom. Use that one on
  a small phone, or with two or more highways, where the game draws them somewhere else.
- **Show lane outlines** (`touch_guides`) draws the lanes' edges.

A phone's screen and Bluetooth sound both add delay, so calibrate in the game's own settings
before judging the timing, and use the speaker or wired headphones.

## Speed and picture

These settings start lower than on a PC, to go easy on a phone's GPU, battery and heat. The frame
rate cap is in Settings > Display, the rest in Settings > Graphics:

| Setting | On Android | On a PC |
|---|---|---|
| **Render resolution** (`native_max_height`) | 720p, scaled up to the screen | the window's size |
| **Sharper upscaling (FSR)** (`native_fsr`) | on | off |
| **Frame rate cap** (`frame_cap`) | 60 | the display's refresh rate |
| **Depth of field** (`native_depth_of_field`) | off | on |
| **Motion blur** (`native_motion_blur`) | off | on |

- On a fast phone with a 120 Hz screen, try the display's refresh rate: the game judges hits on its
  own frames, so more of them time a tap more finely. If it can't keep up, 60 plays better.
- If it can't hold 60, try a render resolution of 540p first.

To see how it runs, turn on the FPS counter in Settings > Display, in its **Detailed** style.

## What's missing

- Pro Guitar, Pro Keys, Pro Drums' cymbals, and vocals by touch
- More than one player on the touch screen
- Lefty flip: the touch lanes don't flip with the highway, so leave it off
- Anything that asks another site for something: the Title Update 5 download, RhythmVerse,
  scrobbling and update checks (the app is built without libcurl)
- Music videos (built without FFmpeg), MilkDrop presets, and MIDI instruments
- Android's own file picker, which gives band3 a document it can't open; copy files to the folder
  above instead

The emulated renderer is still there, but it asks more of a phone's Vulkan driver, so the native
one is the default.

If it doesn't start or something breaks, the log is in `logs` in the same folder, with a crash
report beside it if band3 crashed.

## Building

On Linux or macOS. rexglue doesn't publish its SDK for Android, so that's built first, from source.
You need what [building band3](building.md) needs for your system (without its SDK), and:

- an Android NDK with Clang 20 or newer (r29 works), with its folder in `ANDROID_NDK_HOME`
- the Android SDK's `platforms;android-34` and `build-tools;36.0.0`, with its folder in
  `ANDROID_HOME`
- a JDK, 17 or 21, and `zip`

Build tools 34, which rexglue's own guide names, can't package what JDK 21 compiles
(`Unsupported class file major version 65`).

Build the SDK, at the version `CMakeLists.txt` asks for, and link it into band3's folder:

```
git clone --recursive -b v0.16.1 https://github.com/rexglue/rexglue-sdk
cd rexglue-sdk
cmake --preset android-arm64
cmake --build out/build/android-arm64 --config Release --target install:Release
ln -s "$PWD/out/install/android-arm64" <band3>/.rexglue-sdk-android
```

It also builds `rexglue` for your own machine, which needs SDL's Linux packages; the configure
step names any that are missing.

Then band3, with `assets/default.xex` in place as for [any other build](building.md#game-files):

```
.rexglue-sdk-android/host/bin/rexglue codegen band3_manifest.toml
cmake --preset android-arm64-release
cmake --build --preset android-arm64-release
```

A first build takes as long as any other: hours on four cores, nearly all of it the generated
code. The APK is signed with a debug key. It's
`out/build/android-arm64-release/band3_android/Release/band3_android.apk`, and
`adb install -r` puts it on a connected phone. Its libraries are stripped of their symbols; band3's
with them stays in `symbols` in the build folder, for
[crash reports](building.md#crash-reports).

To only check that band3's own sources compile for Android, without the game or the wait, point
`tools/compile_check` at the NDK's toolchain file and the same SDK.

# Building band3

## Requirements

- [rexglue-sdk v0.16.1](https://github.com/rexglue/rexglue-sdk/releases/tag/v0.16.1). Unpack
  the zip for your platform and put the folder inside it (`win-amd64`, `linux-amd64`, ...) at
  `.rexglue-sdk` in the repository root, where the CMake presets look for it, so that
  `.rexglue-sdk/include/rex/version.h` exists.
- A copy of Rock Band 3 (Xbox 360) with the Title Update 5 (TU5) `default.xex`, or Rock
  Band 3 Deluxe's patched XEX.
- A processor with x86-64-v3 (AVX2, FMA, BMI1/2, LZCNT, MOVBE), to run the build: the
  presets compile for it. On one without, band3 says so and stops (`src/cpu_check.h`).
  For an older processor, `-march=x86-64-v2` in `CMAKE_C_FLAGS` and `CMAKE_CXX_FLAGS`
  builds one that needs only SSE4.2 and POPCNT (2008's Core i7 on), and the check then
  asks only for those; it costs about 5-10% more CPU time a frame (measured 2026-10-27).
- cmake, ninja and clang, plus:
  - **Windows:** Visual Studio with "Desktop development with C++". FFmpeg for [music
    videos](settings.md#music-videos) comes with the source in `deps/`, a trimmed LGPL build
    (rebuilt by `tools/build_ffmpeg.sh` in MSYS2's MinGW64 shell). `-DBAND3_FFMPEG_ROOT=<folder>`
    uses another; `-DBAND3_FFMPEG=OFF` leaves it out.
  - **Linux:** `sudo apt install build-essential git cmake ninja-build clang-20 lld-20 llvm-20 g++-13
    libasound2-dev libcurl4-openssl-dev libpipewire-0.3-dev libvulkan-dev`. The SDK asks for
    clang 20 or newer, lld and GCC 13's C++ library, and picks GCC 13's over a newer one that's
    installed too. llvm-20 has `llvm-profdata`, for [the profile](#the-profile). libvulkan-dev
    is for Vulkan's headers. ALSA is for MIDI drum kits, libcurl for
    [RhythmVerse](integrations.md#rhythmverse) and PipeWire's headers for `pipewire_audio`
    (band3 opens PipeWire's library itself, so it still starts without it); band3 builds
    without them, minus those features. FFmpeg for music videos comes with the source in `deps/`, as on Windows
    (rebuilt by `tools/build_ffmpeg_linux.sh`), since distributions ship different FFmpeg
    versions and band3 runs only with the one it was built with; without the zip, it builds
    against the system's (`pkg-config libavformat-dev libavcodec-dev libavutil-dev
    libswscale-dev`).
- projectM, which plays MilkDrop presets for the [visualizer](settings.md#milkdrop-presets),
  comes with the source in `deps/` for Windows and Linux (LGPL, built from a pinned commit of
  projectM's master by `tools/build_projectm.sh`, which also cross-builds the Windows DLL from
  Linux with MinGW-w64). Nothing is built against it: band3 loads it at run time, and the build
  copies it beside band3. `-DBAND3_PROJECTM_ROOT=<folder>` uses another build;
  `-DBAND3_PROJECTM=OFF` leaves it out.

## Game files

1. Clone the repository:
   ```
   git clone https://github.com/idio-sync/slopband3
   cd slopband3
   ```
2. Create an `assets` folder in the repository root and put in it:
   - the TU5 (or Deluxe) `default.xex`
   - the Xbox `gen` folder, with both the `main` and `patch` ARK files

## Windows

From the repository root, in a Visual Studio developer command prompt:

```
rexglue codegen band3_manifest.toml
cmake --preset win-amd64-release
cmake --build --preset win-amd64-release
```

The first configure downloads Microsoft's GameInput 3 package from NuGet (its header and
loader, for [Xbox One instruments](instruments.md#xbox-one-instruments)) into
the build folder. Without a connection the build goes on without Xbox One instruments,
saying so.

## Linux

```
rexglue codegen band3_manifest.toml
cmake --preset=linux-amd64-release -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20
ninja -C out/build/linux-amd64-release
```

PlayStation and Wii instrument dongles need a udev rule to be readable by your user; see
[Instruments](instruments.md#playstation-and-wii-instruments-experimental).

## 64-bit ARM Linux and Windows, and macOS (untested)

Nobody has run these yet. The nightly tries all three every time, calls them untested, and
goes out without one that doesn't build.

64-bit ARM Linux is cross-compiled, from Windows or x86-64 Linux, against an Ubuntu 24.04
arm64 sysroot. Put rexglue's `linux-arm64` SDK zip in `out/arm64/sdk/` (so that
`out/arm64/sdk/linux-arm64/lib/cmake` exists) and keep the host's SDK in `.rexglue-sdk`,
whose `rexglue` runs codegen. Then:

```
python -m pip install zstandard
python tools/arm64_sysroot.py out/arm64/sysroot
cmake --preset=linux-arm64-release
ninja -C out/build/linux-arm64-release
```

It needs clang, lld and a pkg-config (on Windows, `pip install pkgconf` and pass
`-DPKG_CONFIG_EXECUTABLE=<its pkgconf.exe>`). The sysroot is under 1 GB. On
Windows, `/bin`, `/sbin` and `/lib/aarch64-linux-gnu` in it are junctions:
remove them with `rmdir` before deleting the folder. The build uses the
system's FFmpeg at run time, not band3's x86-64 one.

The sysroot has GCC 13's C++ library, the one the SDK is built with; the SDK refuses any
other.

64-bit ARM Windows builds on an ARM Windows PC. rexglue releases no `win-arm64` SDK, and
v0.16.1's source needs `rexglue-win-arm64.patch` to compile for it, so build the SDK first,
from an ARM64 developer prompt with clang 22, CMake and Ninja (in Git Bash, from band3's
folder):

```
git -c core.autocrlf=false clone --branch v0.16.1 --recurse-submodules https://github.com/rexglue/rexglue-sdk.git ../rexglue-sdk
git -C ../rexglue-sdk apply "$PWD/rexglue-win-arm64.patch"
cmake -S ../rexglue-sdk --preset win-arm64 -DREXGLUE_BUILD_TESTS=OFF
cmake --build ../rexglue-sdk/out/build/win-arm64 --config Release --target install
```

Put `../rexglue-sdk/out/install/win-arm64` at `.rexglue-sdk`, then build as on
[Windows](#windows) with the `win-arm64-release` preset. `deps/` has no ARM FFmpeg or
projectM, GameInput's package has no ARM library, and Content Import's Python is x86-64's, so
this build plays only the music videos Media Foundation can and goes without the MilkDrop
visualizer, Xbox One instruments and Content Import.

macOS (Apple Silicon) builds on a Mac with rexglue's `mac-arm64` SDK in `.rexglue-sdk`,
`brew install ninja pkg-config ffmpeg`, and the `mac-arm64-release` preset. It targets
macOS 13.3, as the SDK's libraries do. The macOS code paths (`__APPLE__` in `src/`) were
written without a Mac; CI's compile check compiles them on one, but nobody has run them.
Off Windows band3 has mostly assumed Linux; `src/process_info.h` (the command line and executable, which
Linux reads from `/proc`) and `src/from_chars.h` (floating-point parsing, which
Apple's C++ library doesn't offer on macOS 13.3) cover what macOS lacks. To catch
what Apple's C++ library rejects without a Mac, the compile check
(`tools/compile_check`) can be cross-compiled for ARM Linux against Ubuntu's
libc++ (`libc++-18-dev` in the sysroot, `-DCMAKE_CXX_FLAGS="-nostdinc++ -isystem
<sysroot>/usr/lib/llvm-18/include/c++/v1"`).

## Android (experimental)

The `android-arm64-release` preset makes an APK, which the nightly has too. It needs rexglue's SDK built for Android from
source: [Android](android.md#building).

## Build tag

Each build names itself by `git describe` of the checkout (the log's `band3 build`
line, and the version a Liveless Rooms server sees, after `idio-sync/band3`). A build from source without
`.git` is `unknown` unless the configure passes `-DBAND3_BUILD_TAG=<tag>`, as the Nix
flake does with its revision.

## Last.fm API key

Last.fm scrobbling ([Integrations](integrations.md#scrobbling-lastfm-listenbrainz))
signs its calls with an API account's key and shared secret. They aren't in the
repository: pass them to the configure as `-DBAND3_LASTFM_API_KEY=<key>
-DBAND3_LASTFM_API_SECRET=<secret>`, or set environment variables of those names before
configuring (a `-D` value wins). The nightly Linux build takes them from the repository's
Actions secrets of the same names. Configure prints a line when it has none, and
`tools/package.py` warns before zipping such a build. Without them, Last.fm scrobbling
logs that it isn't available. ListenBrainz needs nothing.

The environment variables are only read at configure time: after setting them, re-run
the configure (or touch `CMakeLists.txt`) so an existing build folder picks them up.

## Packaging

To give a build to someone else, build it, then:

```
python tools/package.py
python tools/package.py --build-dir out/build/linux-amd64-release
```

It writes `out/package/slopband3-<commit>-<build folder>.zip`: band3 and the libraries beside
it, `settings-reference.md`, the licenses (band3's and those of the libraries built into it)
and a `README.txt` with what to install, where the game files go and a link to the
commit's source. No game files. `band3.map` and `band3.pdb` go beside the zip, not in
it: keep them to read crash reports from that build. With uncommitted changes to tracked
files it stops unless `--allow-dirty`.

The repository's nightly releases, and the check that tells a nightly build about a newer
one, are described in [Releases and the update check](dev/releases.md), which also covers
regenerating `settings-reference.md` after a setting changes.

## Crash reports

When band3 crashes (`abort()`, `std::terminate`, or an unhandled exception or fatal signal),
it writes the stack to the log and to `logs/crash-<start>-<pid>.txt` beside the executable.

- The report's header names the build and binary (link time stamp, or Linux and Android build id).
- The next start tells the player where it is, and after a native renderer GPU hang suggests
  `renderer = emulated`. Its **Report** button opens the launcher on **Report a Bug**, which
  zips the run's log and crash report with the player's details taken out
  (`src/bug_report.h`; a new setting holding a password or account belongs in its
  `PrivateSetting` unless its name says so) and sends it to `report_url`, a
  [band3-reports](https://github.com/idio-sync/band3-rooms#bug-reports) server, which files it in a
  private repository. `tools/report.py` lists and fetches those. A fork that wants its players'
  reports needs its own server, or an empty `report_url`.
- The public way, or with `report_url` empty, opens the `.github/ISSUE_TEMPLATE/crash.yml` form with
  the start of the report filled in, cut to fit a link (`src/issue_report.h`). That goes to the
  repository a nightly was built from, else `idio-sync/slopband3`.
- Each run logs its ID (`band3 run 20261006-142122-29936`), which its crash report's name has
  too, so a log and a crash can be matched.
- On Windows a minidump goes beside it (`crash-<start>-<pid>.dmp`, newest five kept), for
  WinDbg with the build's `band3.pdb`.

Frames are module+offset. One in the game's code has its guest address instead, and one in band3 or
the SDK also says where in its function it is, `(fn+0x53 of 0x1A4)`: builds move functions, but that
stays the same until the function's own code changes. band3-reports puts crashes whose first three
such frames match in one issue (`Signature` in `src/bug_report.h`), except GPU hangs, which all end
in the same place. `tools/symbolize.py` names band3's (from the matching `band3.map` on
Windows, `addr2line` on Linux) and guest addresses (from `band3_functions.toml`):

```
python tools/symbolize.py out/build/win-amd64-release/logs/crash-20261006-142122-29936.txt
python3 tools/symbolize.py --elf band3 logs/crash-20261006-142122-29936.txt
```

- An Android report's frames are `libband3.so+0x...`. The app's library has no symbols, so pass the
  build's own as `--elf`: `out/build/android-arm64-release/symbols/libband3.so`, or the `.so` in the
  nightly run's `symbols-android-arm64-release` artifact. That needs `llvm-addr2line`.
- Frames in the SDK's libraries stay unnamed: the SDK ships no symbols.
- `BAND3_CRASH_TEST=abort`, `terminate`, `access-violation` or `stack-overflow` in the
  environment crashes band3 that way, to check the reporting.
- `BAND3_FULL_DUMP=1` makes a Windows minidump hold all of band3's memory, the guest's
  included (gigabytes), for finding what overwrote it.

## Checks

These run on every push (`.github/workflows/ci.yml`) and don't need the game.

Unit tests (no SDK needed; the first configure downloads toml++ 3.4.0, for the launcher's
config writer):

```
cmake -S tests -B out/tests
cmake --build out/tests
ctest --test-dir out/tests --output-on-failure
```

Compile check: compiles everything in `src/` against the ReXGlue SDK without codegen,
using a stand-in for `generated/band3_init.h`. On Windows, run it from a Visual Studio
developer prompt:

```
cmake -S tools/compile_check -B out/compile_check -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_PREFIX_PATH=<path to the rexglue SDK>
cmake --build out/compile_check
```

For checks that run the game itself, see the [test harness](dev/test-harness.md).

### Development

- The [test harness](dev/test-harness.md) launches the game and drives it with scripts
  (`tools/band3ctl.py`, `tests/game/*.b3t`).
- [Render checks](dev/render-checks.md) set the native renderer's picture against the game's.
- [The profile](#the-profile) below is what the compiler optimizes for.
- [Direct calls](#direct-calls) below is how hooks are found and linked.
- [Profiling](#profiling) below uses Tracy.
- [Native renderer internals](dev/native-renderer-internals.md) has how the renderer works.

## Updating the SDK

CI downloads its own copy of the SDK, so when you move `.rexglue-sdk` to a newer nightly,
move CI and the docs along with it. Otherwise the compile check keeps building against the
old SDK and fails as soon as band3 uses something only the new one has.

1. In `.github/workflows/ci.yml`, set `REXGLUE_SDK_TAG` to the release tag (e.g.
   `nightly-20260925-5cf287f4`) and `REXGLUE_SDK_VERSION` to the version in its zip names
   (e.g. `0.10.0.15-dev.g5cf287f` from `rexglue-sdk-0.10.0.15-dev.g5cf287f-win-amd64.zip`).
   The SDK cache is keyed by that version, so CI downloads the new one on its next run.
2. Update the SDK link and version under [Requirements](#requirements) above and in the
   README's quick start.
3. Run the compile check above against the new SDK before pushing.

## The profile

Release builds are optimized for `profiles/band3.proftext`, which counts how often each piece
of the recompiled game and of band3 ran in recorded play: about 4% less work a frame on the
game's thread, measured on two songs on Windows (2026-12-31). A function that has changed since
the recording is compiled as without a profile, so an old one does no harm. It needs the
compiler's own `llvm-profdata`, which LLVM's Windows installer brings; without it, configure
warns and builds without the profile. `-DBAND3_PROFILE=off` does without it too.

On Windows, build with the LLVM it was recorded with, 23.1.2, to get all of it: clang 22 names
and counts some of band3's own functions differently, and compiles those as without a profile.
Clang also names what's in an unnamed namespace by its source's full path there, so the profile
has the source instead, and configure puts in the names for your folder
(`cmake/profile_names.cmake`), and names any source it found none for. Linux's names differ
altogether: only the recompiled game's functions are optimized for the profile there.

Record again when much of the recompiled code has changed (a new SDK, new codegen options), or
much of the renderer (`src/Render`):
configure as usual with `-B out/build/record -DBAND3_PROFILE=record`, build, then play it with
`python tools/record_profile.py out/build/record/band3.exe` (Windows, about 25 minutes, with
nothing else running) and commit the new `profiles/band3.proftext`. Recorded with another LLVM,
it needs `LLVM_VERSION` in `.github/workflows` to follow.

## Direct calls

The generated code calls every function of the game by a weak name, so that a hook in `src` can
replace any of them, and the compiler can't inline a call to something that may be replaced.
x86-64 Windows and Linux release builds call the functions no hook replaces directly, and
optimize at link time (ThinLTO), which inlines across files: on Windows 4 to 5% less work a frame
on the game's thread in one song and 2 to 3% in another, on top of the profile's (2027-01-01);
not measured on Linux yet. Neither does much without the other.
The executable is about 5 MB larger, and a full build takes about a minute longer.

Each build reads which functions are hooked from `src` (`cmake/direct_calls_lists.cmake`), and a
new hook recompiles the generated files that call its function. A hook is found if its line
starts with a macro in capitals that has the function first: `extern "C" REX_FUNC(Game__Poll)`,
`REX_HOOK(Game__Poll, ...)` or a macro of band3's own. Calls would go past a hook that isn't
found, so the build checks the link map (`cmake/direct_calls_check.cmake`) and stops, naming the
function. It stops too if a library has a function of the same name as one of the game's.

`-DBAND3_DIRECT_CALLS=OFF` builds without all this. On Linux it needs an lld that reads what
clang writes, best of the same version; configure tries it, and warns and builds without if it
doesn't. Other systems don't have it yet. In a crash trace, an inlined function goes by the name
of the one it was inlined into.

## Profiling

Profiling is compiled into every build except Release. Build the `relwithdebinfo` preset
(`cmake --preset win-amd64-relwithdebinfo`, then `cmake --build --preset
win-amd64-relwithdebinfo`) and connect the [Tracy](https://github.com/wolfpld/tracy) 0.13.1
profiler to the running game. band3 adds zones for RB3's engine systems (`RB3 Game::Poll`,
`RB3 WorldCrowd::DrawShowing`, ...) next to the SDK's.

For comparable captures, turn on `autoplay` (Settings > Advanced > Developer settings > Test harness),
play the same song in the same venue each time, and turn `autosave` off (Settings > Advanced) to
keep the runs out of your profile.

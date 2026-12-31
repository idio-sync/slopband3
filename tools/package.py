"""package: zips a build of band3 for someone else to play.

  python tools/package.py                     out/build/win-amd64-release
  python tools/package.py --build-dir out/build/linux-amd64-release
  python tools/package.py --allow-dirty       a build with uncommitted changes

Build first: this packages what the build folder holds. It writes
out/package/slopband3-<commit>-<build folder>.zip, everything under a band3 folder:

  band3.exe (band3 on Linux) and the libraries beside it (rexruntime, rexgpu-xenos)
  settings-reference.md: every setting, its default and what it does, as
    docs/settings-reference.md has it (tools/settings_reference.py)
  LICENSE.md, and licenses/ for the libraries built into band3: each
    src/ThirdParty folder's LICENSE.txt (RtMidi's notice, from its header), the
    SDK's licenses folder (SDL3), and FFmpeg's and projectM's (their libraries, from
    deps/), which the build writes beside them (cmake/ffmpeg.cmake, cmake/projectm.cmake)
  README.txt: what to install, where the game files go, and where the source is
  files.txt: every other file in the zip, one per line, relative to band3/ with
    forward slashes. Written last. An installed band3 reads it to install a
    newer nightly over itself (src/Net/update_apply.h): which files are its own
    to move aside, and which the new build brings.

An Android build (out/build/android-arm64-release) zips its app the same way: slopband3.apk
in place of band3 and its libraries, and none of what only a PC uses (files.txt and Content
Import's scripts). Its library with symbols goes beside the zip as
slopband3-<commit>-<build folder>.so, for tools/symbolize.py to name a crash report's frames.

No game files: the player brings their own. band3.map goes beside the zip
(slopband3-<commit>-<build folder>.map), not in it: it resolves the frames a crash
trace from that build logs, so keep it for as long as the build is out there.
band3.pdb goes beside it the same way (slopband3-<commit>-<build folder>.pdb): its
public symbols name the frames in that build's minidumps, in WinDbg.

The commit in the name is HEAD's, and README.txt links its source, as GPLv2
asks of a binary. With uncommitted changes to tracked files the build may not
be that commit, so it stops unless --allow-dirty, which adds -dirty to the name.
A Windows build also writes its settings reference, and it stops if that isn't
docs/settings-reference.md (also unless --allow-dirty), since the zip's would
then be wrong for it.

Standard library only.
"""

import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import time
import zipfile

import settings_reference

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# what the band3_android target makes, in an Android build's folder
APK = os.path.join("band3_android", "Release", "band3_android.apk")
# and band3's library with the symbols the app's copy lacks (cmake/android_strip.cmake)
ANDROID_SYMBOLS = os.path.join("symbols", "libband3.so")
DEFAULT_BUILD = os.path.join("out", "build", "win-amd64-release")
OUT = os.path.join(REPO, "out", "package")
FALLBACK_URL = "https://github.com/idio-sync/slopband3"
VC_REDIST_URL = "https://aka.ms/vs/17/release/vc_redist.{}.exe"


def git(*args):
    return subprocess.run(["git", *args], cwd=REPO, check=True, capture_output=True,
                          text=True).stdout.strip()


def source_url():
    """The repository's web address, from origin (ssh or https)."""
    try:
        url = git("remote", "get-url", "origin")
    except subprocess.CalledProcessError:
        return FALLBACK_URL
    m = re.match(r"git@([^:]+):(.+)", url)
    if m:
        url = f"https://{m.group(1)}/{m.group(2)}"
    return url.removesuffix(".git") if url.startswith("https://") else FALLBACK_URL


def has_lastfm_key(build_dir):
    """False when build.ninja compiles scrobble.cpp with an empty Last.fm API key
    (CMakeLists.txt); None when there's no build.ninja to tell."""
    ninja = os.path.join(build_dir, "build.ninja")
    if not os.path.isfile(ninja):
        return None
    with open(ninja, encoding="utf-8", errors="replace") as f:
        return not re.search(r'BAND3_LASTFM_API_KEY=\\?"\\?"', f.read())


def binaries(build_dir):
    """band3's executable and the shared libraries beside it, and whether it's Windows's."""
    names = sorted(os.listdir(build_dir))
    windows = "band3.exe" in names
    exe = "band3.exe" if windows else "band3"
    if exe not in names:
        sys.exit(f"no band3 in {build_dir}: build it first")
    libs = [n for n in names
            if n.endswith((".dll", ".so", ".dylib")) or ".so." in n]
    if not libs:
        sys.exit(f"no rexruntime library beside band3 in {build_dir}")
    # macOS: the Vulkan loader, MoltenVK and its ICD file, which the SDK stages
    # in vulkan/ beside band3 (rexglue_helpers.cmake)
    vulkan = os.path.join(build_dir, "vulkan")
    if os.path.isfile(os.path.join(vulkan, "lib", "libMoltenVK.dylib")):
        for root, _, found in sorted(os.walk(vulkan)):
            for n in sorted(found):
                libs.append(os.path.relpath(os.path.join(root, n), build_dir).replace(os.sep, "/"))
    return [exe, *libs], windows


def rtmidi_license():
    """RtMidi's notice, from the top of its header: it has no license file."""
    with open(os.path.join(REPO, "src", "ThirdParty", "rtmidi", "RtMidi.h"),
              encoding="utf-8") as f:
        text = f.read()
    start = text.index("RtMidi: realtime MIDI i/o C++ classes")
    end = text.index("*/", start)
    return "\n".join(line.strip() for line in text[start:end].splitlines()).strip() + "\n"


def third_party_licenses(build_dir, sdk_dir=".rexglue-sdk"):
    """{name in licenses/: its text} for every library built into band3: one
    file per library, or a folder for an SDK library with several. `sdk_dir`:
    the SDK it was built with, in the repository."""
    def read(path):
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read()

    out = {}
    ffmpeg = os.path.join(build_dir, "ffmpeg-license.txt")
    if os.path.isfile(ffmpeg):
        out["ffmpeg.txt"] = read(ffmpeg)
    projectm = os.path.join(build_dir, "projectm-license.txt")
    if os.path.isfile(projectm):
        out["projectm.txt"] = read(projectm)
    third_party = os.path.join(REPO, "src", "ThirdParty")
    for lib in sorted(os.listdir(third_party)):
        path = os.path.join(third_party, lib, "LICENSE.txt")
        if os.path.isfile(path):
            out[f"{lib}.txt"] = read(path)
    out["rtmidi.txt"] = rtmidi_license()
    # licenses/ in the Windows SDK's zip, share/licenses/ in the Linux one's
    candidates = [os.path.join(REPO, sdk_dir, "licenses"),
                  os.path.join(REPO, sdk_dir, "share", "licenses")]
    sdk = next((c for c in candidates if os.path.isdir(c)), None)
    if not sdk:
        print(f"warning: no {' or '.join(candidates)}, so the zip lacks the SDK's "
              "libraries' licenses", file=sys.stderr)
        return out
    for lib in sorted(os.listdir(sdk)):
        folder = os.path.join(sdk, lib)
        if os.path.isfile(folder):  # LICENSE, the SDK's own (v0.16)
            out["rexglue.txt"] = read(folder)
            continue
        names = sorted(n for n in os.listdir(folder)
                       if os.path.isfile(os.path.join(folder, n)))
        for n in names:
            out[f"{lib}.txt" if len(names) == 1 else f"{lib}/{n}"] = read(os.path.join(folder, n))
    return out


def write_text(z, name, text):
    """`text` into the zip as `name`, readable by everyone once unzipped
    (writestr with a bare name gives 0600: on Linux only the one who unzipped
    it could read README.txt)."""
    info = zipfile.ZipInfo(name, date_time=time.localtime()[:6])
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = 0o644 << 16
    z.writestr(info, text)


def older_cpu_build(build_dir):
    """True when the build folder was configured for x86-64-v2 (docs/building.md),
    not the presets' x86-64-v3."""
    cache = os.path.join(build_dir, "CMakeCache.txt")
    if not os.path.isfile(cache):
        return False
    with open(cache, encoding="utf-8", errors="replace") as f:
        return any(line.startswith("CMAKE_CXX_FLAGS:") and "x86-64-v2" in line for line in f)


def target_platform(build_dir):
    """(system, processor) the build folder was configured for: ("Linux",
    "aarch64"), ("Darwin", "arm64"), ("Windows", "AMD64")... From CMake's
    CMakeFiles/<version>/CMakeSystem.cmake, which a toolchain file's target is
    in too, and the cache's CMAKE_OSX_ARCHITECTURES, which overrides a Mac's."""
    found = {}
    files = glob.glob(os.path.join(build_dir, "CMakeFiles", "*", "CMakeSystem.cmake"))
    for path in sorted(files)[-1:]:
        with open(path, encoding="utf-8", errors="replace") as f:
            for m in re.finditer(r'set\((CMAKE_SYSTEM_NAME|CMAKE_SYSTEM_PROCESSOR) "([^"]*)"\)',
                                 f.read()):
                found[m.group(1)] = m.group(2)
    cache = os.path.join(build_dir, "CMakeCache.txt")
    if os.path.isfile(cache):
        with open(cache, encoding="utf-8", errors="replace") as f:
            for line in f:
                if line.startswith("CMAKE_OSX_ARCHITECTURES:") and line.split("=", 1)[1].strip():
                    found["CMAKE_SYSTEM_PROCESSOR"] = line.split("=", 1)[1].strip()
    return found.get("CMAKE_SYSTEM_NAME", ""), found.get("CMAKE_SYSTEM_PROCESSOR", "")


def is_arm(processor):
    return processor.lower() in ("aarch64", "arm64")


def readme(commit, full_commit, windows, dirty, own_ffmpeg, older_cpus=False,
           system="", processor=""):
    arm = is_arm(processor)
    mac = system == "Darwin"
    lines = [
        f"band3 {commit}{' (with uncommitted changes)' if dirty else ''}: "
        "Rock Band 3, recompiled for PC.",
        "",
    ]
    if arm or mac:
        what = ("Apple Silicon Macs" if mac else "Windows on ARM"
                if windows else "64-bit ARM Linux")
        lines += [
            f"UNTESTED: a build for {what}. It compiles, but nobody has run it yet, so",
            "expect it not to start or to misbehave. Reports of what happens, with the",
            "log, are welcome.",
            "",
        ]
    if older_cpus:
        lines += [
            "An unsupported build for processors without AVX2. It needs SSE4.2: an Intel",
            "Core i3, i5 or i7 (2008) or newer, or an AMD Bulldozer (2011), Jaguar or",
            "Ryzen or newer. It takes about 5-10% more CPU time than the regular build,",
            "so on a processor with AVX2, use the regular one.",
            "",
        ]
    lines += ["Before the first start:"]
    if not older_cpus and not arm:
        lines += [
            "- band3 needs a processor with AVX2: an Intel Core from 2013 (4th generation)",
            "  or newer, or an AMD Ryzen or a 2015 or newer AMD. Intel Pentiums and Celerons",
            "  from before about 2020 lack it; band3 says so on one of those.",
        ]
    if windows:
        redist = "arm64" if arm else "x64"
        lines += [
            f"- Install the Microsoft Visual C++ Redistributable ({redist}), a recent one:",
            f"  {VC_REDIST_URL.format(redist)}",
        ]
        if arm:
            lines += [
                "- This build has no Xbox One instruments, MilkDrop visualizer or Content",
                "  Import (so no Clone Hero songs), and plays only the music videos Windows",
                "  itself can.",
            ]
    elif mac:
        lines += [
            "- band3 needs macOS 13.3 (Ventura) or newer, on an Apple Silicon Mac.",
            "- band3 isn't signed by a registered developer, so macOS refuses a downloaded",
            "  copy (\"damaged\" or \"can't be opened\"). Clear the download mark first, in",
            "  Terminal, from the folder holding the band3 folder:",
            "  xattr -dr com.apple.quarantine band3",
            "  then start it there with ./band3/band3.",
            "- For music videos, install FFmpeg (brew install ffmpeg); the log says which",
            "  library band3 looks for if it's missing.",
        ]
    elif not own_ffmpeg:
        lines += [
            "- For music videos, install your distribution's FFmpeg libraries (the",
            "  ffmpeg package); the log says which one band3 looks for if it's missing.",
        ]
    lines += [
        "- Bring your own Rock Band 3 (Xbox 360): an .iso or a Games on Demand copy,",
        "  played as it is, or a folder you've extracted it to. The launcher, which",
        "  opens on the first start, asks for it, then for the version to play:",
        "  Title Update 5, which it can download, or Rock Band 3 Deluxe, which you",
        "  download yourself. No game files are included.",
        "- This project isn't affiliated with MiloHax, who make Rock Band 3 Deluxe.",
        "  Please don't go to them for help with it here.",
        "",
        "Settings: the launcher, which "
        + ("holding Shift as band3 starts brings back" if windows
           else "starting band3 with --launcher brings back")
        + ", and Escape > Settings in game.",
        "settings-reference.md lists every setting, its default and what it does.",
        "",
        "If band3 crashes, the next start says so. The logs folder beside band3 has",
        "the log and the crash report (crash-*.txt"
        + (", and a crash-*.dmp beside it" if windows else "")
        + "): include them when you report the problem.",
        "",
        f"Source: {source_url()}/tree/{full_commit} (GPLv2, see LICENSE.md).",
        "licenses/ holds the licenses of the libraries band3 is built with.",
        "",
    ]
    return "\n".join(lines)


def android_readme(commit, full_commit, dirty):
    return "\n".join([
        f"slopband3 {commit}{' (with uncommitted changes)' if dirty else ''}: "
        "Rock Band 3, recompiled for Android.",
        "",
        "EXPERIMENTAL: it compiles, but nobody has reported playing it on a phone yet, so",
        "expect it not to start or to misbehave. Reports of what happens, with the log,",
        "are welcome.",
        "",
        "It needs a 64-bit ARM phone or tablet with Android 14 or newer.",
        "",
        "- Open slopband3.apk on the phone to install it. Android asks first whether to",
        "  allow apps from outside its store.",
        "- Start it once and close it, then connect the phone to a computer and copy your",
        "  own Rock Band 3 (Xbox 360) .iso, and Rock Band 3 Deluxe's zip or Title Update",
        "  5, into this folder on it. No game files are included.",
        "  Android/data/io.github.idio_sync.slopband3/files/band3",
        "- In a song, tap the notes where they reach the bottom of the highway. There's no",
        "  strumming.",
        "",
        "Your save is in that folder too, and uninstalling the app deletes it. A newer",
        "build installs over this one. If Android refuses because the signature doesn't",
        "match, copy the folder to a computer before you uninstall this one.",
        "",
        "This project isn't affiliated with MiloHax, who make Rock Band 3 Deluxe. Please",
        "don't go to them for help with it here.",
        "",
        f"More about it: {source_url()}/blob/{full_commit}/docs/android.md",
        f"Source: {source_url()}/tree/{full_commit} (GPLv2, see LICENSE.md).",
        "licenses/ holds the licenses of the libraries band3 is built with.",
        "",
    ])


def package_android(build_dir, zip_path, commit, full_commit, dirty):
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        # an .apk is a zip already
        z.write(os.path.join(build_dir, APK), "band3/slopband3.apk", zipfile.ZIP_STORED)
        z.write(os.path.join(REPO, "LICENSE.md"), "band3/LICENSE.md")
        for name, text in third_party_licenses(build_dir, ".rexglue-sdk-android").items():
            write_text(z, f"band3/licenses/{name}", text)
        write_text(z, "band3/README.txt", android_readme(commit, full_commit, dirty))
        packed = z.namelist()
    print(zip_path)
    for n in packed:
        print(f"  {n}")


def main(argv):
    p = argparse.ArgumentParser(description="Zip a build of band3 for someone else to play.")
    p.add_argument("--build-dir", default=DEFAULT_BUILD,
                   help=f"the build folder, relative to the repository (default {DEFAULT_BUILD})")
    p.add_argument("--allow-dirty", action="store_true",
                   help="package although tracked files have uncommitted changes")
    args = p.parse_args(argv)

    build_dir = os.path.join(REPO, args.build_dir)
    if not os.path.isdir(build_dir):
        sys.exit(f"no build folder {build_dir}")
    android = target_platform(build_dir)[0] == "Android"
    if android:
        if not os.path.isfile(os.path.join(build_dir, APK)):
            sys.exit(f"no {APK} in {build_dir}: build the band3_android target first")
        files, windows = [], False
    else:
        files, windows = binaries(build_dir)

    dirty = bool(git("status", "--porcelain", "--untracked-files=no"))
    if dirty and not args.allow_dirty:
        sys.exit("tracked files have uncommitted changes, so the build may not be HEAD's: "
                 "commit them, or pass --allow-dirty")
    # the checked-in reference is the Windows build's (its defaults are Windows')
    if windows:
        diff = settings_reference.stale(settings_reference.generate(build_dir))
        if diff and not args.allow_dirty:
            sys.exit(f"{diff}\ndocs/settings-reference.md isn't this build's: run "
                     "python tools/settings_reference.py and commit it, or pass --allow-dirty")
    # (Android's band3 can't reach Last.fm, key or not: cmake/web_client.cmake)
    if not android and has_lastfm_key(build_dir) is False:
        print("warning: this build has no Last.fm API key, so its Last.fm scrobbling won't "
              "work (docs/building.md#lastfm-api-key)", file=sys.stderr)
    commit = git("rev-parse", "--short", "HEAD")
    full_commit = git("rev-parse", "HEAD")
    name = f"slopband3-{commit}{'-dirty' if dirty else ''}-{os.path.basename(os.path.normpath(build_dir))}"

    os.makedirs(OUT, exist_ok=True)
    zip_path = os.path.join(OUT, name + ".zip")
    if android:
        symbols = os.path.join(build_dir, ANDROID_SYMBOLS)
        if not os.path.isfile(symbols):
            sys.exit(f"no {ANDROID_SYMBOLS} in {build_dir}: build the band3_android target again")
        package_android(build_dir, zip_path, commit, full_commit, dirty)
        shutil.copy2(symbols, os.path.join(OUT, name + ".so"))
        print(os.path.join(OUT, name + ".so"), "(keep: names the frames in this build's crash reports)")
        return 0
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        for f in files:
            info = zipfile.ZipInfo.from_file(os.path.join(build_dir, f), f"band3/{f}")
            info.compress_type = zipfile.ZIP_DEFLATED
            if f == "band3":
                info.external_attr = 0o755 << 16
            with open(os.path.join(build_dir, f), "rb") as src:
                z.writestr(info, src.read())
        z.write(settings_reference.REFERENCE, "band3/settings-reference.md")
        z.write(os.path.join(REPO, "LICENSE.md"), "band3/LICENSE.md")
        # Content Import Python package (shipped beside band3 so recipes match the build)
        ci_root = os.path.join(REPO, "tools", "content_import")
        for root, dirs, found in sorted(os.walk(ci_root)):
            dirs[:] = sorted(d for d in dirs if d not in ("__pycache__", "tests"))
            for fn in sorted(found):
                if fn.endswith((".pyc", ".pyo")):
                    continue
                full = os.path.join(root, fn)
                rel = os.path.relpath(full, ci_root).replace(os.sep, "/")
                z.write(full, f"band3/content_import/{rel}")
        for license_name, text in third_party_licenses(build_dir).items():
            write_text(z, f"band3/licenses/{license_name}", text)
        system, processor = target_platform(build_dir)
        write_text(z, "band3/README.txt", readme(commit, full_commit, windows, dirty,
                                                 any(f.startswith("libavcodec.so.") for f in files),
                                                 older_cpu_build(build_dir), system, processor))
        # last, so it lists every other entry
        listed = [n.removeprefix("band3/") for n in z.namelist()
                  if n.startswith("band3/") and not n.endswith("/")]
        write_text(z, "band3/files.txt", "".join(n + "\n" for n in listed))
        packed = z.namelist()

    print(zip_path)
    for n in packed:
        print(f"  {n}")
    map_file = os.path.join(build_dir, "band3.map")
    if os.path.isfile(map_file):
        shutil.copy2(map_file, os.path.join(OUT, name + ".map"))
        print(os.path.join(OUT, name + ".map"), "(keep: resolves this build's crash traces)")
    pdb_file = os.path.join(build_dir, "band3.pdb")
    if os.path.isfile(pdb_file):
        shutil.copy2(pdb_file, os.path.join(OUT, name + ".pdb"))
        print(os.path.join(OUT, name + ".pdb"), "(keep: names the frames in this build's minidumps)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

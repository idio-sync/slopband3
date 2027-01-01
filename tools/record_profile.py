"""record_profile: plays band3 to record the profile its builds are optimized for.

  cmake --preset win-amd64-release -B out/build/record -DBAND3_PROFILE=record   (and out/configure.cmd's flags)
  ninja -C out/build/record band3
  python tools/record_profile.py out/build/record/band3.exe

Runs the test harness's scripts (tests/game) on a band3 built with BAND3_PROFILE=record, a few
games at a time and the 15-minute soak alone, about 25 minutes in all. Each run leaves a raw
profile in out/profile; they're merged into profiles/band3.proftext, which every build then
optimizes for (cmake/profile.cmake). Only functions that ran are kept: the rest are compiled as
without a profile, not made small as code known never to run would be.

Record again when much of the recompiled code has changed (a new SDK, new codegen options) or
band3's drawing has: changed functions just lose their part of the profile, so it's never
urgent. Leave the computer alone meanwhile, as a slow game misses the scripts' button presses.

  --only <name>,...   record just these runs again; the others' raw profiles are kept
  --jobs <n>          games at a time (4)
  --profdata <path>   llvm-profdata of the compiler band3 was built with, if not on the PATH or
                      in C:/Program Files/LLVM/bin
  --merge             no games: only merge what out/profile has

Windows only, as the harness's window commands are.
"""
import argparse
import concurrent.futures
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(REPO, "out", "profile")
PROFILE = os.path.join(REPO, "profiles", "band3.proftext")

HUB = "press down; sleep 500ms; press green until screen=main_hub_screen timeout=20s"
SEED = ["--test_random_seed=21", "--async_shader_compilation=false"]
EMULATED = ["--renderer=emulated", "--native_view_record_targets=true"] + SEED
MIC = ["--usb_mics=true", "--usb_mic_test_tone=220"]
OFFSCREEN = "window offscreen"
# name: (band3's arguments, steps: a script of tests/game or harness commands)
RUNS = {
    "song": (EMULATED, [OFFSCREEN, "boot", "render_song"]),
    "four_players": (EMULATED + MIC, [OFFSCREEN, "boot", "render_multiplayer4"]),
    "two_players": ([], ["boot", HUB, "multiplayer"]),
    "duel": ([], ["boot", HUB, "head_to_head_duel"]),
    "drop_in": ([], ["boot", HUB, "duplicate_parts_dropin"]),
    "guest": (["--unlock_clothing=false"], ["boot", "customize_guest"]),
    "harmony": (MIC, ["boot", "harmony_fallback"]),
    "mix": (["--autoplay=true"], ["boot", "song_mix"]),
    "keys": (["--midi_keys=true", "--midi_keys_test_device=true"], ["boot", "midi_keys"]),
    "names": ([], ["boot", OFFSCREEN, "name_entry"]),
    "art": (["--renderer=native"] + SEED, ["render_screens_boot", "art_library"]),
    "sections": (["--test_random_seed=21", "--favorite_characters=prefab_male01;prefab_isaac"],
                 ["boot", "character_sections"]),
    "soak": (["--renderer=native", "--frame_cap=60", "--video_mode_refresh_rate=60"] + SEED,
             [OFFSCREEN, "boot", "soak_native_only_setup", "soak_native_only"]),
}
# The emulated renderer's game thread spins while it waits for the GPU, billions of times: these
# count for less, so that the spin doesn't pass for the hottest code there is
SPINS = ("song", "four_players")
WEIGHT = 20


def raw(name):
    return os.path.join(OUT, name + ".profraw")


def play(exe, name, port):
    flags, steps = RUNS[name]
    folder = os.path.join(OUT, name)
    no_songs = os.path.join(OUT, "no_songs")
    os.makedirs(folder, exist_ok=True)
    os.makedirs(no_songs, exist_ok=True)
    partial = os.path.join(OUT, name + ".partial")
    # the script's players only: this computer's own controllers would join as others (SDL leaves out
    # every pad but this one, which there isn't)
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1", LLVM_PROFILE_FILE=partial,
               SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT="0xffff/0xffff")
    started = time.time()
    with open(os.path.join(folder, "ctl.txt"), "w", encoding="utf-8") as log:
        def ctl(*args, timeout=1800):
            p = subprocess.run([sys.executable, os.path.join(REPO, "tools", "band3ctl.py"), "--port",
                                str(port), *args], cwd=REPO, env=env, capture_output=True, text=True,
                               timeout=timeout)
            log.write(f"### {args} -> {p.returncode}\n{p.stdout}{p.stderr}\n")
            return p

        p = ctl("launch", "--exe", exe, "--user-data", os.path.join(folder, "user"), "--fresh",
                "--timeout", "400", "--", "--content_folders=" + no_songs, "--discord_enabled=false",
                "--log_file=" + os.path.join(folder, "band3.log"), *flags)
        if p.returncode:
            return name, "didn't start", 0
        pid = str(json.loads(p.stdout.strip().splitlines()[-1])["pid"])
        failed = ""
        for step in steps:
            if step == OFFSCREEN:
                p = ctl("window", "offscreen", "--pid", pid)
            elif " " in step:
                p = ctl(step)
            else:
                p = ctl("run", f"tests/game/{step}.b3t")
            if p.returncode:
                failed = f"stopped in {step}"
                break
        ctl("quit", timeout=60)
        for _ in range(120):  # the profile is written as it quits
            listed = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/NH"], capture_output=True, text=True)
            if pid not in listed.stdout:
                break
            time.sleep(1)
    if not failed and not (os.path.exists(partial) and os.path.getsize(partial)):
        failed = "no profile written: is this band3 built with BAND3_PROFILE=record?"
    if not failed:
        os.replace(partial, raw(name))
    return name, failed, time.time() - started


def play_twice(exe, name, port):
    """A recording band3 is slow, and may miss a press its script gives a fixed time."""
    result = play(exe, name, port)
    if result[1].startswith("stopped"):
        print(f"{name:13s} {result[2]:5.0f} s  {result[1]}; once more", flush=True)
        result = play(exe, name, port)
    return result


def unnamed_hash(clang, probe, source):
    """What clang names the unnamed namespaces of the source at this path by (cmake/profile_names.cmake)"""
    p = subprocess.run([clang, "-S", "-o", "-", "-Xclang", "-remap-file", "-Xclang", f"{source};{probe}", source],
                       capture_output=True, text=True)
    found = re.search(r"\?A0x([0-9A-F]+)@", p.stdout)
    return found and found[1]


def name_sources(text, clang):
    """The profile's text with each unnamed namespace's source, src/x.cpp, for the hash of its path in this
    folder, and the hashes no source has: a build in any folder puts its own back"""
    # as CMake has it, whatever case the drive was typed in
    repo = REPO[0].upper() + REPO[1:].replace("\\", "/")
    # those of the files whose functions have such names: x.cpp;?F@?A0x31C4428B@@...
    files = {f for line in text.split("\n") if "?A0x" in line for f in re.findall(r"([\w.-]+\.\w+);", line)}
    sources = []
    for folder, _, names in os.walk(os.path.join(REPO, "src")):
        sources += [os.path.relpath(os.path.join(folder, n), REPO).replace("\\", "/") for n in names if n in files]
    with tempfile.TemporaryDirectory() as folder:
        probe = os.path.join(folder, "unnamed.cpp").replace("\\", "/")
        with open(probe, "w", encoding="utf-8") as f:
            f.write("namespace { __declspec(noinline) void F() { __debugbreak(); } }\nvoid G() { F(); }\n")
        with concurrent.futures.ThreadPoolExecutor(8) as pool:
            hashes = pool.map(lambda s: unnamed_hash(clang, probe, f"{repo}/{s}"), sources)
            by_hash = {h: s for h, s in zip(hashes, sources) if h}
    unknown = set(re.findall(r"\?A0x([0-9A-F]+)@", text)) - set(by_hash)
    text = re.sub(r"\?A0x([0-9A-F]+)@",
                  lambda m: f"?A0x{{{by_hash[m[1]]}}}@" if m[1] in by_hash else m[0], text)
    return text, sorted(unknown)


def merge(profdata):
    missing = [n for n in RUNS if not os.path.exists(raw(n))]
    if missing:
        print("not merged, as these runs have no profile: " + ", ".join(missing))
        return 1
    inputs = [f"-weighted-input={1 if n in SPINS else WEIGHT},{raw(n)}" for n in RUNS]
    os.makedirs(os.path.dirname(PROFILE), exist_ok=True)
    subprocess.run([profdata, "merge", "-text", "-sparse", "-o", PROFILE, *inputs], check=True)
    # LF, as Git keeps it: the name of what's compiled with it follows its bytes (cmake/profile.cmake)
    with open(PROFILE, "rb") as f:
        text = f.read().decode("utf-8").replace("\r\n", "\n")
    text, unknown = name_sources(text, os.path.join(os.path.dirname(profdata), "clang++"))
    with open(PROFILE, "wb") as f:
        f.write(text.encode("utf-8"))
    if unknown:
        print(f"no source of band3's in this folder for {', '.join(unknown)}: was the band3 that recorded built "
              "in another? Its functions in unnamed namespaces won't be optimized for the profile")
    # committed: no folder of this computer in it (cmake/profile.cmake's band3_profile_names)
    for folder in (REPO, os.path.expanduser("~")):
        if folder.replace("\\", "/").lower() in text.replace("\\", "/").lower():
            print(f"{PROFILE} names {folder}: don't commit it")
            return 1
    print(f"wrote {PROFILE}, {os.path.getsize(PROFILE) / 1e6:.1f} MB")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("exe", nargs="?")
    parser.add_argument("--only", default="")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--port", type=int, default=21600)
    parser.add_argument("--profdata", default=shutil.which("llvm-profdata") or "C:/Program Files/LLVM/bin/llvm-profdata.exe")
    parser.add_argument("--merge", action="store_true")
    args = parser.parse_args()
    if not args.merge:
        if not args.exe:
            parser.error("which band3? out/build/record/band3.exe, say")
        names = args.only.split(",") if args.only else list(RUNS)
        unknown = [n for n in names if n not in RUNS]
        if unknown:
            parser.error("no run called " + ", ".join(unknown) + "; there are " + ", ".join(RUNS))
        os.makedirs(OUT, exist_ok=True)
        exe, failures = os.path.abspath(args.exe), 0
        # the soak by itself: with others running it's too slow for its presses
        for batch, jobs in (([n for n in names if n != "soak"], args.jobs), ([n for n in names if n == "soak"], 1)):
            with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
                games = [pool.submit(play_twice, exe, n, args.port + list(RUNS).index(n)) for n in batch]
                for game in concurrent.futures.as_completed(games):
                    name, failed, seconds = game.result()
                    failures += bool(failed)
                    print(f"{name:13s} {seconds:5.0f} s  {failed or 'recorded'}", flush=True)
        if failures:
            print(f"{failures} runs failed (their logs are in {OUT}): record them again with --only")
            return 1
    return merge(args.profdata)


if __name__ == "__main__":
    sys.exit(main())

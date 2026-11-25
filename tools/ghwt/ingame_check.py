"""Play converted Guitar Hero characters in a private band3 profile and save native captures.

usage: python -I ingame_check.py <port> <profile dir> <game folder> <prefab> [<prefab> ...]
                                 [--launch] [--venue small_club_15] [--prefix ghchk_] [--frames 690]
                                 [--base-profile <user data to copy the save from>]

With --launch: makes <profile dir> (the save and profiles.toml copied from --base-profile, the
drop-in <game folder> copied to <profile dir>/game), starts main's band3 through band3ctl
(minimized, muted, on <port>, DLC folders empty), and stops that PID at the end. Then per
prefab: every other custom character hidden, the prefab made the only favourite, picked from
the top of the Characters list, a Quickplay song on guitar with autoplay in --venue, a
screenshot of the picker and a `capture` (native view capture for tools/ghvenue) after
--frames frames. Shots land in main's out/build/win-amd64-release/screenshots and are copied to
<profile dir>/shots. The flow is tools/bl/venue_roster_check.py's.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
parts = REPO.parts
MAIN = Path(*parts[:parts.index(".claude")]) if ".claude" in parts else REPO
sys.path.insert(0, str(MAIN / "tools"))
from band3ctl import Connection  # noqa: E402

EXE = MAIN / "out" / "build" / "win-amd64-release" / "band3.exe"
SHOTS = EXE.parent / "screenshots"
BASE_PROFILE = MAIN / "out" / "ghwt_test_user_data"


NAV = {}   # --instrument drums: the kit has no fret buttons; green/red are its nav a/b


def run(conn, command):
    w = command.split(" ")
    if NAV and w[0] in ("press", "hold") and len(w) > 1 and w[1] in NAV:
        w[1] = NAV[w[1]]
        command = " ".join(w)
    r = conn.command(command)
    print(command[:90], "" if r.get("ok") else r, flush=True)
    if not r.get("ok"):
        raise RuntimeError(f"{command}: {r.get('error')}")
    return r


def keep(name, shots):
    """Move this run's shot and capture out of the shared screenshots folder into <profile>/shots;
    the renderer's debug variants (<name>.gpu.<kind>.png) are deleted (on 2026-11-25 copies
    left behind there filled the disk: 28 GB)."""
    shots.mkdir(exist_ok=True)
    for s in SHOTS.glob(name + ".*"):
        if s.name in (name + ".png", name + ".cap", name + ".gpu.png"):
            shutil.move(str(s), str(shots / s.name))
        elif s.name.startswith(name + ".gpu."):
            s.unlink()


def loaded_count(log_path, prefab):
    """How many times band3.log says the prefab was posed in a song so far."""
    try:
        with open(log_path, encoding="utf-8", errors="replace") as f:
            return f.read().count(f"Custom character: {prefab} posed on its own bone lengths")
    except OSError:
        return 0


def play(conn, data, prefab, venue, prefix, frames, shots, log_path=None):
    before = loaded_count(log_path, prefab) if log_path else 0
    hidden = [c["name"] for c in data["characters"] if c["source"] != "stock" and c["name"] != prefab]
    run(conn, "set hidden_characters " + ";".join(hidden))
    run(conn, "set favorite_characters " + prefab)
    for seq in ("sleep 700ms", "press start", "sleep 900ms", "press down", "sleep 250ms",
                "press down", "sleep 250ms", "press green", "sleep 1100ms", "hold down",
                "sleep 5800ms", "release all", "sleep 400ms"):
        run(conn, seq)
    run(conn, f"screenshot {prefix}{prefab}_picker")
    keep(f"{prefix}{prefab}_picker", shots)
    run(conn, "press green")
    run(conn, "sleep 1300ms")
    run(conn, "set forced_venue " + venue)
    # a fresh save plays the career's van cutscene after the first pick: skip it
    for _ in range(60):
        screen = conn.command("state").get("state", {}).get("screen", "")
        if screen == "main_hub_screen":
            break
        if screen.startswith("campaign_"):
            run(conn, "press start")
        run(conn, "sleep 1000ms")
    run(conn, "sleep 1500ms")
    for _ in range(10):
        if conn.command("mouse target 0").get("ok"):
            break
        run(conn, "sleep 350ms")
    else:
        print(conn.command("state"), flush=True)
        run(conn, f"screenshot {prefix}{prefab}_stuck")
        keep(f"{prefix}{prefab}_stuck", shots)
        raise RuntimeError("hub buttons not available after the picker")
    for seq in ("mouse click", "sleep 1000ms", "press green", "sleep 750ms",
                "press green until screen=song_select_screen timeout=22s",
                "sleep 600ms", "press down", "press down", "sleep 400ms",
                "press green until screen=part_difficulty_screen timeout=22s", "sleep 950ms",
                "press up", "sleep 180ms", "press up", "sleep 180ms", "press up", "sleep 220ms",
                "press green", "sleep 650ms", "press green", "wait in_game timeout=80s",
                "wait screen=game_screen timeout=35s", f"wait frames={frames} timeout=110s"):
        run(conn, seq)
    if log_path and loaded_count(log_path, prefab) <= before:
        # the pick landed on another character (2026-11-25: the profile's recent character sat
        # last in the list, where the pick goes): the song is on, but not with this prefab
        run(conn, f"screenshot {prefix}{prefab}_wrongpick")
        keep(f"{prefix}{prefab}_wrongpick", shots)
        raise RuntimeError(f"{prefab} isn't in the song (band3.log has no 'posed' line for it)")
    for i in range(3):
        name = f"{prefix}{prefab}_{i}"
        run(conn, "screenshot " + name)
        if i == 1:
            # one native capture (~150 MB) per character: the middle one, which the close-up
            # check (tools/ghvenue/venue_closeups.py) reads
            run(conn, "capture " + name)
        keep(name, shots)
        run(conn, "wait frames=240 timeout=30s")
    leave_song(conn)


def screen_of(conn):
    return conn.command("state").get("state", {}).get("screen", "")


def leave_song(conn):
    """Back to the main hub: through the pause menu, or, if the song already ended, through the
    results screen (autoplay blocks the presses there, so it goes off for the press)."""
    if screen_of(conn) == "game_screen":
        for seq in ("press start", "sleep 950ms", "press down", "press down", "press down", "press down",
                    "press green", "sleep 1400ms"):
            run(conn, seq)
    for _ in range(30):
        s = screen_of(conn)
        if s in ("song_select_screen", "main_hub_screen"):
            break
        if s == "coop_endgame_screen":
            run(conn, "set autoplay false")
        conn.command("press " + NAV.get("green", "green"))
        run(conn, "sleep 1200ms")
    run(conn, "set autoplay true")
    run(conn, "sleep 750ms")
    if screen_of(conn) != "main_hub_screen":
        run(conn, "press red until screen=main_hub_screen timeout=12s")
    run(conn, "sleep 800ms")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port", type=int)
    ap.add_argument("profile")
    ap.add_argument("game")
    ap.add_argument("prefabs", nargs="+")
    ap.add_argument("--launch", action="store_true")
    ap.add_argument("--venue", default="small_club_15")
    ap.add_argument("--prefix", default="ghchk_")
    ap.add_argument("--frames", type=int, default=690)
    ap.add_argument("--base-profile", default=str(BASE_PROFILE))
    ap.add_argument("--instrument", help="the harness's virtual instrument for the run (e.g. drums; default guitar)")
    a = ap.parse_args()
    profile = Path(a.profile).resolve()
    shots = profile / "shots"
    ctl = [sys.executable, "-B", str(MAIN / "tools" / "band3ctl.py"), "--port", str(a.port)]
    pid = None
    if a.launch:
        profile.mkdir(parents=True, exist_ok=True)
        base = Path(a.base_profile)
        for name in ("B13EBABEBABEBABE", "profiles.toml"):
            src = base / name
            if src.is_dir():
                shutil.copytree(src, profile / name, dirs_exist_ok=True)
            else:
                shutil.copy2(src, profile / name)
        # the last run's pick would be listed (and can't be hidden) as a recent character
        (profile / "band3_recent_characters.json").unlink(missing_ok=True)
        if (profile / "game").exists():
            shutil.rmtree(profile / "game")
        shutil.copytree(a.game, profile / "game")
        empty = profile / "empty_dlc"
        empty.mkdir(exist_ok=True)
        # hide every other custom character from boot on: the game draws player 1's and the
        # backup band's characters at boot (always the same with the fixed seed), and player 1's
        # is listed whether hidden or not, last, where the pick lands (2026-11-25: [BH] Axel
        # played in place of most GH5 characters). The names come from the list a previous boot
        # of this profile (or the base profile) wrote.
        boot_hidden = []
        for listing in (profile / "band3_characters.json", base / "band3_characters.json"):
            if listing.is_file():
                chars = json.loads(listing.read_text(encoding="utf-8"))["characters"]
                # the prefabs under test too: drawn into the backup band at boot (1 in 5 runs
                # with only the 20 stock characters beside it), one is already on stage before
                # the pick; play() shows each again just before picking it
                boot_hidden = [c["name"] for c in chars if c["source"] != "stock"]
                break
        extra_args = [f"--hidden_characters={';'.join(boot_hidden)}"] if boot_hidden else []
        out = subprocess.check_output([*ctl, "launch", "--exe", str(EXE), "--cwd", str(MAIN),
                                       "--user-data", str(profile), "--",
                                       "--test_random_seed=21", "--renderer=native", "--events_enabled=false",
                                       "--stagekit_usb=false", "--discord_enabled=false",
                                       f"--content_folders={empty}", f"--log_file={profile / 'band3.log'}",
                                       *extra_args],
                                      text=True)
        print(out, flush=True)
        pid = str(json.loads(out.splitlines()[-1])["pid"])
    conn = Connection(a.port, timeout=150)
    try:
        if pid:
            run(conn, "wait screen=splash_screen timeout=60s")
            if a.instrument:
                # a type change empties the slot, so the game reads the new type
                run(conn, "instrument " + a.instrument)
                run(conn, "sleep 1500ms")
                if a.instrument == "drums":
                    NAV.update({"green": "a", "red": "b"})
            run(conn, "press start until screen=main_hub_screen timeout=60s")
            run(conn, "sleep 2s")
            subprocess.run([*ctl, "window", "offscreen", "--pid", pid], check=True)
            for seq in ("press green", "sleep 1s", "press green", "sleep 2s"):
                run(conn, seq)
        data = json.loads((profile / "band3_characters.json").read_text(encoding="utf-8"))
        run(conn, "set autoplay true")
        failed = []
        for prefab in a.prefabs:
            try:
                play(conn, data, prefab, a.venue, a.prefix, a.frames, shots, profile / "band3.log")
            except RuntimeError as e:
                # one character failing doesn't stop the rest: note it, get back to the hub
                print(f"FAILED {prefab}: {e}", flush=True)
                failed.append(prefab)
                try:
                    leave_song(conn)
                except RuntimeError as e2:
                    print(f"can't get back to the hub: {e2}", flush=True)
                    break
        print("failed:", failed or "none", flush=True)
    finally:
        conn.close()
        if pid:
            stop_pid(pid)


def stop_pid(pid):
    """Stop our own game by PID and wait until it's gone (a single taskkill sometimes left it
    running, holding the port, and the next launch failed)."""
    import time
    for _ in range(20):
        subprocess.run(["taskkill", "/PID", pid, "/F"], capture_output=True)
        time.sleep(1)
        out = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/NH"], capture_output=True, text=True).stdout
        if pid not in out:
            return
    print(f"band3 PID {pid} still running after 20 tries", flush=True)


if __name__ == "__main__":
    main()

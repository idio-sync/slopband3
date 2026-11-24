"""Play the revised imports in a private Band3 profile and save native captures."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys

from venue_lab import Connection, REPO, SHOTS, WORK, run


def play(conn, data, character, venue, quit_after=False, prefix="blqa_", frames=690):
    prefab = "prefab_bl_" + character
    hidden = [row["name"] for row in data["characters"]
              if row["source"] != "stock" and row["name"] != prefab]
    run(conn, "set hidden_characters " + ";".join(hidden))
    run(conn, "set favorite_characters " + prefab)
    for seq in ("sleep 700ms", "press start", "sleep 900ms", "press down", "sleep 250ms",
                "press down", "sleep 250ms", "press green", "sleep 1100ms", "hold down",
                "sleep 5800ms", "release all", "sleep 400ms"):
        run(conn, seq)
    run(conn, "screenshot " + prefix + character + "_picker")
    run(conn, "press green")
    run(conn, "sleep 1300ms")
    run(conn, "set forced_venue " + venue)
    for _ in range(10):
        if conn.command("mouse target 0").get("ok"):
            break
        run(conn, "sleep 350ms")
    else:
        raise RuntimeError("Hub buttons not available after picker")
    for seq in ("mouse click", "sleep 1000ms", "press green", "sleep 750ms",
                "press green until screen=song_select_screen timeout=22s",
                "sleep 600ms", "press down", "press down", "sleep 400ms",
                "press green until screen=part_difficulty_screen timeout=22s", "sleep 950ms",
                "press up", "sleep 180ms", "press up", "sleep 180ms", "press up", "sleep 220ms",
                "press green", "sleep 650ms", "press green", "wait in_game timeout=80s",
                "wait screen=game_screen timeout=35s", f"wait frames={frames} timeout=110s"):
        run(conn, seq)
    run(conn, "capture " + prefix + character)
    if quit_after:
        run(conn, "quit")
        return
    for seq in ("press start", "sleep 950ms", "press down", "press down", "press down", "press down",
                "press green", "sleep 1400ms", "press green until screen=song_select_screen timeout=25s",
                "sleep 750ms",
                "press red until screen=main_hub_screen timeout=12s", "sleep 800ms"):
        run(conn, seq)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", type=int)
    parser.add_argument("profile")
    parser.add_argument("characters", nargs="+")
    parser.add_argument("--launch", action="store_true")
    parser.add_argument("--quit-after", action="store_true")
    parser.add_argument("--venue", default="arena_01")
    parser.add_argument("--prefix", default="blqa_")
    parser.add_argument("--frames", default=690, type=int)
    args = parser.parse_args()
    profile = WORK / args.profile
    ctl = [sys.executable, "-B", str(REPO / "tools/band3ctl.py"), "--port", str(args.port)]
    pid = None
    if args.launch:
        profile.mkdir(exist_ok=True)
        for name in ("B13EBABEBABEBABE", "profiles.toml"):
            source = WORK / "venue_roster" / name
            if source.is_dir():
                shutil.copytree(source, profile / name, dirs_exist_ok=True)
            else:
                shutil.copy2(source, profile / name)
        shutil.copytree(WORK / "roster/dropin/game", profile / "game", dirs_exist_ok=True)
        args_log = WORK / "roster" / (args.profile + ".log")
        started = subprocess.check_output([*ctl, "launch", "--exe", str(REPO / "out/build/win-amd64-release/band3.exe"),
                                           "--cwd", str(REPO), "--user-data", str(profile), "--",
                                           "--test_random_seed=21", "--renderer=native", "--events_enabled=false",
                                           "--stagekit_usb=false", "--discord_enabled=false",
                                           f"--content_folders={WORK / 'empty_dlc'}", f"--log_file={args_log}"],
                                          text=True)
        print(started, flush=True)
        pid = str(json.loads(started.splitlines()[-1])["pid"])
    conn = Connection(args.port, timeout=150)
    try:
        if pid:
            run(conn, "wait screen=splash_screen timeout=60s")
            run(conn, "press start until screen=main_hub_screen timeout=60s")
            run(conn, "sleep 2s")
            subprocess.run([*ctl, "window", "offscreen", "--pid", pid], check=True)
            for seq in ("press green", "sleep 1s", "press green", "sleep 2s"):
                run(conn, seq)
        data = json.loads((profile / "band3_characters.json").read_text(encoding="utf-8"))
        run(conn, "set autoplay true")
        for character in args.characters:
            play(conn, data, character, args.venue, args.quit_after, args.prefix, args.frames)
    finally:
        conn.close()


if __name__ == "__main__":
    main()

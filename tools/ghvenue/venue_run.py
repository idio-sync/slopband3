"""Drive a venue capture run for the Guitar Hero characters (band3's test harness).

    python -I tools/ghvenue/venue_run.py boot  [--port 21239] [--user-data DIR] [--hide FILE]
    python -I tools/ghvenue/venue_run.py song  NAME [--port 21239] [--venue small_club_15]
                                               [--caps 8] [--every 600] [--start 600]
                                               [--burst 1] [--burst-gap 4] [--stats]
                                               [--shot capture|screenshot] [--ok green|a]
                                               [--part-presses up,up,up]
    python -I tools/ghvenue/venue_run.py quit
    (all: [--exe band3.exe] [--cwd checkout]: a worktree without a build passes the main
    checkout's exe; band3ctl's window commands get the launched pid)

boot: launches band3 (minimized and muted, --test_random_seed=21), boots to the main hub, puts
the window off every monitor (menus and captures need it painting) and sets
hidden_characters from FILE (names separated by ';', e.g. every character but the few to
put on stage; the game's own 19 can't be hidden). The players' characters are then picked
by hand in the overshell (pN press start, Characters), checked with screenshots.

song: autoplay, the forced venue, Play Now > Quickplay > 20th Century Boy, each player's
highlighted part and difficulty (check the part screen's screenshot, NAME_part.png), then
`capture NAME_NN` at --start + n x --every game frames after the song starts. Captures land
in screenshots/ beside the exe (game assets: don't copy or commit them); the extra GPU
variants are deleted.

quit: through the harness.
"""
import argparse
import glob
import importlib.util
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
spec = importlib.util.spec_from_file_location("band3ctl", os.path.join(ROOT, "tools", "band3ctl.py"))
b3 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(b3)
EXE = os.path.join(ROOT, "out", "build", "win-amd64-release", "band3.exe")
SHOTS = os.path.join(os.path.dirname(EXE), "screenshots")   # set from --exe in main()


def cmd(conn, line, show=True):
    r = conn.command(line)
    if show:
        print(line[:80], "->", json.dumps(r)[:200], flush=True)
    if not r.get("ok", False):
        raise SystemExit(f"failed: {line[:80]}: {r.get('error')}")
    return r


def boot(a):
    out = subprocess.run([sys.executable, "-I", os.path.join(ROOT, "tools", "band3ctl.py"), "--port", str(a.port),
                          "launch", "--exe", a.exe, "--cwd", a.cwd, "--user-data", a.user_data, "--",
                          "--test_random_seed=21"], check=True, capture_output=True, text=True).stdout
    print(out.strip())
    # the pid: band3ctl's window commands find only a game run from this checkout's out/build
    pid = json.loads(out.strip().splitlines()[-1])["pid"]
    c = b3.Connection(a.port, timeout=700)
    cmd(c, "wait screen=splash_screen timeout=180s")
    cmd(c, "press start until screen=main_hub_screen timeout=90s")
    c.close()
    subprocess.run([sys.executable, "-I", os.path.join(ROOT, "tools", "band3ctl.py"), "--port", str(a.port),
                    "window", "offscreen", "--pid", str(pid)], check=True)
    c = b3.Connection(a.port, timeout=700)
    if a.hide:
        with open(a.hide, encoding="utf-8") as f:
            names = f.read().strip()
        cmd(c, "set hidden_characters " + names, show=False)
        print(f"hidden_characters: {names.count(';') + 1} names")
    cmd(c, "sleep 2s")
    cmd(c, "screenshot vrun_hub")
    c.close()


def song(a):
    c = b3.Connection(a.port, timeout=700)
    cmd(c, "set autoplay true")
    cmd(c, f"set forced_venue {a.venue}")
    # Play Now: the hub's first button, whatever the cursor remembers (its targets can take a few
    # seconds to be drawn after a boot)
    for _ in range(15):
        if c.command("mouse target 0").get("ok"):
            break
        cmd(c, "sleep 1s", show=False)
    else:
        raise SystemExit("failed: mouse target 0: the hub's buttons never showed")
    cmd(c, "mouse click")
    cmd(c, "sleep 1500ms")
    cmd(c, f"press {a.ok}")
    cmd(c, "sleep 1500ms")
    cmd(c, f"press {a.ok} until screen=song_select_screen timeout=30s")
    cmd(c, "sleep 1s")
    cmd(c, "press down")
    cmd(c, "press down")
    cmd(c, "sleep 500ms")
    cmd(c, f"press {a.ok} until screen=part_difficulty_screen timeout=30s")
    cmd(c, "sleep 1500ms")
    cmd(c, f"screenshot {a.name}_part")
    for key in a.part_presses:
        # e.g. up x3 from a remembered SOLO to GUITAR (player 1's part list)
        cmd(c, f"press {key}")
        cmd(c, "sleep 400ms")
    if a.part_presses:
        cmd(c, f"screenshot {a.name}_part2")
    for p, ok in a.players:
        pre = "" if p == 1 else f"p{p} "
        cmd(c, f"{pre}press {ok}")
        cmd(c, "sleep 700ms")
        cmd(c, f"{pre}press {ok}")
        cmd(c, "sleep 900ms")
    cmd(c, "wait in_game timeout=90s")
    st = cmd(c, "state", show=False)["state"]
    print("venue", st.get("venue"), "frame", st.get("frame"), "band", st.get("band"))
    cmd(c, f"wait frames={a.start} timeout=120s")
    if a.stats:
        cmd(c, "present_stats reset", show=False)
    for n in range(1, a.caps + 1):
        if n > 1:
            cmd(c, f"wait frames={a.every} timeout=120s")
        for k in range(a.burst):
            # a burst: --burst captures --burst-gap frames apart (motion, e.g. hair swinging)
            if k:
                cmd(c, f"wait frames={a.burst_gap} timeout=60s")
            cap = f"{a.name}_{n:02d}" + (f"_{k}" if a.burst > 1 else "")
            cmd(c, f"{a.shot} {cap}")
            for f in glob.glob(os.path.join(SHOTS, f"{cap}.gpu.*.png")) + glob.glob(os.path.join(SHOTS, f"{cap}.gpu.png")):
                os.remove(f)
    if a.stats:
        # the window's pacing and the native view's frame times since the first capture point
        # (captures included), for A/B frame cost
        out = {"present": cmd(c, "present_stats", show=False), "native_view": cmd(c, "native_view stats", show=False)}
        with open(os.path.join(SHOTS, f"{a.name}.stats.json"), "w", encoding="utf-8") as f:
            json.dump(out, f, indent=1)
        print("stats:", os.path.join(SHOTS, f"{a.name}.stats.json"))
    c.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=("boot", "song", "quit"))
    ap.add_argument("name", nargs="?")
    ap.add_argument("--port", type=int, default=21239)
    ap.add_argument("--user-data", default=os.path.join(ROOT, "out", "venue_user_data"))
    ap.add_argument("--hide")
    ap.add_argument("--venue", default="small_club_15")
    ap.add_argument("--caps", type=int, default=8)
    ap.add_argument("--every", type=int, default=600)
    ap.add_argument("--start", type=int, default=600)
    ap.add_argument("--burst", type=int, default=1, help="captures at each point (NAME_NN_k)")
    ap.add_argument("--burst-gap", type=int, default=4, help="game frames between a burst's captures")
    ap.add_argument("--stats", action="store_true",
                    help="write screenshots/NAME.stats.json: present_stats and native_view stats over the captures")
    ap.add_argument("--players", default="1:green,2:green,3:a",
                    help="each player's confirm button on the part screen")
    ap.add_argument("--ok", default="green",
                    help="player 1's confirm button in the menus (green; a for a drum kit, which has no green)")
    ap.add_argument("--part-presses", default="",
                    help="player 1's presses on the part screen before the confirms, comma separated "
                         "(e.g. up,up,up from a remembered vocals part to guitar); NAME_part2.png after")
    ap.add_argument("--shot", choices=("capture", "screenshot"), default="capture",
                    help="capture (default: the .cap native view captures venue_closeups.py replays, and a "
                         "PNG) or screenshot (the PNG only: a look at the game's own shots, much smaller)")
    ap.add_argument("--exe", default=EXE,
                    help="the band3 to launch (default this checkout's build; a worktree without one passes "
                         "the main checkout's); captures land in screenshots/ beside it")
    ap.add_argument("--cwd", help="where band3 runs from (its band3_config.ini and assets/): default the "
                                  "checkout the exe was built in (two levels above out/build/<preset>)")
    a = ap.parse_args()
    global SHOTS
    a.exe = os.path.abspath(a.exe)
    SHOTS = os.path.join(os.path.dirname(a.exe), "screenshots")
    a.cwd = a.cwd or os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(a.exe))))
    a.players = [(int(x.split(":")[0]), x.split(":")[1]) for x in a.players.split(",")]
    a.part_presses = [k for k in a.part_presses.split(",") if k]
    if a.what == "boot":
        boot(a)
    elif a.what == "song":
        song(a)
    else:
        c = b3.Connection(a.port, timeout=60)
        cmd(c, "quit")


if __name__ == "__main__":
    main()

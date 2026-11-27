"""Play a song in each grafted venue and screenshot it (band3 test harness).

usage: venue_tour.py <venue list file> <out dir> [--port N] [--per-launch N]
Each launch: minimized + muted band3 on its own port with out/rb12_probe/user_data
(reset to just game/), boot.b3t, then per venue: set forced_venue, play 20th
Century Boy on autoplay, three native screenshots, back to the Music Library.
A venue whose run fails is recorded and the game relaunched for the next one.
Results go to <out dir>/tour.tsv; screenshots stay in the exe's screenshots folder.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
CTL = os.path.join(REPO, "tools", "band3ctl.py")
UD = os.path.join(REPO, "out", "rb12_probe", "user_data")
EXTRA = []

TO_SONG_SELECT = """wait screen=hint_rb3_welcome_screen timeout=30s
sleep 1s
press green until screen=manage_band_screen timeout=30s
sleep 1s
press red until screen=main_hub_screen timeout=30s
sleep 1s
set autoplay true
press green
sleep 1s
press green
sleep 1s
press green until screen=song_select_screen timeout=30s
sleep 1s
press down
press down
sleep 500ms
"""

ONE_VENUE = """set forced_venue {venue}
press green until screen=part_difficulty_screen timeout=30s
sleep 1500ms
press green
sleep 500ms
press green
wait in_game timeout=90s
sleep 18s
screenshot native tour-{venue}-a
sleep 8s
screenshot native tour-{venue}-b
sleep 8s
screenshot native tour-{venue}-c
sleep 8s
screenshot native tour-{venue}-d
state
press start
wait paused timeout=10s
sleep 1s
press down
press down
press down
press down
sleep 333ms
press green
sleep 500ms
press green until screen=song_select_screen timeout=30s
sleep 1s
"""


def ctl(port, *args, timeout=900):
    p = subprocess.run([sys.executable, CTL, "--port", str(port), *args],
                       capture_output=True, text=True, timeout=timeout, cwd=REPO)
    return p.returncode, p.stdout + p.stderr


def kill_port(port):
    """Stop band3 processes started with our --test_port (ours only)."""
    ps = ("Get-CimInstance Win32_Process -Filter \"Name='band3.exe'\" | Where-Object { $_.CommandLine "
          f"-like '*--test_port={port} *' -or $_.CommandLine -like '*--test_port={port}' }} | "
          "ForEach-Object { Stop-Process -Id $_.ProcessId -Force }")
    subprocess.run(["powershell", "-NoProfile", "-Command", ps], capture_output=True)
    time.sleep(3)


def launch(port, log, tries=3):
    for attempt in range(tries):
        try:
            return _launch(port, log)
        except (ValueError, KeyError, IndexError):
            kill_port(port)
    raise RuntimeError("band3 would not start")


def _launch(port, log):
    for name in os.listdir(UD):
        if name != "game":
            path = os.path.join(UD, name)
            shutil.rmtree(path) if os.path.isdir(path) else os.remove(path)
    rc, out = ctl(port, "launch", "--user-data", UD, "--",
                  "--forced_venue=false", "--discord_enabled=false",
                  f"--log_file={log}", *EXTRA)
    pid = json.loads(out.strip().splitlines()[-1])["pid"]
    ctl(port, "run", "tests/game/boot.b3t")   # its dx_welcome step may time out; fine
    return pid


def stop(pid):
    subprocess.run(["taskkill", "/PID", str(pid), "/F"], capture_output=True)
    time.sleep(2)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("venues")
    ap.add_argument("out")
    ap.add_argument("--port", type=int, default=21187)
    ap.add_argument("--per-launch", type=int, default=13)
    ap.add_argument("--extra", action="append", default=[], help="extra band3 argument")
    ap.add_argument("--tag", default="", help="suffix for screenshot names")
    a = ap.parse_args()
    EXTRA.extend(a.extra)
    venues = [v.strip() for v in open(a.venues) if v.strip()]
    os.makedirs(a.out, exist_ok=True)
    tsv = open(os.path.join(a.out, "tour.tsv"), "a", buffering=1)
    i, launch_no, pid, in_launch = 0, 0, None, 0
    while i < len(venues):
        if pid is None:
            launch_no += 1
            log = os.path.join(a.out, f"tour_{launch_no:02d}.log")
            pid = launch(a.port, log)
            script = TO_SONG_SELECT
            in_launch = 0
        else:
            script = ""
        v = venues[i]
        b3t = os.path.join(a.out, "current.b3t")
        body = ONE_VENUE.format(venue=v)
        if a.tag:
            body = body.replace(f"tour-{v}-", f"tour-{v}{a.tag}-")
        open(b3t, "w").write(script + body)
        t0 = time.time()
        rc, out = ctl(a.port, "run", b3t)
        ok = rc == 0 and "PASS" in out
        state_venue = ""
        for line in out.splitlines():
            if '"venue"' in line and line.startswith("{"):
                try:
                    state_venue = json.loads(line)["state"]["venue"]
                except Exception:  # noqa: BLE001
                    pass
        tail = out.strip().splitlines()[-1][:160] if out.strip() else ""
        tsv.write(f"{v}\t{'ok' if ok else 'FAIL'}\t{state_venue}\t{time.time() - t0:.0f}s\t"
                  f"launch{launch_no}\t{tail}\n")
        print(v, "ok" if ok else "FAIL", state_venue, flush=True)
        i += 1
        in_launch += 1
        if not ok or in_launch >= a.per_launch:
            stop(pid)
            pid = None
    if pid:
        stop(pid)


if __name__ == "__main__":
    main()

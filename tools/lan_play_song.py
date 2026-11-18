"""lan_play_song: two band3s on this PC find each other by LAN Play and play a song together.

Runs tests/game/lan_play_host.b3t's procedure in one command: the host on harness port
21291 and the guest on 21292 (fresh profiles, minimized and muted, through band3ctl), both
online with Rooms off, so the only way to the host is its broadcast on UDP 9110. Once the
guest's `lan_hosts` lists the host it `lan_join`s it, as picking it from the Rooms menu's
LAN GAMES does, and the two scripts run at once (the host's waits for the join, and each
for the other at the song's menus). At the results it prints each game's band score and
fails unless they're the same, and that the guest is a LAN guest, then quits both games,
pass or fail.

No server, mock or otherwise: nothing leaves the PC but the announcements, which go to the
private networks' broadcast addresses (and to this PC's own other game), and the games
look up no host names under the harness (net_calls.cpp). Under the harness band3ctl sets
test_port, so neither game asks the router for port mapping either.

  python tools/lan_play_song.py                 logs as out/lan_play_song_*.log
  python tools/lan_play_song.py --name run1     logs as out/run1_*.log
  python tools/lan_play_song.py --clock --name run1
        also samples the guest's clock channel (state's lan.clock) once a second
        through the song into out/lan_clock_run1.csv, and fails unless, while the
        follower follows, the host's replies are fresh, the round trip is under
        2 ms and the clocks' offset under 1 ms (one PC, one clock)
  python tools/lan_play_song.py --check-csv out/lan_clock_run1.csv
        checks a CSV --clock saved again, without a game

The harness takes one client at a time, so with --clock the guest's script stops at
`wait in_game` (a copy without the rest, out/lan_clock_<name>_join.b3t) and the
samples are the wait for the results.

Needs a private address on this PC's default route (any LAN, a VM's host-only network):
announcements aren't made from a public one.

Standard library only.
"""

import argparse
import csv
import json
import os
import subprocess
import sys
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(REPO, "out")
CTL = [sys.executable, os.path.join(REPO, "tools", "band3ctl.py")]
HOST, GUEST = 21291, 21292
GAME = ["--liveless=true", "--liveless_rooms=false", "--log_net_calls=true",
        "--discord_enabled=false"]
HOST_NAME = "host"


def ctl(port, *args):
    """band3ctl's command for the game on `port`."""
    return CTL + ["--port", str(port), *args]


def check(port, *args):
    """Runs a band3ctl command to the end; its output is shown as it goes."""
    if subprocess.run(ctl(port, *args), cwd=REPO).returncode:
        raise SystemExit(f"failed on {port}: {' '.join(args)}")


def run_both(host_args, guest_args):
    """The host's and the guest's commands at once; fails unless both pass."""
    host = subprocess.Popen(ctl(HOST, *host_args), cwd=REPO)
    guest = subprocess.run(ctl(GUEST, *guest_args), cwd=REPO).returncode
    if host.wait() or guest:
        raise SystemExit(f"failed: host {host.returncode}, guest {guest}")


def reply(port, command):
    """The JSON reply to one harness command, or None if it failed."""
    out = subprocess.run(ctl(port, command), cwd=REPO, capture_output=True, text=True).stdout
    for line in reversed(out.splitlines()):
        try:
            return json.loads(line)
        except ValueError:
            continue
    return None


def state(port):
    return reply(port, "state")["state"]


def wait_for_host(timeout_s=30):
    """Waits for the guest to hear the host's announcement; returns its list entry."""
    deadline = time.monotonic() + timeout_s
    hosts = []
    while time.monotonic() < deadline:
        r = reply(GUEST, "lan_hosts")
        hosts = (r or {}).get("hosts", [])
        for h in hosts:
            if h["name"] == HOST_NAME:
                return h
        time.sleep(1)
    raise SystemExit(f"the guest never heard '{HOST_NAME}' on the LAN in {timeout_s} s; "
                     f"it heard {hosts}")


CLOCK_FIELDS = ["offset_us", "rtt_us", "error_ms", "worst_ms", "jumps", "stale", "playing",
                "correction_ms", "start_skew_ms"]


def join_script_to_song(name):
    """lan_play_join.b3t up to the song starting (`wait in_game`), as a copy under out/."""
    with open(os.path.join(REPO, "tests", "game", "lan_play_join.b3t"), encoding="utf-8") as f:
        lines = f.read().splitlines()
    end = next(i for i, line in enumerate(lines) if line.startswith("wait in_game"))
    path = os.path.join(OUT, f"lan_clock_{name}_join.b3t")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines[:end + 1]) + "\n")
    return os.path.relpath(path, REPO)


def sample_clock(name, timeout_s=330):
    """The guest's lan.clock once a second until its results screen, into
    out/lan_clock_<name>.csv; returns the rows."""
    path = os.path.join(OUT, f"lan_clock_{name}.csv")
    rows = []
    start = time.monotonic()
    with open(path, "w", newline="", encoding="utf-8") as f:
        out = csv.writer(f)
        out.writerow(["t_s", "screen", "paused", "song", "following"] + CLOCK_FIELDS)
        while time.monotonic() - start < timeout_s:
            tick = time.monotonic()
            s = (reply(GUEST, "state") or {}).get("state")
            if s:
                clock = (s.get("lan") or {}).get("clock") or {}
                row = {"t_s": round(tick - start, 2), "screen": s["screen"], "paused": s["paused"],
                       "song": s["song"]["shortname"], "following": clock.get("following")}
                row.update({k: clock.get(k) for k in CLOCK_FIELDS})
                rows.append(row)
                out.writerow([row[k] for k in ["t_s", "screen", "paused", "song", "following"]
                              + CLOCK_FIELDS])
                f.flush()
                if s["screen"] == "coop_endgame_screen":
                    break
            time.sleep(max(0.0, 1.0 - (time.monotonic() - tick)))
        else:
            raise SystemExit(f"the guest didn't reach the results in {timeout_s} s ({path})")
    print(f"clock samples: {path}")
    return rows


def load_clock(path):
    """A CSV sample_clock wrote, as the rows it returned."""
    def value(text):
        if text in ("", "None"):
            return None
        if text in ("True", "False"):
            return text == "True"
        try:
            return int(text)
        except ValueError:
            try:
                return float(text)
            except ValueError:
                return text
    # utf-8-sig: a CSV saved again by a spreadsheet or PowerShell starts with a BOM
    with open(path, newline="", encoding="utf-8-sig") as f:
        return [{k: (v if k == "screen" or k == "song" else value(v)) for k, v in row.items()}
                for row in csv.DictReader(f)]


def check_clock(rows):
    """Prints the clock channel's numbers for the song; fails on what one PC can't excuse."""
    playing = [r for r in rows if r["playing"]]
    if not playing:
        raise SystemExit("the guest's follower never followed the host during the song")
    first, last = playing[0], playing[-1]
    rtts = [r["rtt_us"] for r in playing if r["rtt_us"] is not None]
    offsets = [r["offset_us"] for r in playing if r["offset_us"] is not None]
    # Stale over the song, not the playing samples: a stale host isn't followed, so
    # its samples aren't `playing`. The song is every unpaused game_screen sample from
    # the first followed one on (the end-of-song pause and the results left out).
    song = [r for r in rows[rows.index(first):]
            if r["screen"] == "game_screen" and not r["paused"]]
    stale = [r["t_s"] for r in song if r["stale"]]
    print(f"clock: start skew {first['start_skew_ms']} ms, first playing sample's error "
          f"{first['error_ms']} ms (t {first['t_s']} s), song's worst {last['worst_ms']} ms, "
          f"{last['jumps']} jumps; offset {min(offsets)}..{max(offsets)} us, "
          f"rtt {min(rtts)}..{max(rtts)} us; {len(playing)} playing of {len(song)} song "
          f"samples, {len(stale)} stale")
    problems = []
    if stale:
        problems.append(f"stale during the song at {stale[:5]} s")
    if max(rtts) >= 2000:
        problems.append(f"round trip up to {max(rtts)} us")
    if max(abs(o) for o in offsets) >= 1000:
        problems.append(f"offset up to {max(offsets, key=abs)} us on one PC")
    if problems:
        raise SystemExit("clock: " + "; ".join(problems))


def play(name, clock):
    log = lambda what: os.path.join(OUT, f"{name}_{what}.log")
    check(HOST, "launch", "--fresh", "--", *GAME, f"--username={HOST_NAME}",
          f"--log_file={log('host')}")
    check(GUEST, "launch", "--fresh", "--user-data", "out/test_user_data_b", "--", *GAME,
          "--username=guest", "--liveless_port=9203", f"--log_file={log('guest')}")
    # both online: the host has to be, to announce, and the guest to see how a join
    # from a game already online goes
    run_both(["run", "tests/game/liveless_online.b3t"], ["run", "tests/game/liveless_online.b3t"])
    entry = wait_for_host()
    print(f"the guest hears {entry['name']} at {entry['address']}:{entry['liveless_port']}, "
          f"{entry['players']} player(s), session {entry['session']}")
    # the host's script waits for the join; the guest's joins first, then plays
    host_script = subprocess.Popen(ctl(HOST, "run", "tests/game/lan_play_host.b3t"), cwd=REPO)
    rows = None
    try:
        check(GUEST, f"lan_join {HOST_NAME}")
        script = join_script_to_song(name) if clock else "tests/game/lan_play_join.b3t"
        if subprocess.run(ctl(GUEST, "run", script), cwd=REPO).returncode:
            raise SystemExit(f"failed on the guest: {script}")
        if clock:
            rows = sample_clock(name)
    finally:
        # the host's script has its own timeouts, but don't wait on it after a failure
        if sys.exc_info()[0] is not None:
            host_script.terminate()
    if host_script.wait():
        raise SystemExit(f"failed on the host: lan_play_host.b3t ({host_script.returncode})")
    host, guest = state(HOST), state(GUEST)
    for who, s in (("host", host), ("guest", guest)):
        players = sum(m["exists"] for m in s["band"])
        print(f"{who}: {s['screen']}, {s['song']['shortname']}, {players} players, "
              f"band score {s['score']}, lan {s.get('lan')}")
    if host["score"] != guest["score"] or host["score"] <= 0:
        raise SystemExit(f"band scores differ: host {host['score']}, guest {guest['score']}")
    if not (guest.get("lan") or {}).get("lan_guest"):
        raise SystemExit(f"the guest isn't a LAN guest: {guest.get('lan')}")
    if clock:
        if guest["song"]["shortname"] != "20thcenturyboy":
            raise SystemExit(f"the guest played {guest['song']['shortname']}")
        check_clock(rows)
    print(f"PASS: band score {host['score']} on both")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--name", default="lan_play_song", help="the logs' prefix, under out/")
    parser.add_argument("--clock", action="store_true",
                        help="sample the guest's clock channel into out/lan_clock_<name>.csv")
    parser.add_argument("--check-csv", metavar="CSV",
                        help="only check a CSV --clock saved, without a game")
    args = parser.parse_args()
    if args.check_csv:
        check_clock(load_clock(args.check_csv))
        print("PASS: clock")
        return
    os.makedirs(OUT, exist_ok=True)
    try:
        play(args.name, args.clock)
    finally:
        for port in (HOST, GUEST):
            subprocess.run(ctl(port, "quit"), cwd=REPO, capture_output=True)


if __name__ == "__main__":
    main()

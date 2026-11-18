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

Needs a private address on this PC's default route (any LAN, a VM's host-only network):
announcements aren't made from a public one.

Standard library only.
"""

import argparse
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


def play(name):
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
    try:
        check(GUEST, f"lan_join {HOST_NAME}")
        if subprocess.run(ctl(GUEST, "run", "tests/game/lan_play_join.b3t"),
                          cwd=REPO).returncode:
            raise SystemExit("failed on the guest: lan_play_join.b3t")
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
    print(f"PASS: band score {host['score']} on both")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--name", default="lan_play_song", help="the logs' prefix, under out/")
    args = parser.parse_args()
    os.makedirs(OUT, exist_ok=True)
    try:
        play(args.name)
    finally:
        for port in (HOST, GUEST):
            subprocess.run(ctl(port, "quit"), cwd=REPO, capture_output=True)


if __name__ == "__main__":
    main()

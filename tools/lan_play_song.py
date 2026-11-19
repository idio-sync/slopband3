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
        2 ms and the clocks' offset under 1 ms (one PC, one clock), and the guest's
        mix (state's audio.peak) is silent, as a LAN guest listening to its host's is
  python tools/lan_play_song.py --clock --drift-ppm 1000 --name run1
        the guest's song clock runs 1000 ppm fast (BAND3_TEST_LAN_DRIFT_PPM), which
        one PC's two games can't otherwise show; its correction should trend at
        about -1 ms a second
  python tools/lan_play_song.py --clock --guest-audio --name run1
        the guest plays its own audio (--lan_guest_audio=true): fails unless it
        follows nobody, adds no correction and its mix isn't silent
  python tools/lan_play_song.py --check-csv out/lan_clock_run1.csv [--guest-audio]
        checks a CSV --clock saved again, without a game
  python tools/lan_play_song.py --host-quits --name run1
        the host leaving mid-song: once the guest has followed the host's song for
        20 s, quits the host's game, and fails unless the guest's state.lan shows it
        not following (clock.following) and unmuted (muted) within 6.5 s and, if its
        song still plays, its mix peak is above 0 after; then quits the guest. No
        band score check.

The harness takes one client at a time, so with --clock or --host-quits the guest's
script stops at `wait in_game` (a copy without the rest, out/lan_clock_<name>_join.b3t)
and the samples are the wait for the results; --host-quits stops the host's script
before quitting its game. Every wait has a timeout: a script or command that runs
past it is killed and the run fails.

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


def run_ctl(port, *args, timeout_s, env=None):
    """Runs a band3ctl command to the end, its output shown as it goes; its exit code.
    Fails if it takes over timeout_s (the command is killed)."""
    try:
        return subprocess.run(ctl(port, *args), cwd=REPO, env=env, timeout=timeout_s).returncode
    except subprocess.TimeoutExpired:
        raise SystemExit(f"timed out on {port} after {timeout_s} s: {' '.join(args)}")


def check(port, *args, env=None, timeout_s=300):
    """Runs a band3ctl command to the end; fails unless it passes in timeout_s."""
    if run_ctl(port, *args, timeout_s=timeout_s, env=env):
        raise SystemExit(f"failed on {port}: {' '.join(args)}")


def finish(process, timeout_s, what):
    """Waits for a background band3ctl; its exit code. Killed and failed after timeout_s."""
    try:
        return process.wait(timeout=timeout_s)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        raise SystemExit(f"{what} didn't finish in {timeout_s} s")


# Bounds on the scripts' wall-clock time, over their own waits' timeouts: the
# host's waits for the join and the song (lan_play_host.b3t's add up to ~15 min),
# the guest's to the song alone, or to the results
HOST_SCRIPT_S = 1000
GUEST_TO_SONG_S = 450
GUEST_SCRIPT_S = 850


DRIFT_ENV = "BAND3_TEST_LAN_DRIFT_PPM"


def game_env(drift_ppm=None):
    """The environment a game is launched with: the drift knob set for the guest's
    (band3 reads it under the harness only), and taken out of the host's."""
    env = {k: v for k, v in os.environ.items() if k != DRIFT_ENV}
    if drift_ppm:
        env[DRIFT_ENV] = str(drift_ppm)
    return env


def run_both(host_args, guest_args, timeout_s=300):
    """The host's and the guest's commands at once; fails unless both pass in timeout_s."""
    host = subprocess.Popen(ctl(HOST, *host_args), cwd=REPO)
    try:
        guest = run_ctl(GUEST, *guest_args, timeout_s=timeout_s)
    except SystemExit:
        host.kill()
        raise
    if finish(host, timeout_s, f"the host's {' '.join(host_args)}") or guest:
        raise SystemExit(f"failed: host {host.returncode}, guest {guest}")


def reply(port, command, timeout_s=30):
    """The JSON reply to one harness command, or None if it failed or took too long."""
    try:
        out = subprocess.run(ctl(port, command), cwd=REPO, capture_output=True, text=True,
                             timeout=timeout_s).stdout
    except subprocess.TimeoutExpired:
        return None
    for line in reversed(out.splitlines()):
        try:
            return json.loads(line)
        except ValueError:
            continue
    return None


def state(port):
    """The game's `state`; fails, saying so, if the game didn't answer with one."""
    r = reply(port, "state")
    if not isinstance(r, dict) or not isinstance(r.get("state"), dict):
        raise SystemExit(f"no state from the game on {port} (it quit, or its harness is busy): "
                         f"{r}")
    return r["state"]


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
# after the clock's: the wall clock (to lay beside the logs' lines) and the guest's
# mix peak (state's audio.peak, taken before the SDK's audio_mute, so a muted LAN
# guest reads 0 and one playing its own audio doesn't)
EXTRA_FIELDS = ["wall", "peak"]


def join_script_to_song(name):
    """lan_play_join.b3t up to the song starting (`wait in_game`), as a copy under out/."""
    with open(os.path.join(REPO, "tests", "game", "lan_play_join.b3t"), encoding="utf-8") as f:
        lines = f.read().splitlines()
    end = next(i for i, line in enumerate(lines) if line.startswith("wait in_game"))
    path = os.path.join(OUT, f"lan_clock_{name}_join.b3t")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines[:end + 1]) + "\n")
    return os.path.relpath(path, REPO)


def online_script(name):
    """liveless_online.b3t without its screenshot, as a copy under out/: a screenshot needs
    the renderer drawing, which it stops doing on a console whose display has gone to
    sleep, and nothing here looks at the picture."""
    with open(os.path.join(REPO, "tests", "game", "liveless_online.b3t"), encoding="utf-8") as f:
        lines = [line for line in f.read().splitlines() if not line.startswith("screenshot")]
    path = os.path.join(OUT, f"lan_clock_{name}_online.b3t")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    return os.path.relpath(path, REPO)


def sample_clock(name, timeout_s=330):
    """The guest's lan.clock once a second until its results screen, into
    out/lan_clock_<name>.csv; returns the rows."""
    path = os.path.join(OUT, f"lan_clock_{name}.csv")
    rows = []
    start = time.monotonic()
    with open(path, "w", newline="", encoding="utf-8") as f:
        out = csv.writer(f)
        columns = ["t_s", "screen", "paused", "song", "following"] + CLOCK_FIELDS + EXTRA_FIELDS
        out.writerow(columns)
        while time.monotonic() - start < timeout_s:
            tick = time.monotonic()
            wall = time.time()
            s = (reply(GUEST, "state") or {}).get("state")
            if s:
                clock = (s.get("lan") or {}).get("clock") or {}
                row = {"t_s": round(tick - start, 2), "screen": s["screen"], "paused": s["paused"],
                       "song": s["song"]["shortname"], "following": clock.get("following")}
                row.update({k: clock.get(k) for k in CLOCK_FIELDS})
                row["wall"] = (time.strftime("%H:%M:%S", time.localtime(wall))
                               + f".{int(wall % 1 * 1000):03d}")
                row["peak"] = (s.get("audio") or {}).get("peak")
                rows.append(row)
                out.writerow([row[k] for k in columns])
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
        return [{k: (v if k in ("screen", "song", "wall") else value(v)) for k, v in row.items()}
                for row in csv.DictReader(f)]


def song_rows(rows, first):
    """The song: every unpaused game_screen sample from `first` on (the end-of-song
    pause and the results left out)."""
    return [r for r in rows[rows.index(first):]
            if r["screen"] == "game_screen" and not r["paused"]]


def peaks(rows):
    """The mix peaks in `rows` (None where the state had no audio object)."""
    return [r["peak"] for r in rows if r.get("peak") is not None]


def check_clock(rows):
    """Prints the clock channel's numbers for the song; fails on what one PC can't excuse."""
    playing = [r for r in rows if r["playing"]]
    if not playing:
        raise SystemExit("the guest's follower never followed the host during the song")
    first, last = playing[0], playing[-1]
    rtts = [r["rtt_us"] for r in playing if r["rtt_us"] is not None]
    offsets = [r["offset_us"] for r in playing if r["offset_us"] is not None]
    # Stale over the song, not the playing samples: a stale host isn't followed, so
    # its samples aren't `playing`.
    song = song_rows(rows, first)
    stale = [r["t_s"] for r in song if r["stale"]]
    print(f"clock: start skew {first['start_skew_ms']} ms, first playing sample's error "
          f"{first['error_ms']} ms (t {first['t_s']} s), song's worst {last['worst_ms']} ms, "
          f"{last['jumps']} jumps; offset {min(offsets)}..{max(offsets)} us, "
          f"rtt {min(rtts)}..{max(rtts)} us; {len(playing)} playing of {len(song)} song "
          f"samples, {len(stale)} stale")
    # the correction's trend, a least-squares line through the playing samples: a
    # guest whose song clock runs n ppm fast needs about -n/1000 ms a second
    if len(playing) >= 2:
        ts = [r["t_s"] for r in playing]
        cs = [r["correction_ms"] for r in playing]
        mt, mc = sum(ts) / len(ts), sum(cs) / len(cs)
        slope = (sum((t - mt) * (c - mc) for t, c in zip(ts, cs))
                 / sum((t - mt) ** 2 for t in ts))
        print(f"clock: correction {cs[0]:+.1f} .. {cs[-1]:+.1f} ms, trend {slope:+.3f} ms/s")
    song_peaks = peaks(song)
    if song_peaks:
        print(f"clock: guest's mix peak over the song up to {max(song_peaks):.4f}")
    problems = []
    if stale:
        problems.append(f"stale during the song at {stale[:5]} s")
    if max(rtts) >= 2000:
        problems.append(f"round trip up to {max(rtts)} us")
    if max(abs(o) for o in offsets) >= 1000:
        problems.append(f"offset up to {max(offsets, key=abs)} us on one PC")
    # a following guest listens to its host: its own mix is silenced
    if song_peaks and max(song_peaks) > 0:
        problems.append(f"the guest's mix peaked at {max(song_peaks)} while it followed")
    if problems:
        raise SystemExit("clock: " + "; ".join(problems))


def check_guest_audio(rows):
    """With lan_guest_audio: the guest follows nobody, adds nothing and plays its own sound."""
    song = [r for r in rows if r["screen"] == "game_screen" and not r["paused"]]
    if not song:
        raise SystemExit("the guest never played the song")
    following = [r["t_s"] for r in song if r["following"]]
    corrected = [r["t_s"] for r in song if r["correction_ms"]]
    song_peaks = peaks(song)
    print(f"guest audio: {len(song)} song samples, {len(following)} following, "
          f"{len(corrected)} with a correction, mix peak up to "
          f"{max(song_peaks) if song_peaks else None}")
    problems = []
    if following:
        problems.append(f"following at {following[:5]} s")
    if corrected:
        problems.append(f"a correction at {corrected[:5]} s")
    if not song_peaks or max(song_peaks) <= 0:
        problems.append("the guest's mix was silent")
    if problems:
        raise SystemExit("guest audio: " + "; ".join(problems))


# --host-quits: how long the guest follows the host's song before the host's game is
# quit, and the most it then takes to stop listening: band3's 5 s without a clock
# reply (kHostQuietUs), its service's 100 ms, and a state command's own time
FOLLOW_BEFORE_QUIT_S = 20
STOP_LISTENING_S = 6.5
SURVIVE_S = 30


def listening(s):
    """A state's LAN guest listening to its host: (following its clock, muted)."""
    lan = s.get("lan") or {}
    return bool((lan.get("clock") or {}).get("following")), bool(lan.get("muted"))


def host_pid():
    """The pid of this checkout's band3.exe on HOST's harness port (Windows)."""
    exe = os.path.normcase(os.path.join(REPO, "out", "build", "win-amd64-release", "band3.exe"))
    query = ("Get-CimInstance Win32_Process -Filter \"Name='band3.exe'\" | "
             "ForEach-Object { \"$($_.ProcessId)`t$($_.ExecutablePath)`t$($_.CommandLine)\" }")
    out = subprocess.run(["powershell", "-NoProfile", "-Command", query],
                         capture_output=True, text=True, timeout=30).stdout
    for line in out.splitlines():
        parts = line.split("\t", 2)
        if (len(parts) == 3 and os.path.normcase(parts[1]) == exe
                and f"--test_port={HOST}" in parts[2]):
            return int(parts[0])
    raise SystemExit(f"no band3.exe of this checkout on harness port {HOST}")


def host_quits(host_script, guest_audio=False):
    """Quits the host's game mid-song, once the guest has followed it a while; fails
    unless the guest then stops listening (not following, unmuted) within
    STOP_LISTENING_S and, if its song still plays, its own mix is heard, and unless the
    guest is still running SURVIVE_S later. With `guest_audio` the guest never listens
    (lan_guest_audio), which leaves LAN Play's correction out of a host leaving."""
    deadline = time.monotonic() + 120
    while True:
        s = state(GUEST)
        if guest_audio:
            # not following: wait for the song itself
            if s["screen"] == "game_screen" and s.get("in_game"):
                break
        # the song's audio started on both, and the follower followed a frame
        elif ((s.get("lan") or {}).get("clock") or {}).get("playing"):
            break
        if time.monotonic() > deadline:
            raise SystemExit(f"the guest never followed the host's song: lan {s.get('lan')}")
        time.sleep(0.5)
    time.sleep(FOLLOW_BEFORE_QUIT_S)
    s = state(GUEST)
    if listening(s) != ((False, False) if guest_audio else (True, True)):
        raise SystemExit(f"the guest wasn't listening as expected before the host quit: "
                         f"lan {s.get('lan')}")
    # The host's game ends the way a host that's closed or crashes does, its process
    # gone: band3ctl's quit would wait on the harness, still busy with the host's
    # script. Only this run's host is ended: the band3.exe of this checkout on HOST's
    # harness port.
    host_script.kill()
    host_script.wait()
    pid = host_pid()
    subprocess.run(["taskkill", "/F", "/PID", str(pid)], capture_output=True)
    quit_at = time.monotonic()
    print(f"ended the host's game (pid {pid}) {FOLLOW_BEFORE_QUIT_S} s into the followed song")
    while True:
        s = state(GUEST)
        took = time.monotonic() - quit_at
        if listening(s) == (False, False):
            break
        if took > STOP_LISTENING_S:
            raise SystemExit(f"the guest still listened {took:.1f} s after the host quit: "
                             f"lan {s.get('lan')}")
        time.sleep(0.25)
    why = ((s.get("lan") or {}).get("clock") or {}).get("why_not")
    print(f"the guest stopped listening {took:.1f} s after the host quit ({why}), "
          f"on {s['screen']}")
    # its own sound back, while its song still plays (the game may leave it, its band gone)
    song_peaks = []
    end = time.monotonic() + 3
    while time.monotonic() < end:
        s = state(GUEST)
        if s["screen"] != "game_screen" or s["paused"]:
            break
        peak = (s.get("audio") or {}).get("peak")
        if peak is not None:
            song_peaks.append(peak)
        time.sleep(0.25)
    if not song_peaks:
        print(f"the guest's song isn't playing now ({s['screen']}): no mix to check")
    elif max(song_peaks) <= 0:
        raise SystemExit("the guest's mix stayed silent after the host quit")
    else:
        print(f"the guest's mix peak after: up to {max(song_peaks):.4f}")
    # a game whose host vanished goes on (RB3 drops the host's players)
    end = quit_at + SURVIVE_S
    while time.monotonic() < end:
        s = state(GUEST)  # fails if the guest is gone
        time.sleep(1)
    print(f"the guest still runs {SURVIVE_S} s after the host quit, on {s['screen']}")


def play(name, clock, drift_ppm=None, guest_audio=False, quit_host=False):
    log = lambda what: os.path.join(OUT, f"{name}_{what}.log")
    check(HOST, "launch", "--fresh", "--", *GAME, f"--username={HOST_NAME}",
          f"--log_file={log('host')}", env=game_env())
    guest_game = GAME + (["--lan_guest_audio=true"] if guest_audio else [])
    check(GUEST, "launch", "--fresh", "--user-data", "out/test_user_data_b", "--", *guest_game,
          "--username=guest", "--liveless_port=9203", f"--log_file={log('guest')}",
          env=game_env(drift_ppm))
    # both online: the host has to be, to announce, and the guest to see how a join
    # from a game already online goes
    online = online_script(name)
    run_both(["run", online], ["run", online])
    entry = wait_for_host()
    print(f"the guest hears {entry['name']} at {entry['address']}:{entry['liveless_port']}, "
          f"{entry['players']} player(s), session {entry['session']}")
    # the host's script waits for the join; the guest's joins first, then plays
    host_script = subprocess.Popen(ctl(HOST, "run", "tests/game/lan_play_host.b3t"), cwd=REPO)
    started = time.monotonic()
    rows = None
    try:
        check(GUEST, f"lan_join {HOST_NAME}", timeout_s=60)
        to_song = clock or quit_host
        script = join_script_to_song(name) if to_song else "tests/game/lan_play_join.b3t"
        if run_ctl(GUEST, "run", script,
                   timeout_s=GUEST_TO_SONG_S if to_song else GUEST_SCRIPT_S):
            raise SystemExit(f"failed on the guest: {script}")
        if quit_host:
            host_quits(host_script, guest_audio)
            print("PASS: the guest stopped listening when the host quit")
            return
        if clock:
            rows = sample_clock(name)
    finally:
        # the host's script has its own timeouts, but don't wait on it after a failure
        if sys.exc_info()[0] is not None:
            host_script.terminate()
    left = max(60, HOST_SCRIPT_S - (time.monotonic() - started))
    if finish(host_script, left, "the host's lan_play_host.b3t"):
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
        if guest_audio:
            check_guest_audio(rows)
        else:
            check_clock(rows)
    print(f"PASS: band score {host['score']} on both")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--name", default="lan_play_song", help="the logs' prefix, under out/")
    parser.add_argument("--clock", action="store_true",
                        help="sample the guest's clock channel into out/lan_clock_<name>.csv")
    parser.add_argument("--drift-ppm", type=int, metavar="N",
                        help=f"run the guest's song clock N ppm fast ({DRIFT_ENV}), for its "
                             "follower to cancel")
    parser.add_argument("--guest-audio", action="store_true",
                        help="the guest plays its own audio (--lan_guest_audio=true): with "
                             "--clock, checks it follows nobody and isn't muted")
    parser.add_argument("--host-quits", action="store_true",
                        help=f"quit the host's game {FOLLOW_BEFORE_QUIT_S} s into the song the "
                             "guest follows; checks the guest stops following and is unmuted "
                             f"within {STOP_LISTENING_S} s")
    parser.add_argument("--check-csv", metavar="CSV",
                        help="only check a CSV --clock saved, without a game")
    args = parser.parse_args()
    if args.host_quits and (args.clock or args.check_csv):
        parser.error("--host-quits goes alone (with --name, --guest-audio and --drift-ppm at most)")
    if args.check_csv:
        rows = load_clock(args.check_csv)
        if args.guest_audio:
            check_guest_audio(rows)
        else:
            check_clock(rows)
        print("PASS: clock")
        return
    os.makedirs(OUT, exist_ok=True)
    try:
        play(args.name, args.clock, args.drift_ppm, args.guest_audio, args.host_quits)
    finally:
        for port in (HOST, GUEST):
            subprocess.run(ctl(port, "quit"), cwd=REPO, capture_output=True)


if __name__ == "__main__":
    main()

"""port_mapping_check: band3 opens liveless_port on a mock router only while online.

Runs band3 (harness port 21181, a fresh profile, minimized and muted, through band3ctl)
against tools/port_mapping_mock.py on 127.0.0.1, once per scenario, and follows the
mapping through the game's life:

  start         band3 asks the router its public address and maps nothing
                (port_mapping_status waiting, with external_ip where the router says it)
  online        going online from the overshell, as tests/game/liveless_online.b3t does,
                maps the port (mapped, or failed)
  left online   Xbox Live Options > Play Locally (tests/game/liveless_play_locally.b3t)
                deletes the mapping (removed; waiting after a failed one)
  online again  (pcp only) maps it again
  quit          deletes a mapping still there, and nothing else

checking port_mapping_status at each step, what the mock logged in each, what the game
told joining players (rooms_status's advertised_ip and the log's "liveless: advertising"
line), and that the game's network calls (log_net_calls) went only to this PC.

  pcp      the router speaks PCP, and UPnP: UPnP tells the address at start (PCP can't
           without mapping), PCP maps; mapped again after leaving and going online again
  pcponly  the router speaks PCP alone (no liveless_upnp_url): the address is unknown
           until the game goes online and PCP maps, then kept after leaving
  natpmp   PCP turned away, NAT-PMP works: NAT-PMP tells the address at start
  upnp     no answer over UDP (3.5 s), UPnP works
  upnp725  UPnP only maps for good: a permanent mapping (lease 0)
  upnp718  an old band3 mapping to this PC holds the port (ConflictInMappingEntry): band3
           deletes it and maps the port
  upnp718other  the mapping holding the port is another PC's: band3 leaves it alone
           and isn't mapped
  guard    no overrides: under the test harness band3 asks nothing (the mock, running,
           must log no request)
  setting  liveless_external_ip set: it wins over the router's address

Every launch but guard's passes the overrides, so nothing reaches the real router:
--liveless_gateway=127.0.0.1:5451 --liveless_upnp_url=http://127.0.0.1:8089/desc.xml.
guard's passes neither, and band3's harness guard keeps it off the router. Discord is
off (--discord_enabled=false).

  python tools/port_mapping_check.py                  every scenario
  python tools/port_mapping_check.py pcp guard        some

Logs go to out/port_mapping_<scenario>_game.log and _mock.log. Exits 1 unless every
scenario passes. Standard library only.
"""

import argparse
import ctypes
import json
import os
import re
import socket
import subprocess
import sys
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(REPO, "out")
CTL = [sys.executable, os.path.join(REPO, "tools", "band3ctl.py"), "--port", "21181"]
UDP_PORT, HTTP_PORT = 5451, 8089
GATEWAY = f"--liveless_gateway=127.0.0.1:{UDP_PORT}"
UPNP_URL = f"--liveless_upnp_url=http://127.0.0.1:{HTTP_PORT}/desc.xml"
OVERRIDES = [GATEWAY, UPNP_URL]
GAME = ["--liveless=true", "--username=host", "--discord_enabled=false", "--log_net_calls=true"]
PUBLIC = "203.0.113.5"
SETTING = "198.51.100.9"
MAPPED = ["state=mapped", f"external_ip={PUBLIC}", "port=9103"]

# name: mock arguments, game arguments, then port_mapping_status checks (the first the
# state to wait for) at start ("start"), online ("online") and after leaving online
# ("left"); "advertised", the address the game tells players online and where it's from;
# "maps" and "deletes", how many mappings and deletes of the port the mock logs by the
# end (an old mapping's delete, upnp718's, not counted); "again", whether to go online a
# second time; "sequence", what the mock must log in that order, a "!" before what it
# mustn't log at all
SCENARIOS = {
    "pcp": dict(mock=["--mode", "pcp"], game=OVERRIDES,
                start=["state=waiting", "method=upnp", f"external_ip={PUBLIC}", "lease_s=0", "error="],
                online=MAPPED + ["method=pcp", "lease_s=3600"],
                left=["state=removed", "method=pcp", f"external_ip={PUBLIC}", "lease_s=0"],
                advertised=(PUBLIC, "port mapping"), maps=2, deletes=2, again=True),
    "pcponly": dict(mock=["--mode", "pcp"], game=[GATEWAY],
                    start=["state=waiting", "method=natpmp", "external_ip=", "error~PCP"],
                    online=MAPPED + ["method=pcp", "lease_s=3600"],
                    left=["state=removed", f"external_ip={PUBLIC}", "error="],
                    maps=1, deletes=1),
    "natpmp": dict(mock=["--mode", "natpmp"], game=OVERRIDES,
                   start=["state=waiting", "method=natpmp", f"external_ip={PUBLIC}", "lease_s=0"],
                   online=MAPPED + ["method=natpmp", "lease_s=3600"],
                   left=["state=removed", "method=natpmp", f"external_ip={PUBLIC}"],
                   maps=1, deletes=1),
    "upnp": dict(mock=["--mode", "silent"], game=OVERRIDES,
                 start=["state=waiting", "method=upnp", f"external_ip={PUBLIC}"],
                 online=MAPPED + ["method=upnp", "lease_s=3600"],
                 left=["state=removed", "method=upnp"],
                 maps=1, deletes=1),
    "upnp725": dict(mock=["--mode", "silent", "--upnp-error", "725"], game=OVERRIDES,
                    start=["state=waiting", "method=upnp", f"external_ip={PUBLIC}"],
                    online=MAPPED + ["method=upnp", "lease_s=0"],
                    left=["state=removed", "method=upnp"],
                    maps=1, deletes=1),
    "upnp718": dict(mock=["--mode", "silent", "--upnp-error", "718"], game=OVERRIDES,
                    start=["state=waiting", "method=upnp", f"external_ip={PUBLIC}"],
                    online=MAPPED + ["method=upnp", "lease_s=3600"],
                    left=["state=removed", "method=upnp"],
                    maps=1, deletes=1,
                    sequence=["upnp: map UDP 9103 lifetime 3600 for 127.0.0.1:9103 -> error 718",
                              "upnp: GetSpecificPortMappingEntry UDP 9103 -> 127.0.0.1",
                              "upnp: delete UDP 9103 (the old mapping)",
                              "upnp: map UDP 9103 lifetime 3600 for 127.0.0.1:9103\n",
                              # leaving online
                              "upnp: delete UDP 9103\n"]),
    "upnp718other": dict(mock=["--mode", "silent", "--upnp-error", "718", "--stale-client", "192.0.2.7"],
                         game=OVERRIDES,
                         start=["state=waiting", "method=upnp", f"external_ip={PUBLIC}"],
                         # a check is one word
                         online=["state=failed", "method=upnp", "error~192.0.2.7"],
                         left=["state=waiting", f"external_ip={PUBLIC}", "error="],
                         maps=0, deletes=0,
                         sequence=["upnp: map UDP 9103 lifetime 3600 for 127.0.0.1:9103 -> error 718",
                                   "upnp: GetSpecificPortMappingEntry UDP 9103 -> 192.0.2.7",
                                   "!upnp: delete"]),
    "guard": dict(mock=["--mode", "pcp"], game=[], start=["state=off", "error~harness"]),
    "setting": dict(mock=["--mode", "pcp"], game=OVERRIDES + [f"--liveless_external_ip={SETTING}"],
                    start=["state=waiting", f"external_ip={PUBLIC}"],
                    online=MAPPED + ["method=pcp"],
                    left=["state=removed"],
                    advertised=(SETTING, "setting"), maps=1, deletes=1),
}

# online from the overshell and back to the main hub, and offline again with Play
# Locally: the committed scripts, run as they are
ONLINE = ["run tests/game/liveless_online.b3t"]
LEAVE = ["run tests/game/liveless_play_locally.b3t"]
# online again: the overshell opens on Play on Xbox Live once the game has left
AGAIN = ["press start", "sleep 2s", "press green", "sleep 4s", "press up", "sleep 1s",
         "press green", "sleep 2s"]

# what the mock logs for a request; the guard's log must have none
REQUEST_MARKS = ("pcp:", "natpmp:", "upnp:", "udp:", "http:")
MAP_LINE = re.compile(r"^\S+ (pcp|natpmp): map UDP 9103 |^\S+ upnp: map UDP 9103 lifetime \d+ for \S+$", re.M)
DELETE_LINE = re.compile(r"^\S+ (pcp|natpmp|upnp): delete UDP 9103(?! \(the old mapping\))", re.M)
# the game's network calls as log_net_calls has them: where each datagram went or came from
NET_PEER = re.compile(r"net: (?:sent \d+ of \d+ bytes to|received \d+ bytes from) (\d+\.\d+\.\d+\.\d+):\d+")


def ctl(*args, capture=False):
    result = subprocess.run(CTL + list(args), cwd=REPO, capture_output=capture, text=True)
    return result


def check(*args):
    result = ctl(*args, capture=True)
    line = result.stdout.strip().splitlines()[-1] if result.stdout.strip() else result.stderr
    print(f"  {' '.join(args)}\n    -> {line[:400]}")
    if result.returncode:
        raise AssertionError(f"failed: {' '.join(args)}")
    return line


def quiet(commands):
    """Runs the commands, printing only what fails."""
    for command in commands:
        result = ctl(*command.split(" ", 1) if command.startswith("run ") else [command],
                     capture=True)
        if result.returncode:
            print(f"  {command}\n    -> {result.stdout.strip()[-400:]}")
            raise AssertionError(f"failed: {command}")


def wait_exit(pid, timeout_s=15):
    """Waits for the game's process to end, without signalling it."""
    if os.name != "nt":
        time.sleep(timeout_s / 3)
        return
    synchronize = 0x00100000
    handle = ctypes.windll.kernel32.OpenProcess(synchronize, False, pid)
    if not handle:
        return  # gone already
    try:
        if ctypes.windll.kernel32.WaitForSingleObject(handle, int(timeout_s * 1000)) != 0:
            raise AssertionError(f"band3 (pid {pid}) still running {timeout_s} s after quit")
    finally:
        ctypes.windll.kernel32.CloseHandle(handle)


def start_mock(log_path, args):
    log = open(log_path, "w", encoding="utf-8")
    mock = subprocess.Popen(
        [sys.executable, os.path.join(REPO, "tools", "port_mapping_mock.py"),
         "--udp-port", str(UDP_PORT), "--http-port", str(HTTP_PORT), *args],
        cwd=REPO, stdout=log, stderr=subprocess.STDOUT)
    log.close()
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        if mock.poll() is not None:
            raise AssertionError(f"the mock exited; see {log_path}")
        with open(log_path, encoding="utf-8", errors="replace") as f:
            if "listening on" in f.read():
                return mock
        time.sleep(0.2)
    mock.terminate()
    raise AssertionError(f"the mock didn't start; see {log_path}")


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def own_addresses():
    """This PC's IPv4 addresses, as its own host name has them (no DNS: Windows and
    glibc answer their own name locally), with loopback and the unspecified one."""
    addresses = {"127.0.0.1", "0.0.0.0"}
    try:
        addresses.update(info[4][0] for info in
                         socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET))
    except OSError:
        pass
    return addresses


def network_check(game_text):
    """Whether the game's datagrams stayed on this PC, and it looked up no names."""
    peers = set(NET_PEER.findall(game_text))
    own = own_addresses()
    elsewhere = sorted(a for a in peers if a not in own and not a.startswith("127."))
    lookups = [l.split("] ", 4)[-1] for l in game_text.splitlines() if "net: DNS" in l]
    # any other address the log names: the mock's documentation addresses, said by it
    mentioned = set(re.findall(r"(?<![\d.])(\d{1,3}(?:\.\d{1,3}){3})(?![\d.])", game_text))
    others = sorted(mentioned - own - {PUBLIC, SETTING, "192.0.2.7"})
    print(f"  network: peers {sorted(peers) or '(none)'}; this PC {sorted(own)}; "
          f"DNS lookups {len(lookups)}; other addresses in the log {others or '(none)'}")
    if elsewhere:
        raise AssertionError(f"the game sent to or heard from {elsewhere}")
    if lookups:
        raise AssertionError(f"the game looked names up: {lookups[:3]}")


def requests(mock_text):
    # each line is "<time> <what>"
    return [l for l in mock_text.splitlines() if l.partition(" ")[2].startswith(REQUEST_MARKS)]


def run(name):
    s = SCENARIOS[name]
    game_log = os.path.join(OUT, f"port_mapping_{name}_game.log")
    mock_log = os.path.join(OUT, f"port_mapping_{name}_mock.log")
    if os.path.exists(game_log):
        os.remove(game_log)
    print(f"{name}: mock {' '.join(s['mock'])}; game {' '.join(s['game']) or '(no overrides)'}")
    mock = start_mock(mock_log, s["mock"])
    pid = None
    # what the mock logged by the end of each step
    phases = []
    try:
        launched = check("launch", "--fresh", "--", *GAME, *s["game"], f"--log_file={game_log}")
        pid = json.loads(launched)["pid"]
        if name == "guard":
            # Start ran before the harness answered; give a UDP leg time to show
            check("sleep 5s")
        else:
            check(f"wait port_mapping={s['start'][0].partition('=')[2]} timeout=30s")
        check("port_mapping_status", *s["start"])
        phases.append(("start", read(mock_log)))
        if MAP_LINE.search(phases[-1][1]):
            raise AssertionError("the mock mapped the port before the game went online")
        if "online" in s:
            quiet(ONLINE)
            check(f"wait port_mapping={s['online'][0].partition('=')[2]} timeout=30s")
            check("port_mapping_status", *s["online"])
            if "advertised" in s:
                # the address the game told players joining it (Rooms or not)
                check("rooms_status", f"advertised_ip={s['advertised'][0]}")
            phases.append(("online", read(mock_log)))
            quiet(LEAVE)
            check("rooms_status", "game_socket=false")
            check(f"wait port_mapping={s['left'][0].partition('=')[2]} timeout=30s")
            check("port_mapping_status", *s["left"])
            phases.append(("left online", read(mock_log)))
            if s.get("again"):
                quiet(AGAIN)
                check("wait port_mapping=mapped timeout=30s")
                check("port_mapping_status", *s["online"])
                phases.append(("online again", read(mock_log)))
    finally:
        if pid:
            ctl("quit", capture=True)
            wait_exit(pid)
        time.sleep(0.5)
        mock.terminate()
        mock.wait()
    mock_text, game_text = read(mock_log), read(game_log)
    phases.append(("quit", mock_text))
    seen = 0
    for phase, text in phases:
        lines = requests(text)
        print(f"  mock, {phase}: " + ("\n        ".join(lines[seen:]) if lines[seen:] else "(nothing)"))
        seen = len(lines)
    print("  game: " + "\n        ".join(l.split("] ", 4)[-1] for l in game_text.splitlines()
                                        if "port mapping" in l or "liveless: advertising" in l))
    maps, deletes = len(MAP_LINE.findall(mock_text)), len(DELETE_LINE.findall(mock_text))
    if "maps" in s and (maps, deletes) != (s["maps"], s["deletes"]):
        raise AssertionError(f"the mock mapped {maps} and deleted {deletes} times, not "
                             f"{s['maps']} and {s['deletes']}")
    if "online" in s and s["deletes"]:
        # each mapping deleted as the game left online, before quitting
        left = dict(phases)["left online"]
        if len(DELETE_LINE.findall(left)) != 1:
            raise AssertionError("leaving online didn't delete the mapping")
    at = 0
    for text in s.get("sequence", []):
        if text.startswith("!"):
            if text[1:] in mock_text:
                raise AssertionError(f"the mock has '{text[1:]}'")
            continue
        found = mock_text.find(text, at)
        if found < 0:
            raise AssertionError(f"the mock has no '{text.strip()}' after what came before")
        at = found + len(text)
    if name == "guard":
        if requests(mock_text):
            raise AssertionError("band3 sent the mock something under the guard")
        if "port mapping: skipped under the test harness" not in game_text:
            raise AssertionError("no 'skipped under the test harness' in the game's log")
    if "advertised" in s:
        line = f"liveless: advertising {s['advertised'][0]} ({s['advertised'][1]})"
        if line not in game_text:
            raise AssertionError(f"no '{line}' in the game's log")
    network_check(game_text)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("scenarios", nargs="*",
                        help="which to run (all by default): " + ", ".join(SCENARIOS))
    args = parser.parse_args()
    unknown = [name for name in args.scenarios if name not in SCENARIOS]
    if unknown:
        parser.error("no scenario " + ", ".join(unknown))
    os.makedirs(OUT, exist_ok=True)
    failed = []
    for name in args.scenarios or list(SCENARIOS):
        try:
            run(name)
            print(f"{name}: PASS")
        except AssertionError as e:
            print(f"{name}: FAIL: {e}")
            failed.append(name)
    print("FAIL: " + ", ".join(failed) if failed else "PASS: every scenario")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

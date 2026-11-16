"""discord_join_play: two band3s on this PC play a song together, joined through Discord.

Runs the Ask to Join procedure (tests/game/discord_join_host.b3t's header) in one
command, against the stand-in Discord (tools/fake_discord.py), never the real client:
the stand-in serving the accounts "host" and "joiner" (shown as Stagehand), the host
on harness port 21181 and the joiner on 21182 (fresh profiles, minimized and muted,
through band3ctl), each pointed at its account's IPC name (discord_test_ipc), both
at the main hub offline. Then the two scripts at once, while the runner has the
stand-in's Stagehand ask to join the host as soon as the host's activity offers a
join secret: the host accepts (going online), the stand-in hands the joiner the
host's secret, and the joiner goes online and joins. At the results it prints each
game's band score and fails unless they're the same, checks the stand-in saw the
invite and handed over the join, then quits both games and the stand-in, pass or
fail.

Both games have liveless_external_ip 127.0.0.1, the public address the host offers
in its secret; the joiner, sharing it, goes to the host's address on this PC's
network, as two games behind one router would.

  python tools/discord_join_play.py                 logs as out/discord_join_play_*.log
  python tools/discord_join_play.py --name run1     logs as out/run1_*.log
  python tools/discord_join_play.py --shots DIR     also saves the windows (overlays and
                                                    all) as the pop-ups show: the request,
                                                    a few through "Going online..." to
                                                    pick from, the joiner's notice

--shots restores both windows off every monitor (band3ctl window offscreen), as a
minimized window doesn't paint.

Nothing leaves the PC: the stand-in is on a named pipe and 127.0.0.1, the games look
up no host names under the harness (net_calls.cpp) and map no ports, and band3 under
the harness talks to no Discord but the one discord_test_ipc names.

Standard library only.
"""

import argparse
import json
import os
import subprocess
import sys
import threading
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(REPO, "out")
sys.path.insert(0, os.path.join(REPO, "tools"))
import fake_discord  # noqa: E402

CTL = [sys.executable, os.path.join(REPO, "tools", "band3ctl.py")]
HOST, JOINER = 21181, 21182
CONTROL = 21190
PREFIX = "band3-fake-discord-"
GAME = ["--liveless=true", "--discord_enabled=true", "--discord_join=true",
        "--liveless_external_ip=127.0.0.1", "--log_net_calls=true"]
# the scripts, by role; a wrapper can point them elsewhere
SCRIPTS = {
    "start": os.path.join("tests", "game", "liveless_main_hub.b3t"),
    "host": os.path.join("tests", "game", "discord_join_host.b3t"),
    "joiner": os.path.join("tests", "game", "discord_join_join.b3t"),
}


def ctl(port, *args):
    """band3ctl's command for the game on `port`."""
    return CTL + ["--port", str(port), *args]


def check(port, *args):
    """Runs a band3ctl command to the end; its output is shown as it goes."""
    if subprocess.run(ctl(port, *args), cwd=REPO).returncode:
        raise SystemExit(f"failed on {port}: {' '.join(args)}")


def launch(port, *args):
    """Launches a game and returns its process ID, from band3ctl's reply."""
    done = subprocess.run(ctl(port, "launch", *args), cwd=REPO, capture_output=True, text=True)
    print(done.stdout, end="", flush=True)
    if done.returncode:
        raise SystemExit(f"failed to launch on {port}: {done.stderr}")
    return json.loads(done.stdout.strip().splitlines()[-1])["pid"]


def run_both(host_args, joiner_args):
    """The host's and the joiner's commands at once; fails unless both pass."""
    host = subprocess.Popen(ctl(HOST, *host_args), cwd=REPO)
    joiner = subprocess.run(ctl(JOINER, *joiner_args), cwd=REPO).returncode
    if host.wait() or joiner:
        raise SystemExit(f"failed: host {host.returncode}, joiner {joiner}")


def query(port, command):
    """A harness command's reply, parsed; None if it failed."""
    out = subprocess.run(ctl(port, command), cwd=REPO, capture_output=True, text=True).stdout
    try:
        return json.loads(out)
    except ValueError:
        return None


def wait_for_fake(log_path, process, timeout_s=10):
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise SystemExit(f"the stand-in Discord exited; see {log_path}")
        with open(log_path, encoding="utf-8", errors="replace") as f:
            if "control on" in f.read():
                return
        time.sleep(0.2)
    raise SystemExit(f"the stand-in Discord didn't start; see {log_path}")


def ask_to_join(done, result):
    """Stagehand asks to join the host once the host's activity offers a join secret."""
    deadline = time.monotonic() + 240
    while not done.is_set() and time.monotonic() < deadline:
        host = fake_discord.control(CONTROL, "status")["accounts"]["host"]
        if host["secret"] and "ACTIVITY_JOIN_REQUEST" in host["subscriptions"]:
            reply = fake_discord.control(CONTROL, "request joiner host")
            print(f"Stagehand asks to join the host: {reply}", flush=True)
            result["request"] = reply
            return
        time.sleep(0.5)
    result["request"] = {"ok": False, "error": "the host's activity never offered a join"}


def take_shots(shots, pids, done):
    """Each game's window as the pop-ups show. The harness answers one command at a
    time, so a script's long waits would hold up asking the games; this goes by what
    the stand-in saw instead, and window shots, which need no harness."""
    def account(name):
        return fake_discord.control(CONTROL, "status")["accounts"][name]

    def until(check, timeout=240):
        deadline = time.monotonic() + timeout
        while not done.is_set() and time.monotonic() < deadline:
            if check():
                return True
            time.sleep(0.2)
        return False

    def shot(port, name):
        path = os.path.join(shots, f"{name}.png")
        subprocess.run(ctl(port, "window", "--pid", str(pids[port]), "shot", path), cwd=REPO,
                       capture_output=True)
        print(f"saved {path}", flush=True)

    # the request, which the host's script leaves up for 3 s
    if not until(lambda: account("host")["requests_from"]):
        return
    time.sleep(1.0)
    shot(HOST, "discord-join-request")
    # "Going online..." lasts as long as the game takes to go online: pictures
    # until the invite goes, to pick from
    n = 0
    while not done.is_set() and not account("host")["invited"] and n < 40:
        shot(HOST, f"discord-join-going-online-{n}")
        n += 1
    # the joiner's notice, up for 8 s once the stand-in hands it the join
    if until(lambda: account("joiner")["joins"]):
        time.sleep(1.0)
        shot(JOINER, "discord-join-joining")


def play(name, shots=None):
    log = lambda what: os.path.join(OUT, f"{name}_{what}.log")
    # pictures for others to see: without the frame-time overlay
    game = GAME + (["--debug_overlay=false"] if shots else [])
    pids = {
        HOST: launch(HOST, "--fresh", "--", *game, f"--discord_test_ipc={PREFIX}host",
                     "--username=host", f"--log_file={log('host')}"),
        JOINER: launch(JOINER, "--fresh", "--user-data", "out/test_user_data_b", "--", *game,
                       f"--discord_test_ipc={PREFIX}joiner", "--username=joiner",
                       "--liveless_port=9203", f"--log_file={log('joiner')}"),
    }
    print(f"band3 process IDs: host {pids[HOST]}, joiner {pids[JOINER]}", flush=True)
    if shots:
        os.makedirs(shots, exist_ok=True)
        for port in (HOST, JOINER):
            check(port, "window", "--pid", str(pids[port]), "offscreen")
    run_both(["run", SCRIPTS["start"]], ["run", SCRIPTS["start"]])

    done = threading.Event()
    result = {}
    helpers = [threading.Thread(target=ask_to_join, args=(done, result), daemon=True)]
    if shots:
        helpers.append(threading.Thread(target=take_shots, args=(shots, pids, done), daemon=True))
    for t in helpers:
        t.start()
    try:
        run_both(["run", SCRIPTS["host"]], ["run", SCRIPTS["joiner"]])
    finally:
        done.set()
        for t in helpers:
            t.join(10)
    if not result.get("request", {}).get("ok"):
        raise SystemExit(f"the join request didn't go: {result.get('request')}")

    host, joiner = query(HOST, "state")["state"], query(JOINER, "state")["state"]
    for who, s in (("host", host), ("joiner", joiner)):
        players = sum(m["exists"] for m in s["band"])
        print(f"{who}: {s['screen']}, {s['song']['shortname']}, {players} players, "
              f"band score {s['score']}")
    accounts = fake_discord.control(CONTROL, "status")["accounts"]
    print(f"stand-in: host invited {accounts['host']['invited']}, declined {accounts['host']['declined']}; "
          f"joiner was handed {accounts['joiner']['joins']}")
    if accounts["host"]["invited"] != [accounts["joiner"]["id"]] or len(accounts["joiner"]["joins"]) != 1:
        raise SystemExit("the stand-in didn't see one invite and one join")
    if host["score"] != joiner["score"] or host["score"] <= 0:
        raise SystemExit(f"band scores differ: host {host['score']}, joiner {joiner['score']}")
    print(f"PASS: band score {host['score']} on both")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--name", default="discord_join_play", help="the logs' prefix, under out/")
    parser.add_argument("--shots", help="a folder for pictures of the pop-ups as they show")
    args = parser.parse_args()
    os.makedirs(OUT, exist_ok=True)
    fake_log = os.path.join(OUT, f"{args.name}_discord.log")
    with open(fake_log, "w", encoding="utf-8") as f:
        fake = subprocess.Popen(
            [sys.executable, os.path.join(REPO, "tools", "fake_discord.py"), "--users",
             "host:Host,joiner:Stagehand", "--prefix", PREFIX, "--control", str(CONTROL)],
            cwd=REPO, stdout=f, stderr=subprocess.STDOUT)
    try:
        wait_for_fake(fake_log, fake)
        play(args.name, args.shots)
    finally:
        for port in (HOST, JOINER):
            subprocess.run(ctl(port, "quit"), cwd=REPO, capture_output=True)
        try:
            fake_discord.control(CONTROL, "quit", timeout=3)
        except OSError:
            pass
        try:
            fake.wait(5)
        except subprocess.TimeoutExpired:
            fake.kill()


if __name__ == "__main__":
    main()

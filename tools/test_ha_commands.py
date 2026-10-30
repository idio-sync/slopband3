"""LAUNCHES THE GAME: Home Assistant's commands to band3, through a fake broker.

python tools/test_ha_commands.py --port <own harness port>   (a harness test: it needs
the game built, and starts band3 minimized and muted through band3ctl, twice, so ask
before running it on a machine someone is using)

It starts tools/ha_fake_broker.py on free 127.0.0.1 ports, leaves a retained "pause"
and "mute ON" on the broker as a mistaken automation would, then starts band3 on a
fresh test profile (out/test_user_data_ha_commands) with

  --ha_mqtt_host=127.0.0.1 --ha_mqtt_port=<broker> --ha_commands_quit=true

and sends commands as Home Assistant would (band3/<id>/<key>/set, never retained),
checking what band3 does and what its Last command sensor says:

  - it subscribes to band3/<id>/+/set; the command entities' configs are retained;
    the retained pause and mute are ignored (and logged once), so nothing pauses or mutes
  - in the menus: Pause and Resume say "no song playing"; Pick song says "open the
    Music Library first"; Force venue Arena is taken "from the next song"
  - in the Music Library: Pick song by a shortname no song has says so; by title (once
    the game's song list is saved) and by shortname it highlights 20th Century Boy, which
    the next green then starts, so the highlight really moved
  - in the song: the venue is an arena; Volume 30 cuts the mix's peak (the harness's
    audio.peak, as test runs are muted) and Mute silences it; Pause sent ten times in a
    second pauses once (RB3's pause menu, screenshot) and stays paused; Resume resumes;
    a Pause from Home Assistant is resumed by Start on the instrument; a player's own
    pause is resumed by Home Assistant; band3's pause menu (Escape, if the harness can
    type it) keeps its pause from Home Assistant's Resume
  - back in the library: Pause says "no song playing" again
  - Quit band3 closes the game, and status goes offline
  - a second start with --ha_commands=false: no subscription, the command entities'
    configs emptied, and a command sent does nothing

band3's logs go to out/<name>.log and out/<name>_off.log, the broker's events to
out/<name>_broker.log (--name, test_ha_commands by default). Exits 0 when every check
passes, 1 otherwise; band3 is killed and the broker stopped either way.

Standard library only.
"""

import argparse
import datetime
import json
import os
import subprocess
import sys
import time

import band3ctl
import ha_fake_broker
import test_home_assistant as tha

REPO = band3ctl.REPO
OUT = os.path.join(REPO, "out")

COMMAND_ENTITIES = {"pause": "button", "resume": "button", "song_select": "text",
                    "venue_select": "select", "volume": "number", "mute": "switch",
                    "last_command": "sensor", "quit": "button"}

# from the main hub to the Music Library, as tests/game/render_song.b3t goes
TO_LIBRARY = """
set autoplay true
# Play Now, Quickplay, Choose Songs
press green
sleep 1500ms
press green
sleep 1500ms
press green until screen=song_select_screen timeout=30s
sleep 2s
"""

# from boot.b3t's welcome hint to the main hub
TO_HUB = """
wait screen=hint_rb3_welcome_screen timeout=30s
sleep 1s
press green until screen=manage_band_screen timeout=30s
sleep 1s
press red until screen=main_hub_screen timeout=30s
sleep 1s
"""

# the highlighted song, started: Guitar, Expert
START_HIGHLIGHTED = """
press green until screen=part_difficulty_screen timeout=30s
sleep 1500ms
press green
sleep 500ms
press green
wait in_game timeout=60s
"""


def pc_id(name):
    """src/Net/ha_entities.cpp's PcId: lower-case ASCII letters and digits kept, every
    other byte '_'."""
    if not name:
        return "pc"
    out = []
    for byte in name.encode("utf-8"):
        c = chr(byte)
        out.append(c.lower() if byte < 128 and c.isalnum() else "_")
    return "".join(out)


def launch(args, broker, log_path, *extra):
    command = tha.band3ctl_command(
        "--port", str(args.port), "launch", "--fresh", "--exe", args.exe,
        "--user-data", args.user_data, "--",
        "--ha_mqtt_host=127.0.0.1", f"--ha_mqtt_port={broker.mqtt_port}",
        f"--log_file={log_path}", *extra)
    print(" ".join(command), flush=True)
    launched = subprocess.run(command, capture_output=True, text=True, cwd=REPO)
    if launched.returncode != 0:
        return None, (launched.stdout + launched.stderr).strip()
    try:
        return json.loads(launched.stdout.strip().splitlines()[-1])["pid"], ""
    except (ValueError, KeyError, IndexError):
        return None, launched.stdout.strip()


def log_lines(log_path, needle):
    try:
        with open(log_path, encoding="utf-8", errors="replace") as f:
            return [line.rstrip() for line in f if needle in line]
    except OSError:
        return []


def wait_until(condition, timeout_s):
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        if condition():
            return True
        time.sleep(0.1)
    return condition()


class Rig:
    """The broker, the game's <id> and its harness connection, and the checks."""

    def __init__(self, broker, id_, conn, checks, log_path):
        self.broker, self.id, self.conn, self.checks = broker, id_, conn, checks
        self.log_path = log_path

    def topic(self, entity):
        return f"band3/{self.id}/{entity}"

    def latest(self, entity):
        return self.broker.latest(self.topic(entity))

    def send(self, key, payload):
        return self.broker.send(self.topic(f"{key}/set"), payload)

    def command(self, key, payload, expected, timeout=10):
        """Sends a command and checks Last command comes to `expected` (a string, or a
        tuple of acceptable ones)."""
        wanted = (expected,) if isinstance(expected, str) else expected
        self.send(key, payload)
        got = self.broker.wait_for(lambda: self.latest("last_command") in wanted
                                   and self.latest("last_command"), timeout)
        self.checks.check(f"{key} {payload!r}: Last command says {' or '.join(wanted)}",
                          bool(got), f"it says {self.latest('last_command')!r}")
        return got or self.latest("last_command")

    def state(self):
        return tha.game_state(self.conn)

    def paused(self):
        return self.state().get("paused") is True

    def wait_paused(self, paused, timeout=10):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.paused() == paused:
                return True
            time.sleep(0.1)
        return False

    def peak(self, seconds=2.0):
        """The loudest the game's mix got over `seconds` (the harness's audio.peak, the
        last block's, sampled every 50 ms)."""
        loudest = 0.0
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            audio = self.state().get("audio") or {}
            loudest = max(loudest, float(audio.get("peak", 0.0)))
            time.sleep(0.05)
        return loudest

    def run(self, text, name):
        tha.script(self.conn, text, name, self.checks)


def check_setup(rig, id_guess):
    broker, checks, id_ = rig.broker, rig.checks, rig.id
    subscribed = broker.wait_for(lambda: [s for s in broker.subscribes()], 20)
    checks.check(f"band3 subscribes to band3/{id_}/+/set and nothing else",
                 bool(subscribed) and subscribed[0].filters == [f"band3/{id_}/+/set"],
                 str(subscribed))
    topics = {entity: f"homeassistant/{component}/band3_{id_}/{entity}/config"
              for entity, component in COMMAND_ENTITIES.items()}
    broker.wait_for(lambda: all(broker.retained(t) for t in topics.values()), 20)
    for entity, topic in topics.items():
        text = broker.retained(topic)
        try:
            config = json.loads(text or "")
        except ValueError:
            config = {}
        ok = config.get("unique_id") == f"band3_{id_}_{entity}"
        if entity != "last_command":
            ok = ok and config.get("command_topic") == f"band3/{id_}/{entity}/set"
        checks.check(f"{entity}'s config is retained with its command topic", ok, str(text))
    for entity, value in (("volume", "100"), ("mute", "OFF"), ("venue_select", "Game's pick")):
        checks.check(f"{entity} starts as {value}",
                     broker.wait_for(lambda: rig.latest(entity) == value, 10),
                     repr(rig.latest(entity)))

    if id_ != id_guess:
        print(f"     the PC's id is {id_}, not {id_guess}: the retained-command check is "
              "skipped", flush=True)
        return
    time.sleep(3)
    retained_lines = log_lines(rig.log_path, "ignored a retained command on")
    checks.check("the retained pause and mute are ignored and logged once each",
                 len([l for l in retained_lines if "/pause/set" in l]) == 1
                 and len([l for l in retained_lines if "/mute/set" in l]) == 1,
                 "\n".join(retained_lines) or "no such log line")
    checks.check("nothing was muted", rig.latest("mute") == "OFF"
                 and not (rig.state().get("audio") or {}).get("muted"), repr(rig.latest("mute")))
    checks.check("Last command is still empty", not rig.latest("last_command"),
                 repr(rig.latest("last_command")))


def in_menus(rig):
    rig.command("pause", "PRESS", "pause: no song playing")
    rig.command("resume", "PRESS", "resume: no song playing")
    rig.command("song_select", "20thcenturyboy", "song_select: open the Music Library first")
    rig.command("venue_select", "Arena", "venue_select: Arena from the next song")
    rig.checks.check("venue_select's state is Arena",
                     rig.broker.wait_for(lambda: rig.latest("venue_select") == "Arena", 5),
                     repr(rig.latest("venue_select")))
    rig.command("volume", "loud", "volume: expected a number, 0-100")


def in_library(rig):
    rig.command("song_select", "no_such_song_xyz", 'song_select: no song called "no_such_song_xyz"')
    # by title, once the game's song list is saved (it's looked at every 30 s)
    deadline = time.monotonic() + 45
    said = None
    while time.monotonic() < deadline:
        rig.send("song_select", "20th Century Boy")
        said = rig.broker.wait_for(
            lambda: (rig.latest("last_command") or "").startswith("song_select: picked")
            and rig.latest("last_command"), 3)
        if said:
            break
        time.sleep(2)
    rig.checks.check("Pick song by title highlights 20th Century Boy",
                     said == "song_select: picked 20thcenturyboy",
                     f"it says {rig.latest('last_command')!r}")
    rig.command("song_select", "20thcenturyboy", "song_select: picked 20thcenturyboy")
    rig.checks.check("song_select's state is what was asked",
                     rig.broker.wait_for(lambda: rig.latest("song_select") == "20thcenturyboy", 5),
                     repr(rig.latest("song_select")))
    rig.run(START_HIGHLIGHTED, "start the highlighted song")
    song = rig.state().get("song", {})
    rig.checks.check("the song started is the one picked",
                     song.get("shortname") == "20thcenturyboy", json.dumps(song))


def in_song(rig, args):
    checks = rig.checks
    venue = rig.broker.wait_for(lambda: rig.latest("venue"), 10) or ""
    checks.check("the venue is an arena", "arena" in venue.lower(), repr(venue))

    # volume: test runs are muted (audio_mute), so the mix's peak before the SDK is read
    time.sleep(3)
    loud = rig.peak()
    checks.check("the song's mix has sound at 100 %", loud > 0.01, f"peak {loud}")
    rig.command("volume", "30", "volume: 30 %")
    checks.check("volume's state is 30", rig.broker.wait_for(lambda: rig.latest("volume") == "30", 5),
                 repr(rig.latest("volume")))
    quiet = rig.peak()
    # 30 % is a gain of 0.09
    checks.check("volume 30 cuts the mix's peak", quiet < loud * 0.25,
                 f"peak {quiet} at 30 %, {loud} at 100 %")
    rig.command("mute", "ON", "mute: muted")
    silent = rig.peak(1.0)
    checks.check("mute silences the mix", silent < 1e-6, f"peak {silent}")
    rig.command("mute", "OFF", "mute: unmuted")
    rig.command("volume", "100", "volume: 100 %")
    checks.check("the mix is back after unmuting", rig.peak() > loud * 0.5, "")

    # Pause, ten times in a second
    for _ in range(10):
        rig.send("pause", "PRESS")
        time.sleep(0.1)
    rig.broker.wait_for(lambda: rig.latest("last_command") in ("pause: done",
                                                                "pause: already paused"), 10)
    checks.check("ten Pauses pause the song", rig.wait_paused(True),
                 f"Last command {rig.latest('last_command')!r}")
    checks.check("paused turns ON", rig.broker.wait_for(lambda: rig.latest("paused") == "ON", 5),
                 repr(rig.latest("paused")))
    pause_lines = log_lines(rig.log_path, "Song: paused")
    time.sleep(2)
    checks.check("and it stays paused: no second press opened or closed a menu",
                 rig.paused() and len(log_lines(rig.log_path, "Song: resumed")) == 0
                 and len(log_lines(rig.log_path, "Song: paused")) == len(pause_lines),
                 f"paused {rig.paused()}")
    rig.conn.command(f"screenshot {args.name}_paused")
    rig.command("resume", "PRESS", "resume: done")
    checks.check("Resume resumes the song", rig.wait_paused(False))

    # paused by Home Assistant, resumed by Start on the instrument
    time.sleep(2)
    rig.command("pause", "PRESS", "pause: done")
    rig.run("sleep 500ms\npress start\nsleep 1s", "Start on the instrument")
    checks.check("Start on the instrument resumes Home Assistant's pause", rig.wait_paused(False),
                 f"paused {rig.paused()}")

    # a player's own pause, resumed by Home Assistant
    time.sleep(2)
    rig.run("press start\nsleep 1s", "a player pauses")
    checks.require("the player's Start paused the song", rig.wait_paused(True))
    said = rig.command("resume", "PRESS", ("resume: done", "resume: nothing resumed it: press Start"),
                       timeout=15)
    checks.check("Resume resumes a player's own pause", said == "resume: done" and
                 rig.wait_paused(False), f"Last command {said!r}, paused {rig.paused()}")
    if rig.paused():
        rig.run("press start\nsleep 1s", "resume by hand")

    # band3's pause menu keeps its pause from Home Assistant's Resume
    time.sleep(2)
    typed = rig.conn.command("type {esc}")
    if not typed.get("ok", True) or not rig.wait_paused(True, 5):
        print("     skipped: the harness's {esc} didn't open band3's pause menu", flush=True)
    else:
        rig.command("resume", "PRESS", "resume: close band3's pause menu first")
        time.sleep(1)
        checks.check("band3's pause menu keeps the song paused", rig.paused())
        # Escape closes it, read while it draws, which a minimized window doesn't; a
        # harness press or click wouldn't do, as they reach RB3's menu underneath, past
        # the menu's hold on the controllers.
        closed_before = len(log_lines(rig.log_path, "Pause menu: closed"))
        window = band3ctl.GameWindow(args.pid)
        window.offscreen()
        time.sleep(1)
        rig.conn.command("type {esc}")
        closed = wait_until(
            lambda: len(log_lines(rig.log_path, "Pause menu: closed")) > closed_before, 5)
        window.minimize()
        checks.check("band3's pause menu closes with Escape", closed)
        checks.check("and resumes the song it paused (SongPause, shared with Home Assistant)",
                     rig.wait_paused(False), f"paused {rig.paused()}")

    # back to the library through the song's own pause menu
    time.sleep(1)
    rig.run(tha.PAUSE + tha.LEAVE_SONG, "back to the music library")
    rig.command("pause", "PRESS", "pause: no song playing")


def commands_on(args, broker, checks, log_path):
    id_guess = pc_id(os.environ.get("COMPUTERNAME") or os.environ.get("HOSTNAME") or "")
    # left on the broker by a mistaken automation: must never fire
    broker.send(f"band3/{id_guess}/pause/set", "PRESS", retain=True)
    broker.send(f"band3/{id_guess}/mute/set", "ON", retain=True)

    pid, error = launch(args, broker, log_path, "--ha_commands_quit=true")
    args.pid = pid
    checks.require("band3 starts under the harness", pid is not None, error)
    connected = broker.wait_for(lambda: [c for c in broker.connects() if c.return_code == 0], 60)
    checks.require("band3 connects to the broker", connected, str(broker.connects()))
    id_ = connected[0].will_topic.split("/")[1]
    print(f"     id {id_}", flush=True)

    conn = band3ctl.connect(args.port, wait_s=10)
    rig = Rig(broker, id_, conn, checks, log_path)
    try:
        check_setup(rig, id_guess)
        with open(os.path.join(REPO, "tests", "game", "boot.b3t"), encoding="utf-8") as f:
            rig.run(f.read(), "boot")
        rig.run(TO_HUB, "to the main hub")
        in_menus(rig)
        rig.run(TO_LIBRARY, "to the music library")
        in_library(rig)
        in_song(rig, args)
    finally:
        conn.close()

    rig.send("quit", "PRESS")
    tha.wait_for_exit(pid, 30)
    exited = not band3ctl_alive(pid)
    checks.check("Quit band3 closes the game", exited)
    if exited:
        args.pid = None
    checks.check("status goes offline", broker.wait_for(
        lambda: broker.retained(f"band3/{id_}/status") == "offline", 15),
        repr(broker.retained(f"band3/{id_}/status")))
    return id_


def commands_off(args, broker, checks, log_path, id_):
    subscribes_before = len(broker.subscribes())
    connects_before = len(broker.connects())
    pid, error = launch(args, broker, log_path, "--ha_commands=false")
    args.pid = pid
    checks.require("band3 starts again with ha_commands=false", pid is not None, error)
    checks.require("it connects", broker.wait_for(
        lambda: len([c for c in broker.connects()[connects_before:] if c.return_code == 0]), 60))
    broker.wait_for(lambda: broker.retained(f"band3/{id_}/status") == "online", 20)
    time.sleep(3)
    checks.check("it subscribes to nothing", len(broker.subscribes()) == subscribes_before,
                 str(broker.subscribes()[subscribes_before:]))
    for entity, component in COMMAND_ENTITIES.items():
        topic = f"homeassistant/{component}/band3_{id_}/{entity}/config"
        checks.check(f"{entity}'s config is emptied", broker.retained(topic) is None,
                     repr(broker.retained(topic)))
    before = len(broker.publishes(f"band3/{id_}/last_command"))
    checks.check("a command goes to no one", broker.send(f"band3/{id_}/pause/set", "PRESS") == 0)
    time.sleep(1)
    checks.check("and nothing answers", len(broker.publishes(f"band3/{id_}/last_command")) == before)
    tha.kill(pid)
    tha.wait_for_exit(pid)
    args.pid = None


def band3ctl_alive(pid):
    if os.name != "nt":
        try:
            os.kill(pid, 0)
            return True
        except OSError:
            return False
    out = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/NH"], capture_output=True, text=True)
    return str(pid) in out.stdout


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", default=band3ctl.DEFAULT_EXE)
    parser.add_argument("--port", type=int, default=band3ctl.DEFAULT_PORT, help="the harness port")
    parser.add_argument("--user-data", default=os.path.join(OUT, "test_user_data_ha_commands"),
                        help="the test profile, emptied first")
    parser.add_argument("--name", default="test_ha_commands", help="the logs' names, under out/")
    args = parser.parse_args(argv)

    if not os.path.isfile(args.exe):
        sys.exit(f"no band3 at {args.exe}")
    try:
        band3ctl.Connection(args.port).close()
        sys.exit(f"a band3 already answers on harness port {args.port}; quit it or pick --port")
    except OSError:
        pass
    os.makedirs(OUT, exist_ok=True)
    log_path = os.path.join(OUT, f"{args.name}.log")
    # band3 appends, and the checks count lines of this run alone
    for stale in (log_path, os.path.join(OUT, f"{args.name}_off.log")):
        if os.path.exists(stale):
            os.remove(stale)
    broker_log = open(os.path.join(OUT, f"{args.name}_broker.log"), "w", encoding="utf-8")

    def log(line):
        stamp = datetime.datetime.now().strftime("%H:%M:%S.%f")[:-3]
        broker_log.write(f"{stamp} {line}\n")
        broker_log.flush()

    broker = ha_fake_broker.FakeBroker(webhook_port=None, log=log).start()
    print(f"fake broker on 127.0.0.1:{broker.mqtt_port}", flush=True)
    checks = tha.Checks()
    args.pid = None
    id_ = None
    try:
        id_ = commands_on(args, broker, checks, log_path)
        commands_off(args, broker, checks, os.path.join(OUT, f"{args.name}_off.log"), id_)
    except tha.Failed:
        pass
    except OSError as e:
        checks.check("the harness answers", False, str(e))
    finally:
        if args.pid:
            tha.kill(args.pid)
            tha.wait_for_exit(args.pid)
        broker.stop()
        broker_log.close()

    if checks.failed:
        print(f"FAIL {len(checks.failed)} of the checks")
        print(f"band3's ha: log lines ({log_path}):")
        for line in tha.ha_log_lines(log_path):
            print(f"  {line}")
        print(f"every broker event: {os.path.join(OUT, args.name + '_broker.log')}")
        return 1
    print("PASS Home Assistant's commands drive band3 through the fake broker")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

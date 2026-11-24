"""Probe venues in an already running band3 (left at song select, 20th Century Boy highlighted).

usage: camsession.py <venue> <tag> [--port N] [--shots N] [--interval MS] [--force a.shot,b.shot]
       [--cur DTA] [--wait S]
Plays the venue (autoplay), polls the active camera shot over /execute (print_debug "CUR <name>"
in the game's log), takes screenshots cp-<tag>-NNN, then returns to song select.
--force: force each named shot in turn instead (screenshot ~1.2 s after each).
Log lines are read from the running game's log (--log).
"""
import argparse
import os
import sys
import threading
import time
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import venue_tour as vt  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("venue")
ap.add_argument("tag")
ap.add_argument("--port", type=int, default=21251)
ap.add_argument("--shots", type=int, default=230)
ap.add_argument("--interval", type=int, default=700)
ap.add_argument("--force", default="")
ap.add_argument("--wait", type=int, default=8)
ap.add_argument("--poll", type=float, default=0.25)
ap.add_argument("--cur", default="")
ap.add_argument("--no-return", action="store_true")
ap.add_argument("--speed", default="1")
ap.add_argument("--multi", action="store_true")
ap.add_argument("--fdelay", type=int, default=1200)
ap.add_argument("--min-play", type=float, default=0, help="stay in the song at least this many s before returning")
a = ap.parse_args()
HTTP = a.port + 1
runs = os.path.join(HERE, "runs")

V = f"{{{{world_panel loaded_dir}} find {a.venue}}}"
CUR = ('{do ($s {$banddirector get cur_shot}) '
       '{if_else $s {print_debug {sprint "CUR " {$s name}}} {print_debug "CUR none"}}}')
if a.cur:
    CUR = a.cur.replace("VENUE", V)


def execute(script):
    url = f"http://127.0.0.1:{HTTP}/execute?script=" + urllib.parse.quote(script)
    try:
        urllib.request.urlopen(url, timeout=10).read()
    except Exception as e:  # noqa: BLE001
        print("execute failed", e)


stop = threading.Event()


def poll():
    while not stop.is_set():
        execute(f'{{print_debug "TAG {a.tag}"}}')
        execute(CUR)
        time.sleep(a.poll)


def run(text, timeout=1800):
    b3t = os.path.join(runs, f"{a.tag}.b3t")
    open(b3t, "w").write(text)
    rc, out = vt.ctl(a.port, "run", b3t, timeout=timeout)
    return rc == 0 and "PASS" in out, out


ok, out = run(f"""set song_speed {a.speed}
set forced_venue {a.venue}
press green until screen=part_difficulty_screen timeout=30s
sleep 1500ms
press green
sleep 500ms
press green
wait in_game timeout=90s
sleep {a.wait}s
""")
print("start", ok, out[-200:], flush=True)
t_start = time.time()
if not ok:
    raise SystemExit(1)
t = threading.Thread(target=poll, daemon=True)
t.start()
try:
    if a.force:
        names = open(a.force[1:]).read().split() if a.force.startswith("@") else a.force.split(",")
        for k, name in enumerate(names):
            execute(f"{{do ($v {{$banddirector camera_source}}) "
                    f"{{if_else $v {{do ($s {{$v find {name} 0}}) "
                    f"{{if_else $s {{do {{print_debug {{sprint \"FORCE {name} \" {{$s get flags}}}}}} "
                    f"{{$banddirector force_shot {name}}}}} {{print_debug \"FORCE missing {name}\"}}}}}} "
                    f"{{print_debug \"FORCE novenue\"}}}}}}")
            if a.multi:
                run(f"sleep 500ms\nscreenshot native cp-{a.tag}-{k:03d}a\nsleep 1300ms\n"
                    f"screenshot native cp-{a.tag}-{k:03d}b\nsleep 1500ms\nscreenshot native cp-{a.tag}-{k:03d}c\n")
            else:
                run(f"sleep {a.fdelay}ms\nscreenshot native cp-{a.tag}-{k:03d}\n")
    else:
        lines = []
        for k in range(a.shots):
            lines.append(f"screenshot native cp-{a.tag}-{k:03d}")
            lines.append(f"sleep {a.interval}ms")
        ok, out = run("\n".join(lines) + "\n")
        print("sample", ok, out[-200:], flush=True)
finally:
    stop.set()
    time.sleep(0.6)
if a.min_play and time.time() - t_start < a.min_play:
    time.sleep(a.min_play - (time.time() - t_start))
if not a.no_return:
    ok, out = run("""press start
wait paused timeout=10s
sleep 1s
press down
press down
press down
press down
sleep 333ms
press green
sleep 500ms
press green until screen=song_select_screen timeout=60s
sleep 1s
""")
    print("back", ok, out[-200:], flush=True)

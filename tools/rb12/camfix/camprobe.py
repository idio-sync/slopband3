"""Play one venue for a whole song, logging the active camera shot (4 Hz) and taking screenshots.

usage: camprobe.py <venue> <tag> [--ud DIR] [--port N] [--shots N] [--force a.shot,b.shot]
Log: camfix/runs/<tag>.log ("print_debug: CUR <shot>" lines, timestamped); screenshots
cp-<tag>-NNN.png in the exe's screenshots folder; camfix/runs/<tag>.tsv maps each screenshot
to the shot active when it was taken.
--force: instead of sampling, force each named shot in turn (screenshot ~1.2 s after each).
"""
import os as _os
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_REPO = _os.path.abspath(_os.path.join(_HERE, '..', '..', '..'))
_PROBE = _os.environ.get('RB12_PROBE', _os.path.join(_REPO, 'out', 'rb12_probe'))
_EXTRACT = _os.environ.get('RB12_EXTRACT', '')  # extract root with x_rb1, x_rb2, x_rb3
import argparse
import os
import sys
import threading
import time
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import venue_tour as vt  # noqa: E402

SHOTS = _os.path.join(_REPO, 'out', 'build', 'win-amd64-release', 'screenshots')

ap = argparse.ArgumentParser()
ap.add_argument("venue")
ap.add_argument("tag")
ap.add_argument("--ud", default=os.path.join(HERE, "ud"))
ap.add_argument("--port", type=int, default=21251)
ap.add_argument("--shots", type=int, default=230)
ap.add_argument("--force", default="")
ap.add_argument("--wait", type=int, default=20)
ap.add_argument("--poll", type=float, default=0.5)
ap.add_argument("--cur", default="")
a = ap.parse_args()
vt.UD = a.ud
vt.TO_SONG_SELECT = vt.TO_SONG_SELECT.replace("press green until screen=song_select_screen timeout=30s", "press green until screen=song_select_screen timeout=300s")
HTTP = a.port + 1
runs = os.path.join(HERE, "runs")
os.makedirs(runs, exist_ok=True)
vt.EXTRA.extend(["--http_enabled=true", f"--http_port={HTTP}", "--http_allow_scripts=true"])

V = f"{{{{world_panel loaded_dir}} find {a.venue}}}"
CUR = (f"{{do ($v {V}) ($s {{$v current_shot}}) "
       f"{{if_else $s {{print_debug {{sprint \"CUR \" {{$s name}}}}}} {{print_debug \"CUR none\"}}}}}}")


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
        execute(CUR)
        time.sleep(a.poll)


pid = vt.launch(a.port, os.path.join(runs, f"{a.tag}.log"))
rows = []
try:
    b3t = os.path.join(runs, f"{a.tag}.b3t")
    open(b3t, "w").write(vt.TO_SONG_SELECT + f"""set forced_venue {a.venue}
press green until screen=part_difficulty_screen timeout=30s
sleep 1500ms
press green
sleep 500ms
press green
wait in_game timeout=90s
sleep {a.wait}s
""")
    rc0, out0 = vt.ctl(a.port, "run", b3t)
    open(os.path.join(runs, f"{a.tag}.ctl.txt"), "w").write(out0)
    print(rc0, out0[-300:], flush=True)
    if rc0 != 0 or "PASS" not in out0:
        raise SystemExit("navigation failed")
    t = threading.Thread(target=poll, daemon=True)
    t.start()
    if a.force:
        for k, name in enumerate(a.force.split(",")):
            execute(f"{{do ($v {V}) ($s {{$v find {name} 0}}) "
                    f"{{if_else $s {{do {{print_debug {{sprint \"FORCE {name} \" {{$s get flags}}}}}} {{$v force_shot $s}}}} "
                    f"{{print_debug \"FORCE missing {name}\"}}}}}}")
            open(b3t, "w").write(f"sleep 1200ms\nscreenshot native cp-{a.tag}-{k:03d}\n")
            vt.ctl(a.port, "run", b3t)
            rows.append((k, time.time(), name))
    else:
        lines = []
        for k in range(a.shots):
            lines.append(f"screenshot native cp-{a.tag}-{k:03d}")
            lines.append("sleep 700ms")
        open(b3t, "w").write("\n".join(lines) + "\nstate\n")
        print(vt.ctl(a.port, "run", b3t, timeout=1800)[1][-300:], flush=True)
finally:
    stop.set()
    time.sleep(0.5)
    vt.stop(pid)
with open(os.path.join(runs, f"{a.tag}.tsv"), "w") as f:
    for r in rows:
        f.write("\t".join(str(x) for x in r) + "\n")
print("done", a.tag)

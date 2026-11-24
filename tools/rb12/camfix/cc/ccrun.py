"""Run a list of camera jobs in one band3 (own port/profile), relaunching it when a job fails.

usage: ccrun.py <port> <profile dir> <jobs file> <name>
jobs file lines:  F|M|V <forced venue> <tag> [list file]
  F = forced single-frame pass at song_speed 0.3 (camsession --force)
  M = forced 3-frame pass at song_speed 0.75 (camsession --multi)
  V = natural song at speed 1, 215 frames every 700 ms
After each job the frames cp-<tag>-* are scored (cc/scores/<tag>.tsv: frame, mtime, flat, dark),
kept as small JPEGs (cc/shots/<tag>/) and the 5.7 MB originals deleted (disk).
Progress: cc/<name>.status (one line per job). Game log: camfix/runs/<name>_<n>.log
"""
import os
import subprocess
import sys
import time

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
CAMFIX = os.path.dirname(HERE)
sys.path.insert(0, CAMFIX)
import camscan  # noqa: E402

port, ud, jobs_file, name = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
status = open(os.path.join(HERE, f"{name}.status"), "a", buffering=1)
os.makedirs(os.path.join(HERE, "scores"), exist_ok=True)


def log(msg):
    status.write(time.strftime("%H:%M:%S ") + msg + "\n")


import threading
_inactive = threading.Event()


def active():
    out = subprocess.run(["query", "user"], capture_output=True, text=True).stdout
    return any(" Active " in l for l in out.splitlines() if l.startswith(">"))


def _watch():
    bad = 0
    while True:
        if active():
            bad = 0
        else:
            bad += 1
            if bad >= 2:   # two readings 10 s apart: a real disconnect, not a query hiccup
                _inactive.set()
        time.sleep(10)


threading.Thread(target=_watch, daemon=True).start()


def wait_active():
    while not active():
        time.sleep(30)


def alive(pid):
    out = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/NH"], capture_output=True, text=True).stdout
    return "band3.exe" in out


def stop(pid):
    if pid and alive(pid):
        subprocess.run(["taskkill", "/PID", str(pid), "/F"], capture_output=True)
        time.sleep(3)


launch_no = 0


def launch():
    global launch_no
    launch_no += 1
    wait_active()
    lg = f"{name}_{time.strftime('%d%H%M%S')}.log"
    env = dict(os.environ, CAMPORT=port, CAMUD=ud)
    t = time.time()
    p = subprocess.run([sys.executable, os.path.join(CAMFIX, "nav_debug.py"), lg], env=env, cwd=CAMFIX,
                       capture_output=True, text=True, timeout=1800)
    pid = int(open(os.path.join(CAMFIX, "runs", f"nav{port}.pid")).read())
    ok = "PASS" in p.stdout
    log(f"launch {launch_no} pid {pid} {'ok' if ok else 'FAIL'} {time.time() - t:.0f}s log {lg}")
    return pid, ok, os.path.join(CAMFIX, "runs", lg)


def post(tag):
    src = camscan.SHOTS
    dst = os.path.join(HERE, "shots", tag)
    import shutil
    shutil.rmtree(dst, ignore_errors=True)
    os.makedirs(dst, exist_ok=True)
    files = sorted(f for f in os.listdir(src) if f.startswith(f"cp-{tag}-") and f.endswith(".png"))
    with open(os.path.join(HERE, "scores", f"{tag}.tsv"), "w") as out:
        for f in files:
            p = os.path.join(src, f)
            mt = os.path.getmtime(p)
            fl, dk = camscan.score(p)
            fr = f[len(tag) + 4:-4]
            out.write(f"{fr}\t{mt:.3f}\t{fl:.4f}\t{dk:.4f}\n")
            j = os.path.join(dst, fr + ".jpg")
            Image.open(p).convert("RGB").resize((480, 270), Image.BILINEAR).save(j, quality=85)
            os.utime(j, (mt, mt))
            os.remove(p)
    return len(files)


def run_job(kind, venue, tag, lst):
    args = [sys.executable, os.path.join(CAMFIX, "camsession.py"), venue, tag, "--port", port]
    if kind == "F":
        args += ["--wait", "1", "--speed", "0.3", "--min-play", "40", "--force", "@" + lst]
    elif kind == "M":
        args += ["--wait", "1", "--speed", "0.75", "--multi", "--force", "@" + lst]
    else:
        args += ["--shots", "215", "--speed", "1"]
    p = subprocess.run(args, cwd=CAMFIX, capture_output=True, text=True, timeout=2400)
    out = p.stdout
    start = "start True" in out
    back = "back True" in out
    return start, back, out


jobs = [l.split() for l in open(jobs_file) if l.strip() and not l.startswith("#")]
pid, ok, gamelog = launch()
for job in jobs:
    kind, venue, tag = job[:3]
    lst = os.path.join(HERE, job[3]) if len(job) > 3 else ""
    for attempt in range(4):
        if not ok or not alive(pid):
            stop(pid)
            pid, ok, gamelog = launch()
            if not ok:
                continue
        if not active():
            log("session not active: waiting")
            wait_active()
            log("session active again")
        _inactive.clear()
        t = time.time()
        try:
            start, back, out = run_job(kind, venue, tag, lst)
        except subprocess.TimeoutExpired:
            start, back, out = False, False, "timeout"
        n = post(tag)
        disc = _inactive.is_set()
        good = start and back and alive(pid) and not disc
        log(f"{kind} {venue} {tag} frames {n} start {start} back {back} {time.time() - t:.0f}s "
            f"log {os.path.basename(gamelog)}" + (" DISC" if disc else "") + ("" if good else " RETRY"))
        if good:
            break
        if not (start and back and alive(pid)):
            ok = False
    else:
        log(f"{kind} {venue} {tag} GAVE UP")
stop(pid)
log("done")

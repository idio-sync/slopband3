#!/usr/bin/env python3
"""Summarize band3's performance log (the perf_log setting).

    python3 tools/perf_log_summary.py [log.csv | logs folder]

With no argument, reads the newest logs/perf-*.csv beside the installed game
(~/Games/band3/logs) or in ./logs. Prints what ran (the log's # lines), the
session's totals split by screen, the worst seconds, how dropped frames line up
with the GPU's clock and load, the CPU's busiest core and threads, and, from
the -frames.csv beside it, what the frames around each dropped one were doing.
"""

import csv
import glob
import os
import statistics
import sys
from collections import Counter, defaultdict


def newest_log(arg):
    if arg and os.path.isfile(arg):
        return arg
    folders = [arg] if arg else [os.path.expanduser("~/Games/band3/logs"), "logs"]
    logs = []
    for f in folders:
        logs += [p for p in glob.glob(os.path.join(f, "perf-*.csv")) if not p.endswith("-frames.csv")]
    if not logs:
        sys.exit("no perf-*.csv found in " + ", ".join(folders))
    return max(logs, key=os.path.getmtime)


def num(row, key, default=0.0):
    try:
        return float(row.get(key) or "")
    except ValueError:
        return default


def pct(v, p):
    if not v:
        return 0.0
    v = sorted(v)
    return v[min(len(v) - 1, max(0, int(round(p * (len(v) - 1)))))]


def read(path):
    context, lines = [], []
    with open(path, newline="") as f:
        for line in f:
            # a log cut off by a crash or power loss ends in NUL padding
            line = line.replace("\0", "")
            if not line.strip():
                continue
            if line.startswith("#"):
                context.append(line[1:].strip())
            else:
                lines.append(line)
    # a partly written last row has too few fields
    return context, [r for r in csv.DictReader(lines) if None not in r.values()]


def mean(rows, key):
    v = [num(r, key, -1) for r in rows]
    v = [x for x in v if x >= 0]
    return statistics.mean(v) if v else -1


def main():
    path = newest_log(sys.argv[1] if len(sys.argv) > 1 else None)
    context, rows = read(path)
    print(f"== {path}")
    for c in context:
        if not c.startswith("band3.toml:") or "hidden_characters" not in c:
            print("  " + c)
    if not rows:
        print("no seconds logged")
        return
    print()

    # totals by screen (a song's game_screen is what matters most)
    by_screen = defaultdict(list)
    for r in rows:
        by_screen[(r["screen"] or "?") + (" (in song)" if r["in_song"] == "1" else "")].append(r)
    print(f"{'screen':34} {'secs':>5} {'fps':>5} {'game':>5} {'rep/s':>6} {'skip/s':>6} "
          f"{'g_long':>6} {'late':>5} {'gpu%':>5} {'MHz':>5} {'cpu%':>5} {'core%':>5}")
    for screen, rs in sorted(by_screen.items(), key=lambda kv: -len(kv[1])):
        secs = len(rs)
        shown = sum(num(r, "shown") for r in rs)
        print(f"{screen[:34]:34} {secs:5d} {shown / secs:5.1f} "
              f"{sum(num(r, 'game_frames') for r in rs) / secs:5.1f} "
              f"{sum(num(r, 'repeats') for r in rs) / secs:6.2f} "
              f"{sum(num(r, 'skipped') for r in rs) / secs:6.2f} "
              f"{sum(num(r, 'game_long') for r in rs):6.0f} {sum(num(r, 'cap_late') for r in rs):5.0f} "
              f"{mean(rs, 'gpu_busy_avg'):5.0f} {mean(rs, 'gpu_mhz_avg'):5.0f} "
              f"{mean(rs, 'sys_cpu'):5.0f} {mean(rs, 'core_max'):5.0f}")
    print()

    r0 = rows[len(rows) // 2]
    print(f"window draws {r0['draw_w']}x{r0['draw_h']}, display {r0['display_hz']} Hz, "
          f"cap {r0['cap_mode']} {r0['cap_hz']}, renderer {r0['renderer']}, "
          f"GPU perf level {r0['perf_level']}, battery {r0['bat_status']}")
    paint = [num(r, "paint_p50") for r in rows if num(r, "paints") > 0]
    print(f"paint interval p50 over seconds: {statistics.median(paint) if paint else 0:.2f} ms "
          f"(16.67 = every refresh at 60 Hz; 33.3 = the compositor shows every other)")
    print()

    # what the bad seconds have in common
    bad = [r for r in rows if num(r, "repeats") + num(r, "skipped") > 0 or num(r, "game_long") > 0]
    good = [r for r in rows if r not in bad]
    print(f"{len(bad)} of {len(rows)} seconds dropped or repeated a frame or ran the game long")
    if bad and good:
        print(f"{'':22} {'bad':>8} {'good':>8}")
        for key, label in [("gpu_busy_avg", "GPU busy %"), ("gpu_mhz_avg", "GPU MHz"),
                           ("gpu_mhz_min", "GPU MHz min"), ("gpu_p50", "GPU ms p50"),
                           ("gpu_max", "GPU ms max"), ("worker_max", "worker ms max"),
                           ("record_max", "record ms max"), ("game_max", "game frame max"),
                           ("game_p99", "game frame p99"), ("cap_wait_ms", "cap wait ms"),
                           ("capture_max", "capture ms max"), ("publish_p50", "publish ms p50"),
                           ("latency_p50", "latency ms p50"), ("paint_max", "paint ms max"),
                           ("proc_cpu", "band3 CPU %core"), ("core_max", "busiest core %"),
                           ("cpu_mhz_avg", "CPU MHz avg"), ("gpu_w", "APU W"),
                           ("gpu_temp", "APU C")]:
            print(f"{label:22} {mean(bad, key):8.1f} {mean(good, key):8.1f}")
        print()

    worst = sorted(rows, key=lambda r: -(num(r, "repeats") + num(r, "skipped") + num(r, "game_long")))[:12]
    print("worst seconds:")
    print(f"{'t_s':>7} {'clock':8} {'screen':20} rep skp glong game_max gpu_max wrk_max paint_max "
          f"gpu% MHz  core%  threads")
    for r in worst:
        if num(r, "repeats") + num(r, "skipped") + num(r, "game_long") == 0:
            break
        print(f"{num(r, 't_s'):7.1f} {r['clock']:8} {r['screen'][:20]:20} {num(r, 'repeats'):3.0f} "
              f"{num(r, 'skipped'):3.0f} {num(r, 'game_long'):5.0f} {num(r, 'game_max'):8.1f} "
              f"{num(r, 'gpu_max'):7.1f} {num(r, 'worker_max'):7.1f} {num(r, 'paint_max'):9.1f} "
              f"{num(r, 'gpu_busy_avg'):4.0f} {num(r, 'gpu_mhz_avg'):4.0f} {num(r, 'core_max'):5.0f}  "
              f"{r['top_threads']}")
    print()

    # threads over the whole log
    threads = defaultdict(list)
    for r in rows:
        for t in filter(None, r["top_threads"].split(";")):
            name, _, v = t.rpartition("=")
            threads[name].append(float(v))
    print("busiest threads (% of one core, mean over seconds they showed / max):")
    for name, v in sorted(threads.items(), key=lambda kv: -sum(kv[1]))[:8]:
        print(f"  {name:24} {statistics.mean(v):5.0f} / {max(v):4.0f}  ({len(v)} s)")
    print()

    frames_path = path[:-4] + "-frames.csv"
    if os.path.exists(frames_path):
        frames(frames_path, rows)


def frames(path, rows):
    # each second's screen, to tell a song's repeats from the menus' and loading's
    screen_at = {int(num(r, "t_s") + 0.5): (r["screen"] or "?", r["in_song"] == "1") for r in rows}

    def screen_of(t_ms):
        return screen_at.get(int(t_ms / 1000) + 1, ("?", False))

    with open(path, newline="") as f:
        ev = list(csv.DictReader(f))
    print(f"== {path}: {len(ev)} events from the bad seconds")
    paints = [e for e in ev if e["type"] == "paint" and e["kind"] == "native"]
    fr = [e for e in ev if e["type"] == "frame"]
    game = [e for e in ev if e["type"] == "game"]
    by_kind = defaultdict(list)
    for e in fr:
        by_kind[e["kind"]].append(e)
    print(f"{'kind':8} {'n':>5} {'taken':>6} {'worker':>7} {'record':>7} {'gpu':>6} {'gpu p95':>7} "
          f"{'publish':>7} {'pub p95':>7}")
    for k, es in by_kind.items():
        g = [num(e, "gpu_ms") for e in es if num(e, "gpu_ms", -1) >= 0]
        p = [num(e, "publish_ms") for e in es if num(e, "publish_ms", -1) >= 0]
        print(f"{k:8} {len(es):5d} {pct([num(e, 'taken_ms') for e in es], .5):6.2f} "
              f"{pct([num(e, 'worker_ms') for e in es], .5):7.2f} "
              f"{pct([num(e, 'record_ms') for e in es], .5):7.2f} {pct(g, .5):6.2f} {pct(g, .95):7.2f} "
              f"{pct(p, .5):7.2f} {pct(p, .95):7.2f}")
    gi = [num(e, "interval_ms") for e in game if num(e, "interval_ms") > 0]
    if gi:
        print(f"game frame intervals: p50 {pct(gi, .5):.2f} p95 {pct(gi, .95):.2f} max {max(gi):.2f} ms; "
              f"over 25 ms: {sum(1 for x in gi if x > 25)}")

    # each repeat: the frame that should have been shown, and why it was late
    print()
    print("per repeated/skipped paint: the newest frame published before it and the game's last interval")
    causes = defaultdict(Counter)
    drops = [i for i, e in enumerate(ev) if e["type"] == "paint" and e["kind"] == "native"
             and (e["repeat"] == "1" or num(e, "skipped") > 0)]
    # a song's first
    drops.sort(key=lambda i: (not screen_of(num(ev[i], "t_ms"))[1], i))
    shown = 0
    for i in drops:
        e = ev[i]
        t = num(e, "t_ms")
        screen, in_song = screen_of(t)
        prev_frames = [x for x in ev[max(0, i - 40):i] if x["type"] == "frame"]
        prev_game = [x for x in ev[max(0, i - 40):i] if x["type"] == "game"]
        f = prev_frames[-1] if prev_frames else None
        g = prev_game[-1] if prev_game else None
        gint = num(g, "interval_ms") if g else 0
        if gint > 25:
            cause = "game frame long"
        elif f and num(f, "gpu_ms") > 14:
            cause = "GPU slow"
        elif f and num(f, "worker_ms") > 10:
            cause = "worker slow"
        elif f and num(f, "taken_ms") > 6:
            cause = "worker took it late"
        elif num(e, "interval_ms") > 20:
            cause = "paint late (compositor)"
        else:
            cause = "other"
        causes["in song" if in_song else "menus/loading"][cause] += 1
        if shown < 30:
            shown += 1
            what = "repeat" if e["repeat"] == "1" else f"skip {e['skipped']}"
            fs = (f"last frame {f['frame']} {f['kind']} taken {f['taken_ms']} worker {f['worker_ms']} "
                  f"gpu {f['gpu_ms']} publish {f['publish_ms']} at {num(f, 't_ms'):.1f}") if f else "no frame"
            print(f"  {t / 1000:8.1f}s {screen[:18]:18} {what:7} paint gap {e['interval_ms']:>6}  game {gint:5.1f}  {fs}  -> {cause}")
    print()
    for where, c in causes.items():
        print(f"likely causes, {where} (rough):", ", ".join(f"{k} {v}" for k, v in c.most_common()))


if __name__ == "__main__":
    main()

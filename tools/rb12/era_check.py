"""Check venue_era and the imported forced_venue groups in game (band3 test harness).

usage: era_check.py <out dir> [--port N]
One launch (venue_tour's): per case, set the settings, play 20th Century Boy on
autoplay until it's in game, record the venue and a screenshot, back to the list.
Prints: case, venue the game state reports. band3's log says what venue_era replaced.
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import venue_tour as vt  # noqa: E402

CASES = [  # (label, forced_venue, venue_era)
    ("era_rb1_1", "false", "rb1"), ("era_rb1_2", "false", "rb1"), ("era_rb1_3", "false", "rb1"),
    ("era_mixed_1", "false", "mixed"), ("era_mixed_2", "false", "mixed"),
    ("era_mixed_3", "false", "mixed"), ("era_mixed_4", "false", "mixed"),
    ("era_rb3", "false", "rb3"),
    ("forced_theater", "theater", "mixed"), ("forced_rb2", "rb2", "mixed"),
]

ONE = """set forced_venue {forced}
set venue_era {era}
press green until screen=part_difficulty_screen timeout=30s
sleep 1500ms
press green
sleep 500ms
press green
wait in_game timeout=90s
sleep 20s
screenshot native era-{label}
state
press start
wait paused timeout=10s
sleep 1s
press down
press down
press down
press down
sleep 333ms
press green
sleep 500ms
press green until screen=song_select_screen timeout=30s
sleep 1s
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--port", type=int, default=21187)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    pid = vt.launch(a.port, os.path.join(a.out, "era.log"))
    try:
        first = True
        for label, forced, era in CASES:
            b3t = os.path.join(a.out, "current.b3t")
            open(b3t, "w").write((vt.TO_SONG_SELECT if first else "")
                                 + ONE.format(label=label, forced=forced, era=era))
            first = False
            rc, out = vt.ctl(a.port, "run", b3t)
            venue = ""
            for line in out.splitlines():
                if '"venue"' in line and line.startswith("{"):
                    try:
                        venue = json.loads(line)["state"]["venue"]
                    except Exception:  # noqa: BLE001
                        pass
            ok = rc == 0 and "PASS" in out
            print(f"{label}\t{forced}\t{era}\t{venue}\t{'ok' if ok else 'FAIL ' + out.strip()[-200:]}",
                  flush=True)
            if not ok:
                break
    finally:
        vt.stop(pid)


if __name__ == "__main__":
    main()

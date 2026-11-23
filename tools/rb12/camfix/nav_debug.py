"""Launch band3 (port CAMPORT, default 21251; http port+1 with scripts) on CAMUD (default camfix/ud)
and leave it at song select. usage: nav_debug.py <log name>"""
import os as _os
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_REPO = _os.path.abspath(_os.path.join(_HERE, '..', '..', '..'))
_PROBE = _os.environ.get('RB12_PROBE', _os.path.join(_REPO, 'out', 'rb12_probe'))
_EXTRACT = _os.environ.get('RB12_EXTRACT', '')  # extract root with x_rb1, x_rb2, x_rb3
import os
import sys

sys.path.insert(0, _os.path.join(_HERE, '..'))
import venue_tour as vt  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
P = int(os.environ.get("CAMPORT", "21251"))
vt.UD = os.environ.get("CAMUD", os.path.join(HERE, "ud"))
vt.EXTRA.extend(["--http_enabled=true", f"--http_port={P + 1}", "--http_allow_scripts=true"])
log = sys.argv[1] if len(sys.argv) > 1 else "nav.log"
pid = vt.launch(P, os.path.join(HERE, "runs", log))
open(os.path.join(HERE, "runs", f"nav{P}.pid"), "w").write(str(pid))
s = vt.TO_SONG_SELECT.split("press green until screen=song_select_screen")[0]
b3t = os.path.join(HERE, "runs", f"nav{P}.b3t")
open(b3t, "w").write(s + "press green until screen=song_select_screen timeout=900s\n"
                     "sleep 1s\npress down\npress down\nsleep 500ms\n")
print(pid, vt.ctl(P, "run", b3t, timeout=1200)[1][-300:])

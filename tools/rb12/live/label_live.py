"""Play one venue, run a DTA script over HTTP mid-song, screenshot before and after."""
import os as _os
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_REPO = _os.path.abspath(_os.path.join(_HERE, '..', '..', '..'))
_PROBE = _os.environ.get('RB12_PROBE', _os.path.join(_REPO, 'out', 'rb12_probe'))
_EXTRACT = _os.environ.get('RB12_EXTRACT', '')  # extract root with x_rb1, x_rb2, x_rb3
import json
import os
import subprocess
import sys
import time
import urllib.parse
import urllib.request

sys.path.insert(0, _os.path.join(_HERE, '..'))
import venue_tour as vt  # noqa: E402

PORT, HTTP = 21187, 21188
venue, script, tag = sys.argv[1], sys.argv[2], sys.argv[3]
out = _os.path.join(_PROBE, 'tour/polish1/live')
os.makedirs(out, exist_ok=True)
vt.EXTRA.extend(["--http_enabled=true", f"--http_port={HTTP}", "--http_allow_scripts=true"])
pid = vt.launch(PORT, os.path.join(out, f"{tag}.log"))
try:
    b3t = os.path.join(out, "a.b3t")
    open(b3t, "w").write(vt.TO_SONG_SELECT + f"""set forced_venue {venue}
press green until screen=part_difficulty_screen timeout=30s
sleep 1500ms
press green
sleep 500ms
press green
wait in_game timeout=90s
sleep 20s
screenshot native {tag}-before
""")
    print(vt.ctl(PORT, "run", b3t)[1][-300:])
    for one in script.split("|||"):
        url = f"http://127.0.0.1:{HTTP}/execute?script=" + urllib.parse.quote(one)
        try:
            print(urllib.request.urlopen(url, timeout=20).read()[:500])
        except Exception as e:  # noqa: BLE001
            print("execute failed", e)
        time.sleep(1)
    for k in range(3):
        open(b3t, "w").write(f"sleep 6s\nscreenshot native {tag}-after{k}\n")
        print(vt.ctl(PORT, "run", b3t)[1][-120:])
finally:
    vt.stop(pid)

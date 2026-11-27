from venue_lab import *
import subprocess

port = int(sys.argv[1])
profile, pid, *ids = sys.argv[2:]
conn = Connection(port, timeout=120)
try:
    run(conn, "wait screen=splash_screen timeout=45s")
    run(conn, "press start until screen=main_hub_screen timeout=45s")
    run(conn, "sleep 2s")
    subprocess.run([sys.executable, "-B", str(REPO / "tools/band3ctl.py"), "--port", str(port),
                    "window", "offscreen", "--pid", pid], check=True)
    run(conn, "press green")
    run(conn, "sleep 1s")
    run(conn, "press green")
    run(conn, "sleep 2s")
    data = json.loads((WORK / profile / "band3_characters.json").read_text(encoding="utf-8"))
    want = {name if name.startswith("prefab_") else "prefab_bl_" + name for name in ids}
    names = [char["name"] for char in data["characters"] if char["name"] not in want]
    run(conn, "set hidden_characters " + ";".join(names))
    run(conn, "sleep 2s")
    run(conn, "screenshot bl_revised_hub")
    run(conn, "state")
finally:
    conn.close()

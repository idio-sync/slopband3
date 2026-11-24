"""Drive just the Lita test profiles on their dedicated harness ports."""
import argparse
import json
import shutil
import sys

from bl_paths import REPO, WORK
SHOTS = REPO / "out" / "build" / "win-amd64-release" / "screenshots"
sys.path.insert(0, str(REPO / "tools"))
from band3ctl import Connection


def run(conn, command):
    response = conn.command(command)
    if command == "state" or not response.get("ok"):
        print(command, response, flush=True)
    else:
        print(command[:70], flush=True)
    if not response.get("ok"):
        raise RuntimeError(response.get("error"))
    return response


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--prefab", default="prefab_bl_lita")
    parser.add_argument("port", type=int)
    parser.add_argument("profile")
    parser.add_argument("actions", nargs="+")
    args = parser.parse_args()
    conn = Connection(args.port, timeout=150)
    try:
        for action in args.actions:
            if action == "hide":
                data = json.loads((WORK / args.profile / "band3_characters.json").read_text(encoding="utf-8"))
                names = [char["name"] for char in data["characters"]
                         if char["source"] != "stock" and char["name"] != args.prefab]
                run(conn, "set hidden_characters " + ";".join(names))
            elif action.startswith(("screenshot ", "capture ")):
                run(conn, action)
                _, name = action.split(" ", 1)
                output = WORK / "captures"
                output.mkdir(exist_ok=True)
                for shot in SHOTS.glob(name + ".*"):
                    if shot.suffix in {".png", ".cap"}:
                        shutil.copy2(shot, output / shot.name)
            else:
                run(conn, action)
    finally:
        conn.close()


if __name__ == "__main__":
    main()

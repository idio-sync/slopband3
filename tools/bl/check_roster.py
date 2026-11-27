"""Run the roster's Band3 deformation and cloth checks in separate processes."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys

from build_roster import CAST, CUSTOM, OUT, REPO


def check(character, physics):
    prefab = character.prefab
    gen = CUSTOM / "gen"
    path = gen / (prefab + ".milo_xbox")
    common = ["--gender", character.gender]
    if physics:
        if not (OUT / "build" / character.id / (prefab + ".hair.json")).is_file():
            return
        where = OUT / "clothsim_revised" / character.id
        options = [str(path), *common, "--out", str(where), "--clips", "2", "--inst", "guitar,drum"]
        tool = Path(__file__).with_name("roster_clothsim.py")
    else:
        where = OUT / "ghcheck_revised" / character.id
        options = [character.id, "--milo", str(path), *common, "--out", str(where),
                   "--quick", "--no-render", "--write-poses", "0", "--lengths", "sidecar"]
        tool = REPO / "tools/ghcheck/check.py"
    where.mkdir(parents=True, exist_ok=True)
    with (where / "run.log").open("w", encoding="utf8") as stream:
        result = subprocess.run([sys.executable, "-B", "-u", str(tool), *options],
                                stdout=stream, stderr=subprocess.STDOUT)
    print(character.id, tool.name, result.returncode, flush=True)
    return result.returncode


if __name__ == "__main__":
    physics = "--physics" in sys.argv
    queue = [c for c in CAST if len(sys.argv) == (2 if physics else 1) or c.id in sys.argv]
    with ThreadPoolExecutor(max_workers=2) as pool:
        outcomes = list(pool.map(lambda c: check(c, physics), queue))
    sys.exit(any(outcomes))

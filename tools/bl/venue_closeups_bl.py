"""Use the shared venue close-up tool with Brütal Legend defaults."""
import sys

from bl_paths import REPO, WORK

sys.path.insert(0, str(REPO / "tools" / "ghvenue"))
from venue_closeups import main


if __name__ == "__main__":
    sys.argv[1:1] = [
        "--prefab-prefix", "prefab_bl_",
        "--gen", str(WORK / "roster/dropin/game/char/main/custom/characters/gen"),
        "--replay", str(WORK / "native_view_replay.exe"),
    ]
    main()

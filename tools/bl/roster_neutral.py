"""Produce neutral-light body and face views from the actual Band3 geometry."""
import json
import subprocess
from pathlib import Path
import sys

import numpy as np

from bl_paths import REPO, WORK

TOOLS = REPO / "tools/ghvenue"
sys.path.insert(0, str(TOOLS))
import venue_closeups as vc


def generate(report_path):
    report = json.loads(report_path.read_text(encoding="utf-8"))
    milo_index = json.loads(report_path.with_name("milo_index.json").read_text(encoding="utf-8"))["meshes"]
    for key, character in report.items():
        label, name, prefab = key.split("/")
        if name.startswith(("blqa_", "blfinal_", "blmotion_")) and name.split("_", 1)[1] != prefab.removeprefix("prefab_bl_"):
            continue
        if name.startswith("bl_revised_a") and prefab != "prefab_bl_lars":
            continue
        frame_dir = report_path.parent / label
        out = frame_dir / (name + "_" + prefab)
        captured = json.loads((frame_dir / (name + ".draws.json")).read_text(encoding="utf8"))
        indexes = {m["draw"] for m in character["meshes"]}
        points = np.concatenate([np.asarray(d["world"], float).reshape((-1, 3)) for d in captured["draws"]
                                 if d["index"] in indexes and d["world"]])
        low, high = np.percentile(points, [1, 99], axis=0)
        center = (low + high) * .5
        upper = character["shots"]["upper"]
        direction = vc.unit(np.asarray(upper["eye"]) - upper["at"])
        instance = vc.identify(captured, milo_index).get(character["owner"])
        if instance:
            joints = vc.joints(instance)
            if {"L-upperArm", "R-upperArm"} <= joints.keys():
                lateral = vc.unit(joints["R-upperArm"] - joints["L-upperArm"])
                direction = vc.turn(np.cross([0, 0, 1], lateral), 10, 5)
        eye = vc.look_camera(center, np.linalg.norm(high - low) * .48, direction, 43, 1)
        def shot(kind, eye, at, fov):
            vec = lambda values: ",".join(f"{v:.4f}" for v in values)
            target = str(out) + "_" + kind + "_neutral.png"
            if Path(target).is_file():
                return
            subprocess.run([str(WORK / "native_view_replay.exe"), character["capture"],
                            target, "--size", "560x560", "--no-light", "--no-post", "--only-skinned",
                            "--look", vec(eye), vec(at), "--fov", str(fov)], check=True,
                           stdout=subprocess.DEVNULL)
        shot("front", eye, center, 43)
        face = character["shots"]["face"]
        shot("face", face["eye"], face["at"], face["fov"])


if __name__ == "__main__":
    for name in sys.argv[1:]:
        generate(Path(name))

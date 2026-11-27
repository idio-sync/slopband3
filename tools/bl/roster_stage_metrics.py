"""Summarize deformation and actual strand transforms in the captured roster."""
import json
from pathlib import Path
import sys

import numpy as np

from bl_paths import REPO, WORK

sys.path.insert(0, str(REPO / "tools/ghvenue"))
import venue_closeups as vc


def main(report_path):
    report = json.loads(report_path.read_text(encoding="utf-8"))
    result = {}
    for key, matched in report.items():
        label, name, prefab = key.split("/")
        character = prefab.removeprefix("prefab_bl_")
        if name.startswith(("blqa_", "blfinal_", "blmotion_")) and name.split("_", 1)[1] != character:
            continue
        if name.startswith("bl_revised_a") and character != "lars":
            continue
        dump_path = report_path.parent / label / (name + ".draws.json")
        entry = {"max_edge_ratio": matched["meshes"][0]["stretch_max"],
                 "edges_over_3x": sum(m["edges_over_3x"] for m in matched["meshes"]),
                 "meshes": len(matched["meshes"]), "strands": {}}
        spec_path = WORK / "roster/build" / character / (prefab + ".hair.json")
        if spec_path.is_file():
            dump = json.loads(dump_path.read_text(encoding="utf-8"))
            index_path = report_path.parent / "milo_index.json"
            idx = json.loads(index_path.read_text(encoding="utf-8"))
            if "meshes" in idx:
                idx = idx["meshes"]
            chars = vc.identify(dump, idx)
            if matched["owner"] in chars:
                from venue_cloth import bone_skins
                skins = bone_skins(chars[matched["owner"]])
                spec = json.loads(spec_path.read_text(encoding="utf-8"))
                for strand in spec["strands"]:
                    name0 = vc.bone_name(strand["root"])
                    name1 = vc.bone_name(strand["parent"])
                    if name0 not in skins or name1 not in skins:
                        continue
                    a, b = skins[name0][:3, :3], skins[name1][:3, :3]
                    a /= np.linalg.norm(a, axis=1, keepdims=True)
                    b /= np.linalg.norm(b, axis=1, keepdims=True)
                    angle = np.degrees(np.arccos(np.clip((np.trace(a @ b.T) - 1) * .5, -1, 1)))
                    entry["strands"][strand["root"]] = round(float(angle), 2)
        result[key] = entry
    target = report_path.with_name("roster_stage_checks.json")
    target.write_text(json.dumps(result, indent=2), encoding="utf8")
    print(target)


if __name__ == "__main__":
    main(Path(sys.argv[1]))

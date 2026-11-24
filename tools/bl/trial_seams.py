import json
from types import SimpleNamespace
import sys
import numpy as np

from bl_paths import REPO, WORK
from roster_seams import smooth, TARGETS

root = WORK / "roster/live"
r = json.loads((root / "report.json").read_text())
i = json.loads((root / "milo_index.json").read_text())["meshes"]
sys.path.insert(0, str(REPO / "tools/ghcheck"))
from character import Character
for key in ("fourth/blqa_doviculus/prefab_bl_doviculus", "third/blqa_drowned_ophelia/prefab_bl_drowned_ophelia"):
    lab, name, prefab = key.split("/")
    dump = json.loads((root / lab / (name + ".draws.json")).read_text())
    d = Character(str(root.parent / "dropin/game/char/main/custom/characters/gen" / (prefab + ".milo_xbox")))
    for metric in r[key]["meshes"]:
        nm = metric["mesh"]
        if int(nm.split("_")[-1].split(".")[0]) not in TARGETS[prefab.removeprefix("prefab_bl_")]:
            continue
        draw = next(x for x in dump["draws"] if x["index"] == metric["draw"])
        m = next(q for q in i if q["prefab"] == prefab and q["mesh"] == nm)
        f = np.array(next(m.faces for m in d.meshes if m.name == nm))
        p = np.asarray(draw["rest"])
        influence = np.array(draw["influences"])
        transforms = np.asarray(draw["bone_matrices"]).reshape((-1,4,4))
        p4 = np.column_stack([p, np.ones(len(p))])
        e = np.vstack((f[:, [0, 1]], f[:, [1, 2]], f[:, [0, 2]]))
        base = np.linalg.norm(p[e[:, 0]] - p[e[:, 1]], axis=1)
        print(nm, len(p), len(f))
        for radius in (0,.28,.55,.9):
            part = SimpleNamespace(positions=p, joints=influence[:,:4].astype(int), weights=influence[:,4:].copy(), faces=f)
            if radius:
                smooth(part,len(transforms),radius)
            w = np.einsum("vi,vijk,vj->vk",part.weights,transforms[part.joints],p4)[:,:3]
            if not radius: print("match", np.abs(w-np.asarray(draw["world"])).max())
            ratios = np.linalg.norm(w[e[:, 0]] - w[e[:, 1]], axis=1) / np.maximum(base,1e-6)
            ratios = ratios[base>.015] / np.median(ratios[base>.015])
            print(radius, np.round(np.percentile(ratios,[95,99,100]),2), int((ratios>3).sum()))

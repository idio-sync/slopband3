import json
from pathlib import Path
from build_roster import CAST, CUSTOM, OUT
from hairphys import read_hair
import milo

print("character, baseline, revised, flagged % before and after, live physics objects")
for c in CAST:
    original = OUT / "ghcheck_original" / c.id / "result.json"
    revised = OUT / "ghcheck_revised" / c.id / c.id / "result.json"
    a = json.loads(original.read_text())["score"]
    b = json.loads(revised.read_text())["score"]
    path = CUSTOM / "gen" / (c.prefab + ".milo_xbox")
    d = milo.MiloDir(str(path))
    hair = d.names("CharHair")
    collides = d.names("CharCollide")
    strands = sum(len(read_hair(milo.Reader(d.data[n], d.e))["strands"]) for n in hair)
    assert {path.with_suffix(""), path.with_suffix(".lengths")} <= set(path.parent.iterdir())
    print(f"{c.id:18s} {a['score']:8.2f} -> {b['score']:8.2f} "
          f"{a['flagged_area_pct_ever']:6.2f}% -> {b['flagged_area_pct_ever']:6.2f}%, "
          f"{len(hair)} controllers / {strands} strands / {len(collides)} collision objects")

"""venue_build7 = venue_build6 with the club/arena host files whose shotfix.DISABLE entry is new.

usage: build7.py <venue ...>
Rebuilds each venue's host file exactly as buildall.py does (graft.graft_host, which applies
shotfix.DISABLE) into a scratch game dir, then copies venue_build6 -> venue_build7 (if missing)
and replaces only those host files. Prints sha256 of each.
"""
import hashlib
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PROBE = os.environ.get("RB12_PROBE", os.path.abspath(os.path.join(HERE, "..", "..", "..", "..", "out", "rb12_probe")))
sys.path.insert(0, os.path.abspath(os.path.join(HERE, "..", "..")))
import crowd  # noqa: E402
import graft  # noqa: E402

X3 = os.path.join(os.environ.get("RB12_EXTRACT", ""), "x_rb3")
B6 = os.path.join(PROBE, "venue_build6", "game")
B7 = os.path.join(PROBE, "venue_build7", "game")
SCR = os.path.join(HERE, "b7scratch", "game")
VEN = dict(l.split() for l in open(os.path.join(HERE, "venues.tsv")) if l.strip())

if not os.path.isdir(B7):
    shutil.copytree(B6, B7)
for venue in sys.argv[1:]:
    host_name = VEN[venue]
    name, g = venue.rsplit("_", 1)
    cls = next(c for c in ("small_club", "big_club", "arena") if venue.startswith(c))
    host = os.path.join(X3, "world", "venue", cls, host_name, "gen", f"{host_name}.milo_xbox")
    set_rel = f"{g}/{cls}/{name}/gen/{name}.milo_xbox"
    bank_rel = f"{g}/{cls}/gen/{cls}_bank.milo_xbox"
    rename = crowd.bank_names(os.path.join(B6, "world", "venue", bank_rel))
    if cls == "arena":
        graft.graft_host(host, SCR, venue, [set_rel, bank_rel], keep_groups=("arena_geom.grp", "stage_geom.grp"),
                         keep_meshes=("crowd_floor.mesh",), rename=rename)
    else:
        graft.graft_host(host, SCR, venue, [set_rel, f"{g}/{cls}/gen/{cls}_geom.milo_xbox", bank_rel],
                         rename=rename)
    rel = os.path.join("world", "venue", cls, venue, "gen", f"{venue}.milo_xbox")
    new, old = open(os.path.join(SCR, rel), "rb").read(), open(os.path.join(B6, rel), "rb").read()
    shutil.copyfile(os.path.join(SCR, rel), os.path.join(B7, rel))
    print(f"{rel}\t{hashlib.sha256(new).hexdigest()}\tlen {len(new)} vs b6 {len(old)}")

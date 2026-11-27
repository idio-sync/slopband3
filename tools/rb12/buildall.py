"""Build every RB1/RB2 small club, big club and arena graft into a game folder (from scratch).

usage: buildall.py <extract root with x_rb1, x_rb2, x_rb3> <game dir>
Steps (the recipe that played all 77 venues on 2026-11-19):
  1. copy x_rbN/world/{small_club,big_club,arena,shared} to <game>/world/venue/rbN/
  2. strip classes RB3 can't load from every old file (labelpass.DROP), and hide the
     arena shells' bounding_box_* layout groups; then lightmats.fix_file on each: every set
     gets the materials its meshes and spotlights name from the old parent scene's shell and
     lighting files, black additive materials draw nothing, and flares without a usable
     material go; BandLabels name their font (labelfix.py), and their fonts go to
     ui/resource/fonts converted to RB3's class (labelfonts.py); the hosts' own band-name signs
     are hidden (graft.py) and band3 gives the old ones the band's name
     (src/Hooks/imported_venue_labels.cpp)
  3. per venue: drop the set's '../<class>.milo' parent reference, then copy an RB3 host
     (the remaster of the same venue, else <class>_01) to world/venue/<class>/<name>_rbN/
     with every base Mesh hidden and the old files attached as subdirs:
       clubs:  set + old <class>_geom shell
       arenas: set only, keeping RB3's arena_geom.grp / stage_geom.grp / crowd_floor
Prints a TSV: venue, host, hidden meshes, skipped, status.
"""
import glob
import os
import re
import shutil
import sys
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import crowd  # noqa: E402
import dropobjs  # noqa: E402
import graft  # noqa: E402
import hidegroups  # noqa: E402
import labelfix  # noqa: E402
import labelfonts  # noqa: E402
import lightmats  # noqa: E402
import miloinfo  # noqa: E402
from labelpass import DROP, PARENTS  # noqa: E402  (labelpass has no side effects on import? see below)

root, game = sys.argv[1:3]
venue_root = os.path.join(game, "world", "venue")
for g in ("rb1", "rb2"):
    dropobjs.learn_revs(glob.glob(os.path.join(root, f"x_{g}", "world", "**", "*.milo_xbox"), recursive=True))

# 1-2: old trees
for g in ("rb1", "rb2"):
    src = os.path.join(root, f"x_{g}", "world")
    dst = os.path.join(venue_root, g)
    sources = {}
    for sub in ("small_club", "big_club", "arena", "shared"):
        if os.path.isdir(os.path.join(src, sub)):
            shutil.rmtree(os.path.join(dst, sub), ignore_errors=True)
            shutil.copytree(os.path.join(src, sub), os.path.join(dst, sub))
    for f in glob.glob(os.path.join(dst, "**", "*.milo_xbox"), recursive=True):
        if os.path.basename(f)[:-len(".milo_xbox")] in PARENTS:
            continue
        d = miloinfo.decompress(open(f, "rb").read())[1]
        if any(c.encode() in d for c in DROP):
            removed, skipped = dropobjs.drop_classes(f, DROP)
            if skipped:
                print(f"# {os.path.relpath(f, venue_root)}: some dirs skipped {skipped}")
        m = re.search(r"[\\/](small_club|big_club|arena)[\\/]\1_\d+[\\/]gen[\\/]\1_\d+\.milo_xbox$", f)
        cls = m.group(1) if m else None
        if cls and cls not in sources:
            sources[cls] = lightmats.sources(os.path.join(root, f"x_{g}", "world"), cls)
        rep = lightmats.fix_file(os.path.join(root, f"x_{g}", "world"), f, cls, src=sources.get(cls))
        if b"BandLabel" in miloinfo.decompress(open(f, "rb").read())[1]:
            rep["labels given a font"] = labelfix.fix_labels(f)
        if any(rep.values()):
            print(f"# {os.path.relpath(f, venue_root)}: " + "; ".join(
                f"{k} {len(v) if isinstance(v, list) else v}" for k, v in rep.items() if v))
    if g == "rb2":   # eq_parsers: its CharClipSets also fail; the EQs go static
        eq = os.path.join(dst, "shared", "fx", "eq", "gen", "eq_parsers.milo_xbox")
        if os.path.exists(eq):
            dropobjs.drop_classes(eq, {"CharClipSet"})
    shell = os.path.join(dst, "arena", "gen", "arena_geom.milo_xbox")
    if os.path.exists(shell):
        hidegroups.hide(shell, ["bounding_box_*"])
    # each class's crowd reactions bank, attached to its venues (crowd.py): pans fixed
    for cls in ("small_club", "big_club", "arena"):
        bank = os.path.join(dst, cls, "gen", f"{cls}_bank.milo_xbox")
        if os.path.exists(bank):
            print(f"# {g} {cls}_bank: {crowd.clamp_bank_pans(bank)} pans brought to +-1")

# the label fonts, converted to RB3's font class, where RB3 looks for them (ui/resource/fonts)
LISTINGS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "listings")
fonts = labelfonts.install(root, game, open(os.path.join(LISTINGS, "rb2_ui_objects.dta"), encoding="utf-8").read())
print(f"# label fonts: {sorted(fonts)}")

# 3: hosts
results = []
for g in ("rb1", "rb2"):
    src = os.path.join(root, f"x_{g}", "world")
    for cls in ("small_club", "big_club", "arena"):
        for name in sorted(os.listdir(os.path.join(src, cls))):
            if not re.fullmatch(rf"{cls}_\d+", name):
                continue
            set_rel = f"{g}/{cls}/{name}/gen/{name}.milo_xbox"
            if not os.path.exists(os.path.join(venue_root, set_rel)):
                continue
            host_name = name if os.path.exists(os.path.join(
                root, "x_rb3", "world", "venue", cls, name, "gen", f"{name}.milo_xbox")) else f"{cls}_01"
            host = os.path.join(root, "x_rb3", "world", "venue", cls, host_name, "gen", f"{host_name}.milo_xbox")
            venue = f"{name}_{g}"
            bank_rel = f"{g}/{cls}/gen/{cls}_bank.milo_xbox"
            rename = crowd.bank_names(os.path.join(venue_root, bank_rel))
            try:
                dropped = graft.drop_parent(os.path.join(venue_root, set_rel), cls)
                if cls == "arena":
                    hidden, skipped, _ = graft.graft_host(
                        host, game, venue, [set_rel, bank_rel],
                        keep_groups=("arena_geom.grp", "stage_geom.grp"),
                        keep_meshes=("crowd_floor.mesh",), rename=rename)
                else:
                    hidden, skipped, _ = graft.graft_host(
                        host, game, venue, [set_rel, f"{g}/{cls}/gen/{cls}_geom.milo_xbox", bank_rel],
                        rename=rename)
                results.append((venue, host_name, hidden, skipped, "ok" if dropped else "no-parent-ref"))
            except Exception as e:  # noqa: BLE001
                traceback.print_exc()
                results.append((venue, host_name, 0, 0, f"FAILED {e}"))
for r in results:
    print("\t".join(str(x) for x in r))

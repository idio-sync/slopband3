"""Graft RB1/RB2 theaters into copies of RB3 venues (RB3 has no theater of its own).

usage: theaters.py <extract root with x_rb1, x_rb2, x_rb3> <game dir> <host> [<venue>:<host> ...]
  <host>: RB3 venue to copy for every theater, e.g. big_club_01
  <venue>:<host>: just these, e.g. theater_01_rb2_hsc:small_club_01 (venue = theater_NN_rbN[_suffix])
Needs band3's theater_venues hook (world/venue/theater/<name>/ for names with "theater").
Steps: copy x_rbN/world/theater to <game>/world/venue/rbN/theater (shared props are already
there from buildall.py), strip labelpass.DROP classes, lightmats.fix_file (the parent scene's materials into each set),
drop each set's '../theater.milo',
graft set + old theater_geom shell onto the host with every host base Mesh hidden.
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
import labelfix  # noqa: E402
import lightmats  # noqa: E402
import miloinfo  # noqa: E402
from labelpass import DROP, PARENTS  # noqa: E402


def host_path(root, host):
    cls = next(c for c in ("small_club", "big_club", "arena", "festival") if c in host)
    return os.path.join(root, "x_rb3", "world", "venue", cls, host, "gen", f"{host}.milo_xbox")


def copy_trees(root, game):
    venue_root = os.path.join(game, "world", "venue")
    for g in ("rb1", "rb2"):
        src = os.path.join(root, f"x_{g}", "world", "theater")
        dst = os.path.join(venue_root, g, "theater")
        shutil.rmtree(dst, ignore_errors=True)
        shutil.copytree(src, dst)
        for f in glob.glob(os.path.join(dst, "**", "*.milo_xbox"), recursive=True):
            if os.path.basename(f)[:-len(".milo_xbox")] in PARENTS:
                continue
            d = miloinfo.decompress(open(f, "rb").read())[1]
            if any(c.encode() in d for c in DROP):
                removed, skipped = dropobjs.drop_classes(f, DROP)
                if skipped:
                    print(f"# {os.path.relpath(f, venue_root)}: some dirs skipped {skipped}")
        xworld = os.path.join(root, f"x_{g}", "world")
        src = lightmats.sources(xworld, "theater")
        for f in glob.glob(os.path.join(dst, "**", "*.milo_xbox"), recursive=True):
            if os.path.basename(f)[:-len(".milo_xbox")] in PARENTS:
                continue
            is_set = re.search(r"[\\/]theater_\d+[\\/]gen[\\/]theater_\d+\.milo_xbox$", f)
            rep = lightmats.fix_file(xworld, f, "theater" if is_set else None, src=src)
            if b"BandLabel" in miloinfo.decompress(open(f, "rb").read())[1]:
                rep["labels given a font"] = labelfix.fix_labels(f)
            if any(rep.values()):
                print(f"# {os.path.relpath(f, venue_root)}: " + "; ".join(
                    f"{k} {len(v) if isinstance(v, list) else v}" for k, v in rep.items() if v))
        for s in glob.glob(os.path.join(dst, "theater_*", "gen", "theater_*.milo_xbox")):
            graft.drop_parent(s, "theater")
        # the theater crowd: its reactions bank (pans fixed) and its loops as MoggClips
        bank = os.path.join(dst, "gen", "theater_bank.milo_xbox")
        print(f"# {g} theater_bank: {crowd.clamp_bank_pans(bank)} pans brought to +-1")
        crowd.build_loops(host_path(root, "arena_01"),
                          os.path.join(root, "x_rb3", "sfx", "gen", "ingame_bank.milo_xbox"),
                          os.path.join(dst, "streams"), "theater", "theater_crowd",
                          os.path.join(dst, "gen", "theater_crowd.milo_xbox"))


def build(root, game, venue, host):
    m = re.fullmatch(r"(theater_\d+)_(rb[12])(_\w+)?", venue)
    name, g = m.group(1), m.group(2)
    gen = f"{g}/theater/gen"
    subs = [f"{g}/theater/{name}/gen/{name}.milo_xbox", f"{gen}/theater_geom.milo_xbox",
            f"{gen}/theater_bank.milo_xbox", f"{gen}/theater_crowd.milo_xbox"]
    venue_root = os.path.join(game, "world", "venue")
    rename = crowd.bank_names(os.path.join(venue_root, gen, "theater_bank.milo_xbox")) | {
        f"crowd_{lv}.mogg" for lv in crowd.LEVELS}
    return graft.graft_host(host_path(root, host), game, venue, subs, rename=rename)


def main():
    root, game, host = sys.argv[1:4]
    for g in ("rb1", "rb2"):
        dropobjs.learn_revs(glob.glob(os.path.join(root, f"x_{g}", "world", "**", "*.milo_xbox"), recursive=True))
    copy_trees(root, game)
    jobs = [a.split(":") for a in sys.argv[4:]]
    if not jobs:
        for g in ("rb1", "rb2"):
            for n in sorted(os.listdir(os.path.join(root, f"x_{g}", "world", "theater"))):
                if re.fullmatch(r"theater_\d+", n):
                    jobs.append((f"{n}_{g}", host))
    for venue, h in jobs:
        try:
            hidden, skipped, refs = build(root, game, venue, h)
            print(f"{venue}\t{h}\t{hidden}\t{skipped}\tok")
        except Exception as e:  # noqa: BLE001
            traceback.print_exc()
            print(f"{venue}\t{h}\t0\t0\tFAILED {e}")


if __name__ == "__main__":
    main()

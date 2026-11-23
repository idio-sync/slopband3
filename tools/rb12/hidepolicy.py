"""Which base-scene groups to hide in an RB3 host, and what that leaves visible.

usage: hidepolicy.py <rb3 extract root>
"""
import glob
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import miloinfo  # noqa: E402
import venuemap  # noqa: E402

KEEP_WORDS = ("lighting", "crowd", "char", "spot", "smoke", "fog", "particle", "flare", "target")


def hide_group(name, venue):
    n = name.lower()
    if any(k in n for k in KEEP_WORDS):
        return False
    return (n == f"{venue}.grp" or "geom" in n or "variation" in n or "varient" in n
            or n.startswith("var_"))


def leaves(d, grp, name, seen):
    if name in seen or name not in grp:
        return set()
    seen.add(name)
    out = set()
    for m in venuemap.group_info(d, grp[name])["members"]:
        out |= leaves(d, grp, m, seen) if m.endswith(".grp") else {m}
    return out


def plan(d, hdr, venue):
    objs = venuemap.base_objects(d, hdr)
    grp = {nm: st for t, nm, st, _ in objs if t == "Group" and st is not None}
    meshes = {nm for t, nm, _, _ in objs if t == "Mesh"}
    hide = sorted(g for g in grp if hide_group(g, venue))
    hidden = set()
    for g in hide:
        hidden |= leaves(d, grp, g, set())
    kept = set()
    for g in grp:
        if g not in hide:
            kept |= leaves(d, grp, g, set(hide))
    loose = meshes - hidden - kept
    return objs, grp, hide, hidden & meshes, kept & meshes, loose


if __name__ == "__main__":
    root = sys.argv[1]
    for f in sorted(glob.glob(os.path.join(root, "world/venue/*/*/gen/*.milo_xbox"))):
        venue = os.path.basename(f)[:-len(".milo_xbox")]
        if not any(c in venue for c in ("small_club_", "big_club_", "arena_")):
            continue
        _, d = miloinfo.decompress(open(f, "rb").read())
        tag = f"{venue}_base.milo".encode()
        i = d.find(tag)
        objs, grp, hide, hidden, kept, loose = plan(d, i + len(tag) + 2, venue)
        print(f"{venue:14s} meshes {len(hidden) + len(kept) + len(loose):4d}: hidden {len(hidden):3d} "
              f"kept-in-groups {len(kept):3d} loose {len(loose):3d} | hide {', '.join(hide)}")
        if kept:
            print("    kept:", ", ".join(sorted(kept)[:12]))
        if loose:
            print("    loose:", ", ".join(sorted(loose)[:12]))

"""Compare RB1/RB2 <class>_geom.milo (shared shell) with RB3's shell groups."""
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import miloinfo  # noqa: E402
import venuemap  # noqa: E402

rb3, rb1, rb2 = sys.argv[1:4]


def tbl(f):
    _, d = miloinfo.decompress(open(f, "rb").read())
    r = miloinfo.R(d)
    r.u32()
    c = r.s()
    r.s(); r.u32(); r.u32()
    n = r.u32()
    return c, [(r.s(), r.s()) for _ in range(n)]


def members(d, grp, name, seen=None):
    seen = seen or set()
    out = []
    if name not in grp or name in seen:
        return out
    seen.add(name)
    for m in venuemap.group_info(d, grp[name])["members"]:
        if m.endswith(".grp"):
            out += members(d, grp, m, seen)
        else:
            out.append(m)
    return out


for cls in ("small_club", "big_club", "arena"):
    old = {}
    for g, root in (("rb1", rb1), ("rb2", rb2)):
        c, objs = tbl(f"{root}/world/{cls}/gen/{cls}_geom.milo_xbox")
        old[g] = {n for t, n in objs if t == "Mesh"}
        print(g, f"{cls}_geom", c, len(objs), dict(collections.Counter(t for t, _ in objs).most_common(6)))
    _, d = miloinfo.decompress(open(f"{rb3}/world/venue/{cls}/{cls}_01/gen/{cls}_01.milo_xbox", "rb").read())
    tag = f"{cls}_01_base.milo".encode()
    i = d.find(tag)
    objs = venuemap.base_objects(d, i + len(tag) + 2)
    grp = {nm: st for t, nm, st, _ in objs if t == "Group" and st is not None}
    for gname in (f"{cls}_geom.grp", "stage_geom.grp"):
        if gname in grp:
            ms = set(members(d, grp, gname))
            meshes = {m for m in ms if m.endswith(".mesh")}
            print(f"  rb3 {gname}: {len(ms)} leaf members, {len(meshes)} meshes; "
                  f"same-name meshes in rb2 shell {len(meshes & old['rb2'])}, rb1 {len(meshes & old['rb1'])}")
            print("    e.g.", sorted(meshes)[:12])
    print("  rb2 shell meshes e.g.", sorted(old["rb2"])[:12])

"""Survey RB3 venue hosts: root layout and base-scene groups.

usage: hostsurvey.py <rb3 extract root>
"""
import glob
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import miloinfo  # noqa: E402
import venuemap  # noqa: E402

root = sys.argv[1]
for f in sorted(glob.glob(os.path.join(root, "world/venue/*/*/gen/*.milo_xbox"))):
    name = os.path.basename(f)[:-len(".milo_xbox")]
    cls = os.path.basename(os.path.dirname(os.path.dirname(os.path.dirname(f))))
    if cls not in ("small_club", "big_club", "arena"):
        continue
    _, s = miloinfo.decompress(open(f, "rb").read())
    tag = f"{name}_base.milo".encode()
    i = s.find(tag, 0, 8192)
    ok = i > 0 and s[i - 8:i - 4] == b"\0\0\0\x01" and s[i - 17:i - 13] == b"\0\0\0\0"
    hdr = i + len(tag) + 2
    ok = ok and s[hdr:hdr + 4] == b"\0\0\0\x1c"
    if not ok:
        print(f"{name:16s} LAYOUT? tag@{i}")
        continue
    try:
        objs = venuemap.base_objects(s, hdr)
    except Exception as e:  # noqa: BLE001
        print(f"{name:16s} align failed: {e}")
        continue
    groups = []
    for t, nm, st, _ in objs:
        if t == "Group":
            if st is None:
                groups.append(f"{nm}[UNALIGNED]")
                continue
            try:
                g = venuemap.group_info(s, st)
            except AssertionError:
                groups.append(f"{nm}[BADPARSE]")
                continue
            meshes = sum(1 for m in g["members"] if m.endswith(".mesh"))
            groups.append(f"{nm}[{len(g['members'])}/{meshes}m]")
    keep = [g for g in groups if any(k in g for k in (f"{name}.grp", "var", "geom", "UNALIGNED", "BADPARSE"))]
    print(f"{name:16s} objs {len(objs):5d} groups {len(groups)} | " + "  ".join(keep))

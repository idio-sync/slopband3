"""Graft an RB1/RB2 venue into a copy of an RB3 venue (new paths only).

usage: graft.py <rb3 host .milo_xbox> <game dir> <venue name> <set file> <shell file>
  venue name: e.g. small_club_07_rb1 (must contain small_club / big_club / arena)
  set file:   path under <game>/world/venue/ for the old set, e.g. rb1/small_club/small_club_07/gen/small_club_07.milo_xbox
              (already copied there; edited in place to drop its parent-scene reference)
  shell file: the old game's shared shell under <game>/world/venue/, e.g. rb1/small_club/gen/small_club_geom.milo_xbox
The host copy goes to world/venue/<class>/<venue>/gen/<venue>.milo_xbox with:
  - both old files attached as not-inlined subdirs,
  - every base-scene Mesh hidden except crowd placement meshes,
  - the root dir renamed to <venue>.
"""
import os
import posixpath
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import venuemap  # noqa: E402
from miloedit import Milo, bstr  # noqa: E402

CLASSES = ("small_club", "big_club", "arena", "theater")   # theater: band3's theater_venues hook
KEEP_MESH = ()   # crowd placement planes are already hidden in RB3; crowd_floor is room geometry


def milo_ref(path_under_venue):
    """world/venue/<x>/gen/<n>.milo_xbox -> world/venue/<x>/<n>.milo (the game's name for it)."""
    d, f = posixpath.split(path_under_venue)
    assert posixpath.basename(d) == "gen" and f.endswith(".milo_xbox")
    return posixpath.join("world/venue", posixpath.dirname(d), f[:-len("_xbox")])


def group_leaves(d, objs, names):
    """Meshes reachable from the named groups (recursively)."""
    grp = {nm: st for t, nm, st, _ in objs if t == "Group" and st is not None}
    out, todo, seen = set(), [n for n in names if n in grp], set()
    while todo:
        g = todo.pop()
        if g in seen:
            continue
        seen.add(g)
        for m in venuemap.group_info(d, grp[g])["members"]:
            if m.endswith(".grp") and m in grp:
                todo.append(m)
            else:
                out.add(m)
    return out


def graft_host(rb3, game, venue, subs, keep_groups=(), keep_meshes=(), rename=(), hide_categories=(),
               disable_shots=None):
    """rename: host base objects to hide from lookups (crowd.rename_objects), so the same
    names in the attached subdirs (the old game's crowd) are found instead.
    hide_categories: camera categories the attached RB2 shots cover; the host's shots of those
    categories are renamed out of them (shotsfile.hide_host_categories), so RB2's are picked.
    disable_shots: host shots that land inside/behind the old set, switched off (shotfix.py);
    None = shotfix.DISABLE's list for this venue."""
    cls = next(c for c in CLASSES if c in venue)
    host_dir = f"world/venue/{cls}/{venue}"
    host = Milo(rb3)
    s = host.stream()
    name_len = struct.unpack_from(">I", s, 16)[0]
    old_name = s[20:20 + name_len].decode()
    tag = f"{old_name}_base.milo".encode()
    i = s.find(tag, 0, 8192)
    assert i > 0 and s[i - 8:i - 4] == b"\0\0\0\x01", "unexpected root layout"
    hdr = i + len(tag) + 2
    assert s[hdr:hdr + 4] == b"\0\0\0\x1c"
    not_inlined = i - 8 - 1 - 4
    assert s[not_inlined:not_inlined + 4] == b"\0\0\0\0"

    hidden = skipped = 0
    objs = venuemap.base_objects(s, hdr)
    keep = group_leaves(s, objs, keep_groups) | set(keep_meshes)
    for t, nm, start, _ in objs:
        if t == "BandLabel" and any(k in nm for k in venuemap.BAND_NAME_MARKS) and start is not None:
            # the host's own band-name signs would float in the old set; the old set's signs
            # get the band's name instead (band3 src/Hooks/imported_venue_labels.cpp)
            try:
                off = venuemap.label_showing_off(s, start)
            except ValueError:
                skipped += 1
                continue
            if s[off] == 1:
                host.splice(off, 1, b"\0")
                hidden += 1
            continue
        if t != "Mesh" or any(k in nm.lower() for k in KEEP_MESH) or nm in keep:
            continue
        if start is None:
            skipped += 1
            continue
        try:
            off = venuemap.mesh_showing_off(s, start)
        except ValueError:
            skipped += 1
            continue
        if s[off] == 1:
            host.splice(off, 1, b"\0")
            hidden += 1
    if rename:   # same-length edits, before the ones below shift offsets
        import crowd  # noqa: E402
        crowd.rename_objects(host, s, hdr, set(rename))
    if hide_categories:   # same-length edits too
        import shotsfile  # noqa: E402
        shotsfile.hide_host_categories(host, s, objs, set(hide_categories))
    import shotfix  # noqa: E402
    if disable_shots is None:
        disable_shots = shotfix.DISABLE.get(venue, ())
    if disable_shots:   # same-length edits too
        shotfix.disable(host, s, objs, disable_shots)
    refs = [posixpath.relpath(milo_ref(p), host_dir) for p in subs]
    blob = struct.pack(">I", len(refs)) + b"".join(bstr(r) for r in refs)
    host.splice(not_inlined, 4, blob, expect=b"\0\0\0\0")
    host.splice(16, 4 + name_len, bstr(venue))
    out = os.path.join(game, host_dir, "gen", f"{venue}.milo_xbox")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    host.save(out)
    return hidden, skipped, refs


def drop_parent(path, cls):
    """Remove '../<cls>.milo' from an old set's not-inlined subdir list, in place."""
    geo = Milo(path)
    g = geo.stream()
    parent = f"../{cls}.milo".encode()
    p = g.find(parent)
    if p < 0:
        return False
    # walk back over earlier entries of the same string vector to its count
    entries, q = [p - 4], p - 4
    while True:
        n = struct.unpack_from(">I", g, q - 4)[0]
        if n >= len(entries) and _vector_ok(g, q - 4, n):
            count_at = q - 4
            break
        found = False
        for ln in range(1, 200):
            st = q - ln - 4
            if st >= 0 and struct.unpack_from(">I", g, st)[0] == ln and g[st + 4:q].endswith(b".milo"):
                entries.insert(0, st)
                q = st
                found = True
                break
        if not found:
            raise ValueError(f"{path}: can't find the subdir vector")
    n = struct.unpack_from(">I", g, count_at)[0]
    assert _vector_ok(g, count_at, n)
    geo.splice(p - 4, 4 + len(parent), b"")
    geo.splice(count_at, 4, struct.pack(">I", n - 1))
    geo.save(path)
    return True


def _vector_ok(g, at, n):
    q = at + 4
    for _ in range(n):
        ln = struct.unpack_from(">I", g, q)[0]
        if not 0 < ln < 200 or not g[q + 4:q + 4 + ln].endswith(b".milo"):
            return False
        q += 4 + ln
    return True


if __name__ == "__main__":
    rb3, game, venue, set_file, shell_file = sys.argv[1:6]
    cls = next(c for c in CLASSES if c in venue)
    print("parent dropped:", drop_parent(os.path.join(game, "world/venue", set_file), cls))
    hidden, skipped, refs = graft_host(rb3, game, venue, [set_file, shell_file])
    print(f"{venue}: hid {hidden} RB3 meshes ({skipped} skipped), subdirs {refs}")

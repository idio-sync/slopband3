"""Copy into an old set the materials (and their textures) it names but no loaded file defines.

usage: lightmats.py <x_rbN world dir> <set .milo_xbox> <class> [...more sets]
An RB1/RB2 set's spotlights name their disc, flare and lens materials (spotlight_default.mat,
flare_light_can.mat, Lens.mat...), which the old game found in <class>_lighting.milo, loaded by
the parent scene the graft drops. Unresolved, RB3 draws them as plain white quads (RB1's
small_club_04 and theater_07). Each missing Mat the class's lighting file defines is appended to
the set's own object table, with every Tex it names that the set lacks.
"""
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
import miloinfo  # noqa: E402
from miloedit import Milo, bstr  # noqa: E402

NAME = re.compile(rb"\x00\x00\x00([\x05-\x50])([\w\-. ]+?\.(?:mat|tex))")


def names(blob):
    out = []
    for m in NAME.finditer(blob):
        if m.group(1)[0] == len(m.group(2)):
            out.append(m.group(2).decode("latin-1"))
    return out


def objects(d, offsets=False):
    """{name: (class, bytes)} of every Mat/Tex in a v25 file's dirs (top level and embedded);
    with offsets, (class, bytes, stream offset)."""
    out = {}
    for p, _, ents, end in dropobjs.headers(d):
        segs = dropobjs.segments(d, end, len(ents))
        ok = segs is not None and all(dropobjs.rev_ok(t, struct.unpack_from(">I", d, s)[0] & 0xFFFF)
                                      for (t, _, _, _), (s, _) in zip(ents, segs))
        if not ok:
            segs = dropobjs.walk_segments(d, end, ents)
        if not segs:
            continue
        for (t, nm, _, _), (s, e) in zip(ents, segs):
            if t in ("Mat", "Tex") and nm not in out:
                blob = d[s:e]
                if dropobjs.rev_ok(t, struct.unpack_from(">I", blob, 0)[0] & 0xFFFF) \
                        and blob.find(dropobjs.MARK) == len(blob) - 4:
                    out[nm] = (t, blob, s) if offsets else (t, blob)
    return out


def defined(d):
    out = set()
    for _, _, ents, _ in dropobjs.headers(d):
        out |= {nm for _, nm, _, _ in ents}
    return out


def append_objects(m, d, objs, block=0x10000):
    """Append [(class, name, bytes)] to the top-level dir of Milo m (stream d): table entries,
    count and name-table sizes in the first block, the objects' data in new blocks after the
    last (ending only between objects, as the retail ChunkStream needs). The name-table sizes
    (2 * (objects + 1), the names' bytes) are room the loader reserves: dropobjs leaves them as
    they were (larger than needed is fine), so they grow by what's added."""
    p, count_off, ents, table_end = next(h for h in dropobjs.headers(d) if h[0] == 0)
    sizes_off = count_off - 8
    n_old, chars_old = struct.unpack_from(">II", d, sizes_off)
    m.splice(table_end, 0, b"".join(bstr(t) + bstr(n) for t, n, _ in objs))
    m.splice(count_off, 4, struct.pack(">I", len(ents) + len(objs)))
    m.splice(sizes_off, 8, struct.pack(">II", max(n_old, 2 * len(ents) + 2) + 2 * len(objs),
                                       chars_old + sum(len(n) + 1 for _, n, _ in objs)))
    chunks, cur = [], b""
    for _, _, b in objs:
        cur += b
        if len(cur) >= block:
            chunks.append(cur)
            cur = b""
    if cur:
        chunks.append(cur)
    for data in chunks:
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        raw = c.compress(data) + c.flush()
        if m.magic == 0xCDBEDEAF:
            raw = struct.pack("<I", len(data)) + raw
        m.blocks.append([raw, 0, data])
        m.maxsz = max(m.maxsz, len(data))


def sources(xworld, cls):
    """The old parent scene's files that define materials sets use: the class's shell
    (<class>_geom) and lighting, first definition wins."""
    src = {}
    for f in (f"{cls}_geom", f"{cls}_lighting"):
        path = os.path.join(xworld, cls, "gen", f + ".milo_xbox")
        if os.path.exists(path):
            for n, v in objects(miloinfo.decompress(open(path, "rb").read())[1]).items():
                src.setdefault(n, v)
    return src


def add_missing(xworld, set_path, cls, extra_defined=(), src=None):
    """Append the parent files' Mats/Texs the set needs -> list of names added.
    A set's meshes and spotlights name materials the old parent scene held (the stage floor,
    walls, spotlight lenses): the graft attaches the shell beside the set, not inside it, so the
    set's own lookups can't reach them, and RB3 draws those meshes flat white."""
    src = src if src is not None else sources(xworld, cls)
    m = Milo(set_path)
    d = m.stream()
    have = defined(d) | set(extra_defined)
    want = [n for n in names(d) if n not in have]
    add, todo = {}, list(dict.fromkeys(want))
    while todo:
        n = todo.pop(0)
        if n in add or n in have or n not in src:
            continue
        add[n] = src[n]
        todo += [x for x in names(src[n][1]) if x != n]
    if not add:
        return []
    order = sorted(add, key=lambda n: add[n][0] != "Tex")   # textures before their materials
    append_objects(m, d, [(add[n][0], n, add[n][1]) for n in order])
    m.save(set_path)
    return order


MAT_BLEND = 17          # v25 Mat (rev 41/47): rev, Object (rev, type, props byte, note), blend
ADDITIVE = (2, 4)       # kAdd, kSrcAlphaAdd
DEST = 0                # kDest: draws nothing


def quiet_black_additive(set_path):
    """Untextured additive mats in black add nothing in RB1/RB2 (RB1 small_club_04's bonus
    flares, flare_small03.mat), but RB3 draws a spotlight's flare with such a mat as a white
    square: make them kDest, which draws nothing as well -> names changed."""
    m = Milo(set_path)
    d = m.stream()
    done = []
    for n, (t, blob, at) in objects(d, offsets=True).items():
        if t != "Mat" or names(blob):
            continue
        blend = struct.unpack_from(">I", blob, MAT_BLEND)[0]
        rgb = struct.unpack_from(">3f", blob, MAT_BLEND + 4)
        if blend in ADDITIVE and max(rgb) == 0:
            m.splice(at + MAT_BLEND, 4, struct.pack(">I", DEST), expect=struct.pack(">I", blend))
            done.append(n)
    if done:
        m.save(set_path)
    return done


def bad_flares(d):
    """Flares RB3 would draw as plain white squares: no material, a material nothing in the
    file defines (it lived in the dropped parent scene), or one without a texture."""
    mats = {n: b for n, (t, b) in objects(d).items() if t == "Mat"}
    have = defined(d)
    bad = []
    for p, _, ents, end in dropobjs.headers(d):
        segs = dropobjs.segments(d, end, len(ents))
        if segs is None or not all(dropobjs.rev_ok(t, struct.unpack_from(">I", d, s)[0] & 0xFFFF)
                                   for (t, _, _, _), (s, _) in zip(ents, segs)):
            segs = dropobjs.walk_segments(d, end, ents)
        if not segs:
            continue
        for (t, nm, _, _), (s, e) in zip(ents, segs):
            if t != "Flare":
                continue
            mat = next((x for x in names(d[s:e]) if x.endswith(".mat")), None)
            if mat is None or mat not in have or (mat in mats and not names(mats[mat])):
                bad.append(nm)
    return bad


def fix_file(xworld, path, cls=None, src=None):
    """The material steps for one old file (cls: it's a venue set of that class) -> report."""
    rep = {}
    if cls:
        rep["added"] = add_missing(xworld, path, cls, src=src)
    rep["quiet"] = quiet_black_additive(path)
    bad = bad_flares(miloinfo.decompress(open(path, "rb").read())[1])
    if bad:
        removed, skipped = dropobjs.drop_classes(path, set(), names=bad)
        rep["flares dropped"] = len(removed)
        if skipped:
            rep["flares kept (dir not split)"] = len(bad) - len(removed)
            rep["flare mats hidden"] = hide_flare_mats(path)
    return rep


def hide_flare_mats(path):
    """For flares a dir that doesn't split keeps (RB2 arena_09): their untextured materials
    draw nothing (kDest), when nothing but flares uses them -> names changed."""
    m = Milo(path)
    d = m.stream()
    objs = objects(d, offsets=True)
    users = {}
    for p, _, ents, end in dropobjs.headers(d):
        segs = dropobjs.walk_segments(d, end, ents)
        if not segs:
            continue
        for (t, nm, _, _), (s, e) in zip(ents, segs):
            for x in names(d[s:e]):
                if x.endswith(".mat") and x != nm:
                    users.setdefault(x, set()).add(t)
    done = []
    for n, (t, blob, at) in objs.items():
        if t == "Mat" and not names(blob) and users.get(n) == {"Flare"}:
            blend = struct.unpack_from(">I", blob, MAT_BLEND)[0]
            m.splice(at + MAT_BLEND, 4, struct.pack(">I", DEST), expect=struct.pack(">I", blend))
            done.append(n)
    if done:
        m.save(path)
    return done


def main():
    xworld = sys.argv[1]
    args = sys.argv[2:]
    for i in range(0, len(args), 2):
        print(args[i], add_missing(xworld, args[i], args[i + 1]))


if __name__ == "__main__":
    main()

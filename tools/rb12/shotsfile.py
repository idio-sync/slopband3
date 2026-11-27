"""RB2's camera shots for a venue class, in a form RB3's director picks.

usage: shotsfile.py <extract root> <game dir> [class ...]
Writes <game>/world/venue/rb2/<class>/gen/<class>_shots.milo_xbox: every BandCamShot of RB2's
parent scene for the class (world/<class>/gen/<class>.milo, which the graft can't load whole),
in an ObjectDir of their own, each converted by camshots.py: RB2's NORMAL shots get RB3's
coop_<who>_<distance> category from their focus props and distance flag, and every shot gets
RB3's flags (band-layout bits, focus bits; RB2's distance bits and break-next-shot bit cleared).
RB2's directed_* and INTRO/WIN/OUTRO shots keep their category (RB3 asks for the same names).
convert_in_place(path) does the same to the shots in an old set file.
hide_host_categories(host Milo, stream, hdr, categories) renames the host's shots of those
categories (first letter -> 'z', same length) so the director only finds RB2's.
"""
import glob
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import camshots  # noqa: E402
import dropobjs  # noqa: E402
import miloinfo  # noqa: E402
from miloedit import Milo, bstr  # noqa: E402

CLASSES = ("small_club", "big_club", "arena", "theater")
TELEPORT = True   # RB2 shots move each band member to the shot's own spot
# RB2's shots blend into their first keyframe from the previous shot (blend 10 and more); RB3
# takes that as a slow glide the director's next cut interrupts, so the camera never arrives
# and seems stuck. A cut, as RB2 played them.
CUT_IN = True
# RB2's generic shots share their names with the host's (coop_bg_n.shot...): theirs get this prefix
PREFIX = "rb2_"


def convert(blob, set_objects=()):
    """-> (new blob, RB3 category), or (None, None) if the shot can't be read or aims at
    something RB3 hasn't got (camshots.targets_ok)."""
    try:
        sh = camshots.parse(blob)
    except (ValueError, struct.error):
        return None, None
    if not camshots.targets_ok(sh, set_objects):
        return None, None
    cat = camshots.rb3_category(sh, blob) or sh.category
    b = bytearray(blob)
    if CUT_IN and sh.frames_at:     # the first keyframe's blend: from the previous shot
        b[sh.frames_at[0] + 4:sh.frames_at[0] + 8] = struct.pack(">f", 0.0)
    if not TELEPORT:
        for at in sh.teleport_at:
            b[at] = 0
    b[sh.flags_at:sh.flags_at + 4] = struct.pack(">I", camshots.rb3_flags(sh))
    old = bstr(sh.category)
    assert bytes(b[sh.category_at:sh.category_at + len(old)]) == old
    b[sh.category_at:sh.category_at + len(old)] = bstr(cat)
    out = bytes(b)
    for a, z in camshots.BONES.items():     # bone names only occur as keyframe target parts
        out = out.replace(bstr(a), bstr(z))
    return out, cat


def parent_shots(xworld, cls):
    d = miloinfo.decompress(open(os.path.join(xworld, cls, "gen", cls + ".milo_xbox"), "rb").read())[1]
    p, _, ents, end = next(h for h in dropobjs.headers(d) if h[0] == 0)
    segs = dropobjs.walk_segments(d, end, ents)
    out = []
    for (t, n, _, _), (s, e) in zip(ents, segs):
        if t == "BandCamShot" and d.find(dropobjs.MARK, s) + 4 == e:
            out.append((n, d[s:e]))
    return out


def template(root):
    """A small v25 ObjectDir to hold them (RB2's eq_parsers.milo: header and dir data)."""
    d = miloinfo.decompress(open(os.path.join(root, "x_rb2", "world", "shared", "fx", "eq", "gen",
                                              "eq_parsers.milo_xbox"), "rb").read())[1]
    p, count_off, ents, end = next(h for h in dropobjs.headers(d) if h[0] == 0)
    first = d.find(dropobjs.MARK, end) + 4
    dir_data = d[end:first]
    # its not-inlined subdirs: [inline-proxy byte 1][proxy file ""][count 0], near the end. The
    # shots name their targets' bones by RB3's TransProxy names (LoadSubPart: <char>_<bone>.tp,
    # looked up in the shot's own dir and its subdirs), which RB3 keeps in world_chars.milo
    # (RB3's venues attach it too): attached here, RB2's shots follow the band.
    at = dir_data.rfind(b"\x01" + b"\0" * 8)
    assert at > 0 and dir_data[at + 5:at + 9] == b"\0\0\0\0"
    dir_data = (dir_data[:at + 5] + struct.pack(">I", 1) + bstr(WORLD_CHARS) + dir_data[at + 9:])
    return d[:count_off - 8], dir_data      # header up to the name-table sizes; dir data


WORLD_CHARS = "../../../shared/world_chars.milo"   # from world/venue/rb2/<class>/


def build(root, game, cls):
    xworld = os.path.join(root, "x_rb2", "world")
    objs, cats = [], {}
    for n, b in parent_shots(xworld, cls):
        nb, cat = convert(b)
        if nb is None:
            continue
        objs.append(("BandCamShot", n, nb))
        cats[cat] = cats.get(cat, 0) + 1
    head, dir_data = template(root)
    # rename the dir: header is rev, class, name, ...
    r = 4
    r += 4 + struct.unpack_from(">I", head, r)[0]
    n = struct.unpack_from(">I", head, r)[0]
    name = f"{cls}_shots"
    head = head[:r] + bstr(name) + head[r + 4 + n:]
    table = head + struct.pack(">II", 2 * (len(objs) + 1), sum(len(nm) + 1 for _, nm, _ in objs) + len(name) + 1) \
        + struct.pack(">I", len(objs)) + b"".join(bstr(t) + bstr(nm) for t, nm, _ in objs)
    parts = [table + dir_data + objs[0][2]] + [b for _, _, b in objs[1:]]
    blocks, cur = [], b""
    for p in parts:                 # blocks end only between objects
        cur += p
        if len(cur) >= 0x10000:
            blocks.append(cur)
            cur = b""
    if cur:
        blocks.append(cur)
    out = os.path.join(game, "world", "venue", "rb2", cls, "gen", f"{name}.milo_xbox")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    raws = []
    for blk in blocks:
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        raws.append(c.compress(blk) + c.flush())
    start = 16 + 4 * len(raws)
    start = (start + 0x7FF) & ~0x7FF
    with open(out, "wb") as f:
        f.write(struct.pack("<IIII", 0xCBBEDEAF, start, len(raws), max(len(b) for b in blocks)))
        f.write(b"".join(struct.pack("<I", len(x)) for x in raws))
        f.write(b"\0" * (start - 16 - 4 * len(raws)))
        for x in raws:
            f.write(x)
    return out, cats


def convert_in_place(path):
    """The BandCamShots of an old set (its own venue-specific shots) -> {category: count}."""
    m = Milo(path)
    d = m.stream()
    p, _, ents, end = next(h for h in dropobjs.headers(d) if h[0] == 0)
    segs = dropobjs.walk_segments(d, end, ents)
    cats, edits = {}, []
    names = {nm for _, nm, _, _ in ents}
    for (t, n, _, _), (s, e) in zip(ents, segs or []):
        if t == "BandCamShot" and d.find(dropobjs.MARK, s) + 4 == e:
            nb, cat = convert(d[s:e], names)
            if nb is not None:
                edits.append((s, e, nb))
                cats[cat] = cats.get(cat, 0) + 1
    for s, e, nb in sorted(edits, reverse=True):
        m.splice(s, e - s, nb)
    if edits:
        m.save(path)
    return cats


def add_parent_shots(xworld, set_path, cls, shots=None):
    """Append RB2's generic shots for the class (converted) to an old set, which is a WorldDir:
    RB3's camera needs its shots in one (they did nothing from an ObjectDir of their own).
    Shots the set already has by name stay the set's -> {category: count} added."""
    import lightmats  # noqa: E402
    shots = shots if shots is not None else parent_shots(xworld, cls)
    m = Milo(set_path)
    d = m.stream()
    have = lightmats.defined(d)
    objs, cats = [], {}
    for n, b in shots:
        if n in have or PREFIX + n in have:
            continue
        nb, cat = convert(b, have)
        if nb is None:
            continue
        objs.append(("BandCamShot", PREFIX + n, nb))
        cats[cat] = cats.get(cat, 0) + 1
    if objs:
        lightmats.append_objects(m, d, objs)
        m.save(set_path)
    return cats


def hide_host_categories(host, s, objs, categories):
    """Host base BandCamShots whose category is one of these: its first letter -> 'z'."""
    done = 0
    for t, nm, start, end in objs:
        if t != "BandCamShot" or start is None:
            continue
        blob = s[start:end]
        for c in categories:
            i = blob.find(bstr(c))
            if i > 0:
                host.splice(start + i + 4, 1, b"z", expect=c[:1].encode())
                done += 1
                break
    return done


def main():
    root, game = sys.argv[1:3]
    dropobjs.learn_revs(glob.glob(os.path.join(root, "x_rb2", "world", "**", "*.milo_xbox"), recursive=True))
    for cls in sys.argv[3:] or CLASSES:
        out, cats = build(root, game, cls)
        print(out, sum(cats.values()), dict(sorted(cats.items())))


if __name__ == "__main__":
    main()

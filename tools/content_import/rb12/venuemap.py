"""Map an RB3 (v28) venue's base scene: object data offsets, and Group layout.

base_objects(stream, header_off) -> list of (class, name, start, end) for the
inlined base WorldDir whose header is at header_off (end = marker offset).
group_info(stream, start) -> dict(showing_off, showing, members)
"""
import collections
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import miloinfo  # noqa: E402

MARK = b"\xad\xde\xad\xde"
NESTED = {"WorldInstance", "RndDir", "Character", "WorldDir", "ObjectDir", "CharClipSet",
          "BandCharacter", "PanelDir", "LightTarget"}


def table(d, header_off):
    r = miloinfo.R(d)
    r.p = header_off + 4
    r.s(); r.s(); r.u32(); r.u32()
    n = r.u32()
    return [(r.s(), r.s()) for _ in range(n)]


def base_objects(d, header_off):
    objs = table(d, header_off)
    marks = []
    i = d.find(MARK)
    while i != -1:
        marks.append(i)
        i = d.find(MARK, i + 4)
    starts = [0] + [m + 4 for m in marks]
    best = None
    # Dir-like objects (instances, characters, sub-dirs) nest markers of their own,
    # shifting everything after them; align on the objects after the last one.
    last_nested = max([k for k, (t, _) in enumerate(objs) if t in NESTED], default=-1)
    keyed = [(k, t) for k, (t, _) in enumerate(objs) if k > last_nested and t not in NESTED]
    if last_nested >= 0 and objs[-1][0] in NESTED:
        # nested objects at the end (small clubs): their extra markers come after
        # everything else, so align the rest from the start
        keyed = [(k, t) for k, (t, _) in enumerate(objs) if t not in NESTED
                 and k < min(k2 for k2, (t2, _) in enumerate(objs) if t2 in NESTED)]
    for a in range(0, len(starts) - len(objs)):
        rev = collections.defaultdict(set)
        for k, t in keyed:
            p = starts[a + k]
            rev[t].add(d[p:p + 4])
        score = sum(len(v) for v in rev.values())
        if best is None or score < best[0]:
            best = (score, a)
    score, a = best
    classes = len(set(t for _, t in keyed))
    if score != classes:
        raise ValueError(f"no clean alignment ({score} revs for {classes} classes)")
    aligned = {k for k, _ in keyed}
    out = []
    for k, (t, nm) in enumerate(objs):
        if k in aligned:
            out.append((t, nm, starts[a + k], marks[a + k]))
        else:
            out.append((t, nm, None, None))
    return out


def mesh_showing_off(d, start):
    """Offset of a v28 Mesh's RndDrawable showing byte (Mesh rev, Object, Trans, Draw)."""
    r = miloinfo.R(d)
    r.p = start
    mrev = r.u32() & 0xFFFF
    if mrev <= 0x19:
        raise ValueError(f"old mesh rev {mrev}")
    if r.u32() != 2:             # Object rev
        raise ValueError("object rev")
    r.s()                        # type
    if d[r.p] != 0:              # props present: not handled
        raise ValueError("mesh has props")
    r.p += 1
    r.s()                        # note
    if r.u32() != 9:             # Trans rev
        raise ValueError("trans rev")
    r.p += 96 + 4
    r.s()
    r.p += 1
    r.s()
    drev = r.u32()
    if drev not in (3, 4):
        raise ValueError(f"draw rev {drev}")
    if d[r.p] not in (0, 1):
        raise ValueError("showing byte")
    return r.p


def label_showing_off(d, start):
    """Offset of a BandLabel's RndDrawable showing byte (BandLabel, UILabel and UIComponent revs,
    Object: rev 2, type, props byte, note; Trans rev 9; Draw), v25 or v28."""
    r = miloinfo.R(d)
    r.p = start
    r.u32(); r.u32(); r.u32()
    if r.u32() != 2:
        raise ValueError("object rev")
    r.s()
    if d[r.p] != 0:
        raise ValueError("label has props")
    r.p += 1
    note = r.u32()
    r.p += note
    if r.u32() != 9:
        raise ValueError("trans rev")
    r.p += 96 + 4
    r.s()
    r.p += 1
    r.s()
    drev = r.u32()
    if drev not in (3, 4):
        raise ValueError(f"draw rev {drev}")
    if d[r.p] not in (0, 1):
        raise ValueError("showing byte")
    return r.p


BAND_NAME_MARKS = ("andname", "andName", "andLabel", "and_name")


def group_info(d, start):
    r = miloinfo.R(d)
    r.p = start
    grev = r.u32()
    assert grev == 14, grev
    assert r.u32() == 2          # Object rev
    r.s()                        # type
    assert d[r.p] == 0           # no props (bool)
    r.p += 1
    r.s()                        # note
    assert r.u32() == 4          # Animatable rev
    r.p += 8                     # frame, rate
    assert r.u32() == 9          # Trans rev
    r.p += 96                    # local + world xfm
    r.p += 4                     # constraint
    r.s()                        # target
    r.p += 1                     # preserve scale
    r.s()                        # parent
    drev = r.u32()
    assert drev in (3, 4), drev
    showing_off = r.p
    showing = d[r.p]
    assert showing in (0, 1), showing
    r.p += 1 + 16 + 4            # showing, sphere, order
    members = [r.s() for _ in range(r.u32())]
    return {"showing_off": showing_off, "showing": showing, "members": members}


if __name__ == "__main__":
    _, d = miloinfo.decompress(open(sys.argv[1], "rb").read())
    hdr = int(sys.argv[2]) if len(sys.argv) > 2 else 553
    for t, nm, s, e in base_objects(d, hdr):
        if t == "Group":
            g = group_info(d, s)
            print(f"{nm:36s} showing={g['showing']} @{g['showing_off']}  {len(g['members'])} members: "
                  + ", ".join(g["members"][:14]) + (" ..." if len(g["members"]) > 14 else ""))

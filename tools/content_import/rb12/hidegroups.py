"""Hide named Groups (RndDrawable showing -> 0) in an old (v25) milo, in place.

usage: hidegroups.py <learn roots ';'-joined> <file> <group name or glob>...
"""
import fnmatch
import glob
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
import miloinfo  # noqa: E402
from miloedit import Milo  # noqa: E402


def group_showing_off(d, start):
    """v25/v28 Group: rev, [Object], Anim, Trans, Draw -> showing offset."""
    r = miloinfo.R(d)
    r.p = start
    grev = r.u32() & 0xFFFF
    if grev > 7:
        orev = r.u32() & 0xFFFF
        r.s()                                  # type
        has_props = d[r.p]
        if has_props:
            raise ValueError("group has props")
        r.p += 1
        if orev > 0:
            r.s()                              # note
    arev = r.u32() & 0xFFFF
    if arev > 4:
        raise ValueError(f"anim rev {arev}")
    r.p += 8                                   # frame, rate (rev 4)
    trev = r.u32() & 0xFFFF
    if trev != 9:
        raise ValueError(f"trans rev {trev}")
    r.p += 96 + 4
    r.s()
    r.p += 1
    r.s()
    drev = r.u32() & 0xFFFF
    if drev not in (1, 2, 3, 4):
        raise ValueError(f"draw rev {drev}")
    if d[r.p] not in (0, 1):
        raise ValueError("showing byte")
    return r.p


def hide(path, patterns):
    m = Milo(path)
    d = m.stream()
    done = []
    for p, _, ents, end in dropobjs.headers(d):
        if p != 0:
            continue
        segs = dropobjs.segments(d, end, len(ents))
        ok = segs is not None and all(dropobjs.rev_ok(t, struct.unpack_from(">I", d, s)[0] & 0xFFFF)
                                      for (t, _, _, _), (s, _) in zip(ents, segs))
        if not ok:
            segs = dropobjs.walk_segments(d, end, ents)
        for (t, nm, _, _), (s, _) in zip(ents, segs):
            if t == "Group" and any(fnmatch.fnmatch(nm, pat) for pat in patterns):
                off = group_showing_off(d, s)
                if d[off] == 1:
                    m.splice(off, 1, b"\0")
                done.append(nm)
    if done:
        m.save(path)
    return done


if __name__ == "__main__":
    for root in sys.argv[1].split(";"):
        dropobjs.learn_revs(glob.glob(os.path.join(root, "**", "*.milo_xbox"), recursive=True))
    print(hide(sys.argv[2], sys.argv[3:]))

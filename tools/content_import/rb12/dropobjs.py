"""Remove objects of given classes from an old (RB1/RB2, v25) milo, in place,
including objects inside embedded (inlined) dirs.

A dir, top-level or embedded, is: header [rev, class, name, u32, u32, count,
(class, name)*count], then the dir's own data ending in ADDEADDE, then each object's
data in table order, each ending in ADDEADDE. Each dir is aligned on its own and every
object's leading rev is checked against the class's known revs before anything is cut.
"""
import collections
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import miloinfo  # noqa: E402
from miloedit import Milo  # noqa: E402

MARK = b"\xad\xde\xad\xde"
HDR = re.compile(rb"\x00\x00\x00[\x0a-\x1c]\x00\x00\x00[\x03-\x18]")
DIR_CLASS = re.compile(r"[A-Z]\w*Dir|Character|WorldInstance|CharClipSet")
# leading revs seen for each class in old files (learned by learn_revs); classes with
# none known fall back to "any small number"
KNOWN_REVS = collections.defaultdict(set)


def headers(d):
    """(offset, count_off, entries[(class, name, start, end)], table_end) for each dir table."""
    for m in HDR.finditer(d):
        p = m.start()
        if p != 0 and d[p - 4:p] != MARK:
            continue
        r = miloinfo.R(d)
        r.p = p + 4
        try:
            cls = r.s()
            if not DIR_CLASS.fullmatch(cls):
                continue
            r.s(); r.u32(); r.u32()
            count_off = r.p
            n = r.u32()
            if not 0 < n < 20000:
                continue
            ents = []
            for _ in range(n):
                st = r.p
                t, nm = r.s(), r.s()
                if not re.fullmatch(r"[A-Z][A-Za-z0-9]+", t):
                    raise ValueError
                ents.append((t, nm, st, r.p))
            yield p, count_off, ents, r.p
        except Exception:  # noqa: BLE001
            continue


def segments(d, table_end, n):
    """Object k's data range for a dir whose table ends at table_end."""
    marks = []
    i = d.find(MARK, table_end)
    while i != -1 and len(marks) < n + 1:
        marks.append(i)
        i = d.find(MARK, i + 4)
    if len(marks) < n + 1:
        return None
    return [(marks[k] + 4, marks[k + 1] + 4) for k in range(n)]


NESTING = {"WorldInstance", "RndDir", "WorldDir", "ObjectDir", "Character", "TexRenderer",
           "CharClipSet", "PanelDir"}


def walk_segments(d, table_end, ents):
    """Alignment that lets nesting-capable objects absorb extra markers: after one,
    skip segments until the next object's leading rev fits its class."""
    marks = []
    i = d.find(MARK, table_end)
    while i != -1:
        marks.append(i)
        i = d.find(MARK, i + 4)
    starts = [m + 4 for m in marks]
    out, j = [], 1          # starts[0] = first object (after the dir's own data)
    prev_nesting = False
    for t, _, _, _ in ents:
        if j >= len(starts):
            return None
        if prev_nesting:
            k = j
            while k < len(starts) and k < j + 4000 and not rev_ok(
                    t, struct.unpack_from(">I", d, starts[k - 1])[0] & 0xFFFF):
                k += 1
            if k >= len(starts):
                return None
            j = k
        out.append(starts[j - 1])
        prev_nesting = t in NESTING
        j += 1
    ranges = [(out[k], out[k + 1]) for k in range(len(out) - 1)]
    # last object ends at the marker following its start
    last_end = d.find(MARK, out[-1]) + 4
    ranges.append((out[-1], last_end))
    return ranges


def rev_ok(t, rev):
    known = KNOWN_REVS.get(t)
    return rev in known if known else rev < 100


def learn_revs(paths):
    """Per-class revs from top-level dirs whose alignment is unambiguous."""
    for f in paths:
        try:
            _, d = miloinfo.decompress(open(f, "rb").read())
        except Exception:  # noqa: BLE001
            continue
        for p, _, ents, end in headers(d):
            if p != 0:
                continue
            segs = segments(d, end, len(ents))
            if not segs:
                continue
            per = collections.defaultdict(set)
            for (t, _, _, _), (s, _) in zip(ents, segs):
                per[t].add(struct.unpack_from(">I", d, s)[0] & 0xFFFF)
            if all(len(v) == 1 for v in per.values()):
                for t, v in per.items():
                    KNOWN_REVS[t] |= v


def drop_classes(path, classes, out=None, names=()):
    """Drop every object of the given classes, and the objects named in names."""
    names = set(names)
    m = Milo(path)
    removed, skipped, done = [], [], set()
    while True:
        d = m.stream()
        target = None
        for h in headers(d):
            if h[0] in done:
                continue
            if classes & {t for t, _, _, _ in h[2]} or names & {nm for _, nm, _, _ in h[2]}:
                target = h        # keep the last (highest offset) one
        if target is None:
            break
        p, count_off, ents, end = target
        done.add(p)
        def valid(sg):
            return sg is not None and all(
                rev_ok(t, struct.unpack_from(">I", d, s)[0] & 0xFFFF) for (t, _, _, _), (s, _) in zip(ents, sg))
        segs = segments(d, end, len(ents))
        if not valid(segs):
            segs = walk_segments(d, end, ents)
        ok = valid(segs)
        if ok:
            # a dropped object must not swallow a nested marker run: its range has to
            # end right after its own first marker
            for k, e in enumerate(ents):
                if (e[0] in classes or e[1] in names) and d.find(MARK, segs[k][0]) + 4 != segs[k][1]:
                    ok = False
        if not ok:
            skipped.append(p)
            continue
        gone = [k for k, e in enumerate(ents) if e[0] in classes or e[1] in names]
        for k in reversed(gone):
            m.delete_range(*segs[k])
        for k in reversed(gone):
            m.splice(ents[k][2], ents[k][3] - ents[k][2], b"")
        m.splice(count_off, 4, struct.pack(">I", len(ents) - len(gone)))
        removed += [(ents[k][0], ents[k][1]) for k in gone]
        done = set()   # offsets moved; re-scan (the edited dir no longer matches)
    if removed:
        m.save(out or path)
    return removed, skipped

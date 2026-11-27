"""Turn RB1/RB2 CharClipFilter objects into empty CharClipGroups, in place.

usage: clipfilter.py <x_rbN world dir (rev learning)> <file.milo_xbox> [...]
RB3 has no CharClipFilter class: a clip set holding one (the EQ displays' eq_parsers.milo,
eq_bass.milo...) calls an unregistered factory (0x3F000000) and the game stops. Cutting the
object out of the clip set's embedded dir left the clips after it misaligned (CharClip::Load
read a garbage string). So each one stays, same name, same place, as an empty CharClipGroup
(rev 2: Object rev 2, no type, no props, no note, no clips, flags 0) - a class RB3 has, which
nothing looks up by that name.
"""
import glob
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
from miloedit import Milo, bstr  # noqa: E402

EMPTY_GROUP = (struct.pack(">II", 2, 2) + bstr("") + b"\0" + bstr("")   # rev, Object: rev, type, props, note
               + struct.pack(">I", 0) + struct.pack(">I", 0) + struct.pack(">I", 0)  # clips, flags, unused
               + dropobjs.MARK)


def fix(path):
    m = Milo(path)
    d = m.stream()
    edits = []
    for _, _, ents, end in dropobjs.headers(d):
        segs = dropobjs.segments(d, end, len(ents))
        if segs is None or not all(dropobjs.rev_ok(t, struct.unpack_from(">I", d, s)[0] & 0xFFFF)
                                   for (t, _, _, _), (s, _) in zip(ents, segs)):
            segs = dropobjs.walk_segments(d, end, ents)
        if not segs:
            continue
        for (t, nm, tst, _), (s, e) in zip(ents, segs):
            if t == "CharClipFilter" and d.find(dropobjs.MARK, s) + 4 == e:
                edits.append((s, e, tst, nm))
    for s, e, tst, nm in sorted(edits, reverse=True):
        m.splice(s, e - s, EMPTY_GROUP)
        m.splice(tst, 4 + len("CharClipFilter"), bstr("CharClipGroup"), expect=bstr("CharClipFilter"))
    if edits:
        m.save(path)
    return [nm for _, _, _, nm in edits]


def drop_tail(path, classes):
    """Drop top-level objects of these classes when they're the last in the table (RB2's
    eq_parsers.milo: six MidiParsers after seven CharClipSets). The clip sets nest markers of
    their own, so dropobjs can only guess where each object starts, and its cut there shifted
    the clips; the last k objects (no nesting) are exactly the last k marker segments."""
    m = Milo(path)
    d = m.stream()
    p, count_off, ents, end = next(h for h in dropobjs.headers(d) if h[0] == 0)
    k = 0
    while k < len(ents) and ents[len(ents) - 1 - k][0] in classes:
        k += 1
    if not k or any(t in classes for t, _, _, _ in ents[:len(ents) - k]):
        return []
    marks = []
    i = d.find(dropobjs.MARK)
    while i != -1:
        marks.append(i)
        i = d.find(dropobjs.MARK, i + 4)
    if marks[-1] + 4 != len(d):
        raise ValueError(f"{path}: doesn't end with a marker")
    cut = marks[-1 - k] + 4
    gone = ents[len(ents) - k:]
    m.delete_range(cut, len(d))
    m.splice(gone[0][2], gone[-1][3] - gone[0][2], b"")
    m.splice(count_off, 4, struct.pack(">I", len(ents) - k))
    m.save(path)
    return [nm for _, nm, _, _ in gone]


def main():
    dropobjs.learn_revs(glob.glob(os.path.join(sys.argv[1], "**", "*.milo_xbox"), recursive=True))
    for f in sys.argv[2:]:
        print(f, fix(f))


if __name__ == "__main__":
    main()

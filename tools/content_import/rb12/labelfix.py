"""Give RB1/RB2 BandLabels their font by name, the way RB3's labels name it.

usage: labelfix.py <x_rb1 or x_rb2 world dir (rev learning)> <file.milo_xbox> [...]
An old BandLabel (rev 15, UILabel 12 or 8, UIComponent 1) names its font only as its object
type ("stoclet"). RB3 upgrades such a label by taking the type as the resource name
(UIComponent::PostLoad), but its SetType drops a type BandLabel's class doesn't list (RB3 lists
only "dev"), so no font loads, UILabel::Font reads a null resource and the game crashes.
UIComponent rev 2 stores the resource name itself, after the two nav pointers: each label gets
rev 2 and its type as resource name, so RB3 loads ui/resource/fonts/<type>.milo (labelfonts.py
puts RB1/RB2's fonts there; "default" is RB3's own).
Layout read: BandLabel rev, UILabel rev, UIComponent rev, Object (rev 2, type, props byte,
note), Trans (rev 9: two matrices, constraint, target, preserve-scale byte, parent), Draw (rev 3:
showing byte, sphere, order), nav right, nav down.
"""
import glob
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
import miloinfo  # noqa: E402
from miloedit import Milo, bstr  # noqa: E402


def nav_end(blob):
    """(UIComponent rev offset, type, offset after nav down) of an old BandLabel, or None."""
    r = miloinfo.R(blob)
    if r.u32() != 15:
        return None
    r.u32()
    comp_at = r.p
    if r.u32() != 1:
        return None
    if r.u32() != 2:
        return None
    typ = r.s()
    if blob[r.p] != 0:          # type props: none in any venue label
        return None
    r.p += 1
    note = r.u32()              # note
    r.p += note
    if r.u32() != 9:            # Trans
        return None
    r.p += 96 + 4
    r.s()
    r.p += 1
    r.s()
    if r.u32() != 3:            # Draw
        return None
    if blob[r.p] not in (0, 1):
        return None
    r.p += 1 + 16 + 4
    r.s()
    r.s()
    return comp_at, typ, r.p


def fix_labels(path, fonts=None):
    """Rewrite every old BandLabel in the file (embedded dirs too) -> [(name, font)].
    fonts: type -> resource name to use instead of the type (an RB3 font)."""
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
        for (t, nm, _, _), (s, e) in zip(ents, segs):
            if t != "BandLabel":
                continue
            hit = nav_end(d[s:e])
            if hit and hit[1]:
                edits.append((s, nm) + hit)
    done = []
    for s, nm, comp_at, typ, at in sorted(edits, reverse=True):
        typ = (fonts or {}).get(typ, (fonts or {}).get("*", typ))
        m.splice(s + at, 0, bstr(typ))
        m.splice(s + comp_at, 4, struct.pack(">I", 2), expect=struct.pack(">I", 1))
        done.append((nm, typ))
    if done:
        m.save(path)
    return done


def main():
    dropobjs.learn_revs(glob.glob(os.path.join(sys.argv[1], "**", "*.milo_xbox"), recursive=True))
    for f in sys.argv[2:]:
        print(f, fix_labels(f))


if __name__ == "__main__":
    main()

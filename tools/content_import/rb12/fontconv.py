"""RB1/RB2 label fonts as Rock Band 3 font resources (UILabelDir).

usage: fontconv.py <rb3 template font .milo_xbox (gangly)> <rb2 font .milo_xbox> <out .milo_xbox>
(as a module: convert(template, src, out) -> the text object's name)

RB2 keeps a label font as a PanelDir holding Tex, Mat, Font and Text; RB3's label loads its
font file as a UILabelDir and asks it for its text object (UILabelDir::TextObj), so RB2's file
loads but gives no text object and the label crashes. The new file is RB3's UILabelDir (the
template's header and RndDir data) at UILabelDir rev 2, which names its text object instead of
generating fonts (rev 8 and up add RB3's font importer): RndDir data, text object, focus anim,
pulse anim, default colour, five state colours. The objects are RB2's, as they are (RB3 loads
their old revisions).
Template layout (gangly, UILabelDir rev 9): rev, RndDir data, 65 bytes of label fields (all
empty in gangly), then the importer, which starts with its own rev 9 followed by flag bytes.
"""
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import outfitmilo  # noqa: E402
from miloedit import Milo, bstr  # noqa: E402

LABEL_FIELDS_REV9 = 10 * 4 + 1 + 4 + 5 * 4   # 10 object names, allow-edit bool, default colour, 5 colours
IMPORTER = b"\x00\x00\x00\x09\x01\x01"


def rnd_dir_data(template_dir_data):
    if template_dir_data[:4] != b"\x00\x00\x00\x09":
        raise ValueError("template isn't UILabelDir rev 9")
    imp = template_dir_data.find(IMPORTER, 4)
    end = imp - LABEL_FIELDS_REV9
    if imp < 0 or template_dir_data[end:imp].strip(b"\0"):
        raise ValueError("template's label fields aren't where expected (or not empty)")
    return template_dir_data[4:end]


def objects(path):
    """[[class, name, bytes]] of an RB2 font file (a PanelDir with its objects)."""
    m = Milo(path)
    d = m.stream()
    import dropobjs  # noqa: E402
    p, _, ents, end = next(h for h in dropobjs.headers(d) if h[0] == 0)
    segs = dropobjs.segments(d, end, len(ents))
    if not segs or segs[-1][1] != len(d):
        raise ValueError(f"{path}: objects don't split at markers")
    return [[t, nm, d[s:e]] for (t, nm, _, _), (s, e) in zip(ents, segs)]


def convert(template, src, out):
    t = outfitmilo.load(template)
    objs = objects(src)
    text = next(nm for c, nm, _ in objs if c == "Text")
    dir_data = (struct.pack(">I", 2) + rnd_dir_data(t.dir_data) + bstr(text) + bstr("") + bstr("")
                + bstr("") + bstr("") * 5 + outfitmilo.MARK)
    head = t.head
    r = 4
    r += 4 + struct.unpack_from(">I", head, r)[0]            # class name
    n = struct.unpack_from(">I", head, r)[0]
    dname = head[r + 4:r + 4 + n].decode()
    prefix = head[:t.count_off - 8]
    table = prefix + struct.pack(">II", 2 * (len(objs) + 1), sum(len(nm) + 1 for _, nm, _ in objs) + len(dname) + 1) \
        + struct.pack(">I", len(objs)) + b"".join(bstr(c) + bstr(nm) for c, nm, _ in objs)
    # blocks end only after objects, and the first holds the table, the dir data and the first
    # object (the retail ChunkStream moves to the next block only between objects)
    parts = [bytes(table) + dir_data + objs[0][2]] + [b for _, _, b in objs[1:]]
    m = t.milo
    m.blocks = []
    for b in parts:
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        raw = c.compress(b) + c.flush()
        if m.magic == 0xCDBEDEAF:
            raw = struct.pack("<I", len(b)) + raw
        m.blocks.append([raw, 0, b])
    m.maxsz = max(len(b) for b in parts)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    m.save(out)
    return text


def main():
    print(convert(*sys.argv[1:4]))


if __name__ == "__main__":
    main()

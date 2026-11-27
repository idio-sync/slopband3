"""Read an outfit item's milo (RB2 v25 or RB3 v28 Character dir) as header + dir data + objects.

An outfit milo is a Character dir: [header + object table][dir's own data][object]*, each
object ending in ADDEADDE. RB3's dir data nests inlined objects with markers of their own, so
the objects are taken as the LAST n marker segments, and each one's leading rev is checked.

load(path) -> Outfit(magic, milo, head, count_off, dir_data, objs=[[cls, name, bytes]])
tex10_to_11(blob) -> an RB2 Tex (rev 10) as RB3's rev 11: one 0 byte more after the path's
                     fields (checked on every texture RB2 and RB3 share: identical otherwise)
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
from miloedit import Milo  # noqa: E402

MARK = dropobjs.MARK
# leading revs seen in RB2 (v25) and RB3 (v28) outfit milos
REVS = {"Tex": {10, 11}, "Mat": {0x2f, 0x44}, "Mesh": {0x22, 0x26}, "MeshDeform": {0},
        "OutfitConfig": {3, 0x1b}, "ColorPalette": {1}, "Trans": {7, 9}}


class Outfit:
    pass


def load(path):
    m = Milo(path)
    d = m.stream()
    p, count_off, ents, table_end = next(h for h in dropobjs.headers(d) if h[0] == 0)
    marks = []
    i = d.find(MARK, table_end)
    while i != -1:
        marks.append(i)
        i = d.find(MARK, i + 4)
    n = len(ents)
    if len(marks) < n + 1 or marks[-1] + 4 != len(d):
        raise ValueError(f"{path}: markers don't fit")
    starts = [mk + 4 for mk in marks[-(n + 1):-1]]
    ends = [mk + 4 for mk in marks[-n:]]
    o = Outfit()
    o.magic, o.milo, o.head, o.count_off = m.magic, m, d[:table_end], count_off
    o.dir_data = d[table_end:starts[0]]
    o.objs = []
    for (t, nm, _, _), st, en in zip(ents, starts, ends):
        rev = struct.unpack_from(">I", d, st)[0] & 0xFFFF
        if t in REVS and rev not in REVS[t]:
            raise ValueError(f"{path}: {t} {nm} rev {rev}")
        o.objs.append([t, nm, d[st:en]])
    return o


def tex_path_end(blob):
    """Offset just past a Tex's file path: rev, Object (u32 2, type str, u32 0, byte 0), w h bpp,
    path (laid out the same in RB2 and RB3)."""
    p = 4
    p += 4                                      # Object rev 2
    n = struct.unpack_from(">I", blob, p)[0]    # type string
    p += 4 + n
    p += 4 + 1                                  # no props
    p += 12                                     # w, h, bpp
    n = struct.unpack_from(">I", blob, p)[0]
    return p + 4 + n


def tex10_to_11(blob):
    rev = struct.unpack_from(">I", blob, 0)[0]
    if rev == 11:
        return blob
    if rev != 10:
        raise ValueError(f"Tex rev {rev}")
    at = tex_path_end(blob) + 9
    return struct.pack(">I", 11) + blob[4:at] + b"\x00" + blob[at:]


def white_keep_alpha(blob):
    """An RB2 design texture (DXT5) as an RB3 interp texture: the same alpha, every pixel white.
    RB3's interp alpha marks where a garment keeps its texture's own colours instead of the
    player's (tshirtdeath_phase: opaque over the print only); RB2 kept that in its design
    texture's alpha. Each DXT5 block is 8 bytes of alpha, then a colour block, here made white
    (both endpoints 0xFFFF, indices 0). None if the texture isn't DXT5. Returns rev 11."""
    b = bytearray(tex10_to_11(blob))
    at = tex_path_end(b) + 10
    enc = struct.unpack_from(">I", b, at + 2)[0]
    if enc != 24:
        return None
    mips = b[at + 6]
    w, h = struct.unpack_from(">HH", b, at + 7)
    p = at + 32
    for _ in range(mips + 1):
        for _ in range(max(1, w // 4) * max(1, h // 4)):
            b[p + 8:p + 16] = b"\xff\xff\xff\xff\x00\x00\x00\x00"
            p += 16
        w, h = w // 2, h // 2
    if b[p:p + 4] != MARK or p + 4 != len(b):
        raise ValueError("Tex blocks don't end at the object's end")
    return bytes(b)


def plain_mask(blob):
    """A DXT5 mask texture made uniform: white, alpha 0 (the player's first colour everywhere;
    RB3 masks are white with the second colour's parts in alpha, tanktop_prismaticcheetah's
    spots), for a template whose mask has its own print's pattern under a design that had none
    in RB2. Returns rev 11."""
    b = bytearray(tex10_to_11(blob))
    at = tex_path_end(b) + 10
    enc = struct.unpack_from(">I", b, at + 2)[0]
    if enc != 24:
        raise ValueError(f"mask encoding {enc}")
    mips = b[at + 6]
    w, h = struct.unpack_from(">HH", b, at + 7)
    p = at + 32
    for _ in range(mips + 1):
        for _ in range(max(1, w // 4) * max(1, h // 4)):
            b[p:p + 16] = b"\x00" * 8 + b"\xff\xff\xff\xff\x00\x00\x00\x00"   # alpha 0; white
            p += 16
        w, h = w // 2, h // 2
    if b[p:p + 4] != MARK or p + 4 != len(b):
        raise ValueError("Tex blocks don't end at the object's end")
    return bytes(b)


def tex_pixels(blob):
    """The part of a Tex after its path's fields (bitmap header + pixels), rev 10 or 11."""
    rev = struct.unpack_from(">I", blob, 0)[0]
    return blob[tex_path_end(blob) + (10 if rev == 11 else 9):]

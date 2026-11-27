"""Build a "classic" sound bank: Rock Band 3's bank with the cues it shares with an old game
replaced by the old game's, plus the old objects those cues use. RB3-only cues stay RB3's.

usage: sfxgraft.py <rb3 bank> <old bank> <out bank> [--report]
Both banks keep one object per container block (block 0 = header and object table,
block 1 = the directory's own data), so the new bank is built block by block: RB3's table
with replaced objects swapped for the old game's bytes and the old objects they need added.
Every object loads by its own revision (RB3 reads Sfx rev >= 2, sequences, SynthSample 5).
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
from miloedit import STORED, Milo, bstr  # noqa: E402
import zlib  # noqa: E402

MARK = b"\xAD\xDE\xAD\xDE"

# the revisions RB1/RB2/RB3 sound banks use (miloinfo --revs), so a split is checked exactly
for _cls, _revs in {"Sfx": {9, 12}, "SynthSample": {5}, "RandomGroupSeq": {1, 2},
                    "SerialGroupSeq": {1}, "ParallelGroupSeq": {1, 2}, "WaitSeq": {2},
                    "RandomIntervalGroupSeq": {1, 2}, "SfxMap": {1}}.items():
    dropobjs.KNOWN_REVS[_cls] |= _revs


def load(path):
    """The bank's header + table, its own data, and each object's bytes (split at the ADDEADDE
    each object ends with, every object's revision checked so a marker inside sample data
    can't split one)."""
    m = Milo(path)
    s = m.stream()
    p, count_off, ents, table_end = next(h for h in dropobjs.headers(s) if h[0] == 0)
    segs = dropobjs.segments(s, table_end, len(ents))
    bad = [nm for (t, nm, _, _), (st, _) in zip(ents, segs or [])
           if not dropobjs.rev_ok(t, struct.unpack_from(">I", s, st)[0] & 0xFFFF)]
    if segs is None or bad or segs[-1][1] != len(s):
        raise ValueError(f"{path}: objects don't split cleanly at markers ({bad[:5]})")
    dir_data = s[table_end:segs[0][0]]
    objs = {nm: (t, s[st:en]) for (t, nm, _, _), (st, en) in zip(ents, segs)}
    return m, [s[:table_end], dir_data], count_off, [(t, nm) for t, nm, _, _ in ents], objs


def names_in(blob, names):
    return {n for n in names if bstr(n) in blob}


def clamp_pans(blob, sample_names):
    """An old Sfx's maps (SfxMap: sample, volume, pan, transpose, fx core, ADSR) with pans
    past +-1 brought to +-1: RB2 spreads a stereo pair at +-2 (rp_deployed_*), which RB3's
    mixer plays silent; RB3's own maps use +-1. Returns (blob, maps changed)."""
    b = bytearray(blob)
    changed = 0
    for nm in sample_names:
        tag = bstr(nm)
        i = b.find(tag)
        while i != -1:
            p = i + len(tag) + 4          # volume, then pan
            if p + 4 <= len(b):
                pan = struct.unpack_from(">f", b, p)[0]
                if 1.0 < abs(pan) < 16.0:
                    struct.pack_into(">f", b, p, 1.0 if pan > 0 else -1.0)
                    changed += 1
            i = b.find(tag, i + 1)
    return bytes(b), changed


def build(rb3_path, old_path):
    m3, data3, count_off, order3, objs3 = load(rb3_path)
    _, _, _, order2, objs2 = load(old_path)
    replace = [nm for nm, (t, _) in objs3.items() if nm in objs2 and objs2[nm][0] == t]
    clash = [nm for nm, (t, _) in objs3.items() if nm in objs2 and objs2[nm][0] != t]
    # old objects the replacements need, transitively
    need, todo = set(), list(replace)
    old_names = set(objs2)
    while todo:
        nm = todo.pop()
        for r in names_in(objs2[nm][1], old_names) - {nm}:
            if r not in objs3 and r not in need:
                need.add(r)
                todo.append(r)
    add = [(t, nm) for t, nm in order2 if nm in need]
    samples2 = [nm for nm, (t, _) in objs2.items() if t == "SynthSample"]
    pans = 0
    for nm in list(objs2):
        t, blob = objs2[nm]
        if t == "Sfx" and (nm in replace or nm in need):
            blob, n = clamp_pans(blob, samples2)
            objs2[nm] = (t, blob)
            pans += n
    print(f"  pans brought to +-1 in old Sfx maps: {pans}")
    # RB3-only objects that now refer to a replaced name (they'd get the old game's)
    kept = [nm for nm in objs3 if nm not in replace]
    touched = {nm: sorted(names_in(objs3[nm][1], set(replace)) - {nm}) for nm in kept}
    touched = {k: v for k, v in touched.items() if v}
    entries = order3 + add
    # the two sizes before the count are what the loader allocates its name tables with:
    # hash slots 2 * (objects + 1), and the names' bytes with NULs, the dir's own name included
    head = bytearray(data3[0][:count_off])
    dir_name_len = struct.unpack_from(">I", head, 4 + 4 + struct.unpack_from(">I", head, 4)[0])[0]
    struct.pack_into(">II", head, count_off - 8, 2 * (len(entries) + 1),
                     sum(len(nm) + 1 for _, nm in entries) + dir_name_len + 1)
    table = bytes(head) + struct.pack(">I", len(entries)) + b"".join(
        bstr(t) + bstr(nm) for t, nm in entries)
    blocks = [table, data3[1]] + [objs2[nm][1] if nm in replace else objs3[nm][1] for _, nm in order3] \
        + [objs2[nm][1] for _, nm in add]
    return m3, blocks, replace, add, clash, touched


def chunk(parts, target=0x20000):
    """Container blocks from [table, dir data, object, ...]. Retail moves to the next block only
    where the loader polls between objects, so a block may end only after an object, and the
    first block holds the table, the dir's data and at least the first object (as RB3's own
    banks are laid out); objects are grouped up to about `target` bytes."""
    out, cur = [], parts[0] + parts[1]
    for i, obj in enumerate(parts[2:]):
        cur += obj
        if len(cur) >= target or i == len(parts) - 3:
            out.append(cur)
            cur = b""
    if cur:
        out.append(cur)
    return out


def save(m, blocks, path):
    blocks = chunk(blocks)
    m.blocks = []
    for b in blocks:
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        raw = c.compress(b) + c.flush()
        if m.magic == 0xCDBEDEAF:
            raw = struct.pack("<I", len(b)) + raw
        m.blocks.append([raw, 0, b])
    m.maxsz = max(len(b) for b in blocks)
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    m.save(path)


def main():
    rb3, old, out = sys.argv[1:4]
    m, blocks, replace, add, clash, touched = build(rb3, old)
    save(m, blocks, out)
    print(f"{out}: {len(blocks) - 2} objects; replaced {len(replace)}, added {len(add)} from the old bank")
    if clash:
        print("  same name, other class (kept RB3's): " + " ".join(clash))
    for k, v in touched.items():
        print(f"  RB3-only {k} refers to replaced {' '.join(v)}")
    if "--report" in sys.argv:
        print("  replaced: " + " ".join(sorted(replace)))
        print("  added: " + " ".join(nm for _, nm in add))


if __name__ == "__main__":
    main()

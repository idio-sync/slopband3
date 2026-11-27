"""RB3's skeleton rest pose: every bone Trans in char/main/gen/skeleton.milo_xbox (its
inlined skeleton_unshared.milo, "uniq0"), as JSON name -> {parent, local, world}.
Matrices are Milo's 3x4 row-vector ones (rows 0-2 the axes, row 3 the position), Z up,
in inches. glTF joints named like these bones bind to the game's bones.

usage: python -I rb3skel.py <skeleton.milo_xbox> <out.json> <rb12_probe tools dir>
(the tools dir holds miloinfo.py and venuemap.py: the main checkout's out/rb12_probe/tools)"""
import json
import os
import struct
import sys

if len(sys.argv) != 4:
    raise SystemExit(__doc__)
sys.path.insert(0, os.path.abspath(sys.argv[3]))
import miloinfo  # noqa: E402
import venuemap  # noqa: E402


def read(path):
    _, d = miloinfo.decompress(open(path, 'rb').read())
    hdr = d.find(b'\x00\x00\x00\x1c\x00\x00\x00\x09Character\x00\x00\x00\x05uniq0')
    if hdr < 0:
        raise SystemExit('no inlined uniq0 Character dir: not RB3\'s skeleton.milo_xbox?')
    out = {}
    for cls, name, start, _ in venuemap.base_objects(d, hdr):
        if cls != 'Trans' or start is None:
            continue
        r = miloinfo.R(d)
        r.p = start
        assert r.u32() == 9, name      # Trans rev
        assert r.u32() == 2, name      # Object rev
        r.s()                          # type
        assert d[r.p] == 0, name       # no props
        r.p += 1
        r.s()                          # note
        loc = struct.unpack_from('>12f', d, r.p)
        r.p += 48
        wld = struct.unpack_from('>12f', d, r.p)
        r.p += 48
        r.u32()                        # constraint
        r.s()                          # target
        r.p += 1                       # preserve scale
        out[name] = {'parent': r.s(), 'local': loc, 'world': wld}
    return out


if __name__ == '__main__':
    bones = read(sys.argv[1])
    json.dump(bones, open(sys.argv[2], 'w'), indent=1)
    print(f'{len(bones)} bones -> {sys.argv[2]}')

"""Are two games' sound banks' samples the same audio? Compares SynthSample objects by name.

usage: samplecmp.py <extract root> <bank> <game a> <game b>   e.g. ... ingame_bank rb2 rb3
For each SynthSample in both: object size and a hash of its last 2 KB (the audio's tail; headers
differ between revisions, the audio sits at the end). Same tail = same audio.
Also lists, per shared Sfx cue, which samples it plays in each game.
"""
import hashlib
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
import miloinfo  # noqa: E402


def objects(path):
    d = miloinfo.decompress(open(path, "rb").read())[1]
    out = {}
    for p, _, ents, end in dropobjs.headers(d):
        if p != 0:
            continue
        segs = dropobjs.segments(d, end, len(ents))
        ok = segs is not None and all(
            dropobjs.rev_ok(t, struct.unpack_from(">I", d, s)[0] & 0xFFFF)
            for (t, _, _, _), (s, _) in zip(ents, segs))
        if not ok:
            segs = dropobjs.walk_segments(d, end, ents)
        for (t, nm, _, _), (s, e) in zip(ents, segs):
            out[nm] = (t, d[s:e])
    return out


def tail(blob):
    return hashlib.md5(blob[-2048:]).hexdigest()[:10]


def main():
    root, bank, ga, gb = sys.argv[1:5]
    a = objects(os.path.join(root, f"x_{ga}", "sfx", "gen", f"{bank}.milo_xbox"))
    b = objects(os.path.join(root, f"x_{gb}", "sfx", "gen", f"{bank}.milo_xbox"))
    same = diff = 0
    rows = []
    for nm in sorted(set(a) & set(b)):
        if a[nm][0] != "SynthSample" or b[nm][0] != "SynthSample":
            continue
        sa, sb = a[nm][1], b[nm][1]
        eq = tail(sa) == tail(sb)
        same += eq
        diff += not eq
        rows.append(f"  {'same' if eq else 'DIFF'}  {nm:40s} {len(sa):8d} {len(sb):8d}")
    only_a = sorted(n for n, (t, _) in a.items() if t == "SynthSample" and n not in b)
    only_b = sorted(n for n, (t, _) in b.items() if t == "SynthSample" and n not in a)
    print(f"{bank}: samples in both {same + diff}: same audio {same}, different {diff}; "
          f"only {ga} {len(only_a)}, only {gb} {len(only_b)}")
    print("\n".join(rows))
    print(f"only {ga}: " + " ".join(only_a))
    print(f"only {gb}: " + " ".join(only_b))
    # samples of every sample name, across both: same audio under another name?
    tails_b = {tail(blob): n for n, (t, blob) in b.items() if t == "SynthSample"}
    renamed = [(n, tails_b[tail(blob)]) for n, (t, blob) in a.items()
               if t == "SynthSample" and n in only_a and tail(blob) in tails_b]
    print(f"{ga} samples found in {gb} under another name: {len(renamed)} " +
          " ".join(f"{x}={y}" for x, y in renamed[:40]))


if __name__ == "__main__":
    main()

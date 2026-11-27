"""Mat/Tex names an old set references that neither it nor the files the graft attaches define.

usage: missingrefs.py <game>/world/venue <x_rbN world dir> rbN class name
Prints each missing name and whether the old parent scene (<class>.milo) defines it.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
import miloinfo  # noqa: E402

REF = re.compile(rb"[\x01-\x7f]\x00\x00\x00([\w\-. ]+\.(?:mat|tex))")


def load(path):
    return miloinfo.decompress(open(path, "rb").read())[1]


def defined(d):
    out = set()
    for _, _, ents, _ in dropobjs.headers(d):
        out |= {nm for _, nm, _, _ in ents}
    return out


def refs(d):
    out = set()
    for m in re.finditer(rb"\x00\x00\x00([\x05-\x50])([\w\-. ]+?\.(?:mat|tex))", d):
        n = m.group(2)
        if m.group(1)[0] == len(n):
            out.add(n.decode("latin-1"))
    return out


def main():
    venue_root, xworld, g, cls, name = sys.argv[1:6]
    files = [os.path.join(venue_root, g, cls, name, "gen", name + ".milo_xbox"),
             os.path.join(venue_root, g, cls, "gen", cls + "_geom.milo_xbox")]
    files = [f for f in files if os.path.exists(f)]
    have, want = set(), set()
    for f in files:
        d = load(f)
        have |= defined(d)
        if f == files[0]:
            want |= refs(d)
    parent = os.path.join(xworld, cls, "gen", cls + ".milo_xbox")
    pdef = defined(load(parent)) if os.path.exists(parent) else set()
    miss = sorted(want - have)
    print(f"{g} {name}: {len(want)} refs, {len(miss)} missing, {len(set(miss) & pdef)} in parent")
    for n in miss:
        print("   ", n, "(parent)" if n in pdef else "")


if __name__ == "__main__":
    main()

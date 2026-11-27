"""Drop classes RB3 can't load or draw from every old milo in a tree.

usage: labelpass.py <learn roots ';'-joined> <game>/world/venue/rb1 [<...>/rb2 ...]
Skips the parent scenes (<class>.milo, never loaded by a graft).
Label3d, Distort: not registered in RB3. (BandLabel was dropped too until 2026-11-20 for its
null-font crash; labelfix.py + labelfonts.py now give it a font RB3 loads.)
MidiParser: not registered when venues load. (Flare was dropped too until 2026-11-20: its white
quads were materials the dropped parent scene held; lightmats.py now brings those in.)
"""
import glob
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
import miloinfo  # noqa: E402

DROP = {"Label3d", "Distort", "MidiParser"}
PARENTS = {"small_club", "big_club", "arena", "theater", "video", "blank"}


def main():
    for learn_root in sys.argv[1].split(";"):   # e.g. "<x_rb1>/world;<x_rb2>/world"
        dropobjs.learn_revs(glob.glob(os.path.join(learn_root, "**", "*.milo_xbox"), recursive=True))
    for tree in sys.argv[2:]:
        for f in sorted(glob.glob(os.path.join(tree, "**", "*.milo_xbox"), recursive=True)):
            if os.path.basename(f)[:-len(".milo_xbox")] in PARENTS:
                continue
            if not any(c.encode() in miloinfo.decompress(open(f, "rb").read())[1] for c in DROP):
                continue
            removed, skipped = dropobjs.drop_classes(f, DROP)
            rel = os.path.relpath(f, os.path.dirname(tree))
            print(f"{rel}: dropped {len(removed)} {sorted(set(t for t, _ in removed))}"
                  + (f"  SKIPPED dirs at {skipped}" if skipped else ""))


if __name__ == "__main__":
    main()

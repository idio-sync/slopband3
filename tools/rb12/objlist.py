"""List an outfit milo's objects (class, name, size) and the names its dir data mentions.

usage: objlist.py <milo> [...]
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import outfitmilo  # noqa: E402


def main():
    for path in sys.argv[1:]:
        o = outfitmilo.load(path)
        print(f"== {path}")
        print(f"  dir data {len(o.dir_data)} bytes, names:",
              sorted({m.decode() for m in re.findall(rb"[A-Za-z0-9_\-]{2,60}\.[a-z]{2,5}", o.dir_data)}))
        for t, nm, b in o.objs:
            print(f"  {t:20s} {nm:40s} {len(b)}")


if __name__ == "__main__":
    main()

"""Hex dump an outfit milo's dir data (or a window of it around a name).

usage: dirdump.py <milo> [needle [before after]]
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import outfitmilo  # noqa: E402


def dump(b, base=0):
    for i in range(0, len(b), 16):
        row = b[i:i + 16]
        print(f"{base + i:08x}  {row.hex(' '):48s}  {''.join(chr(c) if 32 <= c < 127 else '.' for c in row)}")


def main():
    o = outfitmilo.load(sys.argv[1])
    d = o.dir_data
    if len(sys.argv) > 2:
        needle = sys.argv[2].encode()
        before = int(sys.argv[3]) if len(sys.argv) > 3 else 256
        after = int(sys.argv[4]) if len(sys.argv) > 4 else 256
        i = d.find(needle)
        while i != -1:
            print(f"-- at {i:#x}")
            s = max(0, i - before)
            dump(d[s:i + after], s)
            i = d.find(needle, i + 1)
    else:
        dump(d)


if __name__ == "__main__":
    main()

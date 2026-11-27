"""Print the object table of an inlined subdir in an outfit milo's dir data.

usage: subtable.py <milo> <subdir class> <subdir name>
Looks for bstr(class) bstr(name) u32 u32 u32 count, then count (class, name) pairs.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import outfitmilo  # noqa: E402


def bstr(s):
    return struct.pack(">I", len(s)) + s.encode()


def main():
    o = outfitmilo.load(sys.argv[1])
    d = o.dir_data
    key = bstr(sys.argv[2]) + bstr(sys.argv[3])
    i = d.find(key)
    if i < 0:
        sys.exit("not found")
    p = i + len(key)
    a, b, n = struct.unpack_from(">III", d, p)
    print(f"at {i:#x}: sizes {a} {b}, {n} objects")
    p += 12
    from collections import Counter
    classes = Counter()
    for _ in range(n):
        ln = struct.unpack_from(">I", d, p)[0]
        cls = d[p + 4:p + 4 + ln].decode()
        p += 4 + ln
        ln = struct.unpack_from(">I", d, p)[0]
        nm = d[p + 4:p + 4 + ln].decode()
        p += 4 + ln
        classes[cls] += 1
        print(f"  {cls:16s} {nm}")
    print(classes)


if __name__ == "__main__":
    main()

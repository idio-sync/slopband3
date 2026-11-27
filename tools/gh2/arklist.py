"""Parse a decrypted ARK v3/v5 header.

usage:
  arklist.py list <hdr.dec>                   -> "offset size path" lines
  arklist.py extract <hdr.dec> <ark dir> <out dir> <glob...>
     (ark dir holds main_*.ark / main_xbox_*.ark already extracted)
"""
import fnmatch
import os
import struct
import sys


def parse(buf):
    p = 0

    def u32():
        nonlocal p
        v = struct.unpack_from("<I", buf, p)[0]
        p += 4
        return v

    ver = u32()
    if ver >= 6:
        u32()       # key count (1)
        p += 16     # 16-byte key
    nark = u32()
    nark2 = u32()
    sizes = [u32() for _ in range(nark2)]
    ark_names = []
    if ver >= 5:
        for _ in range(u32()):
            n = u32()
            ark_names.append(buf[p:p + n].decode("latin-1"))
            p += n
    if ver >= 6:
        c = u32()
        p += 4 * c  # per-ark values
    strsize = u32()
    strtab = buf[p:p + strsize]
    p += strsize
    offs = [u32() for _ in range(u32())]

    def s(i):
        o = offs[i]
        return strtab[o:strtab.index(b"\0", o)].decode("latin-1")

    entries = []
    for _ in range(u32()):
        if ver >= 5:
            off = struct.unpack_from("<Q", buf, p)[0]
            p += 8
        else:
            off = u32()
        name, d, size, inflated = u32(), u32(), u32(), u32()
        path = (s(d) + "/" + s(name)) if s(d) else s(name)
        entries.append((off, size, inflated, path))
    return ver, sizes, ark_names, entries, len(buf) - p


def main():
    buf = open(sys.argv[2], "rb").read()
    ver, sizes, names, entries, left = parse(buf)
    if sys.argv[1] == "list":
        print(f"# ver {ver} arks {sizes} {names} entries {len(entries)} trailing {left}")
        for off, size, inf, path in sorted(entries, key=lambda e: e[3]):
            print(f"{off:12d} {size:11d} {inf:9d} {path}")
        return
    ark_dir, out, pats = sys.argv[3], sys.argv[4], sys.argv[5:]
    if names:
        arks = [os.path.join(ark_dir, os.path.basename(n)) for n in names]
    else:
        arks = sorted(os.path.join(ark_dir, n) for n in os.listdir(ark_dir) if n.endswith(".ark"))
    starts, acc = [], 0
    for sz in sizes:
        starts.append(acc)
        acc += sz
    for off, size, inf, path in entries:
        if not any(fnmatch.fnmatch(path, pat) for pat in pats):
            continue
        i = max(k for k, st in enumerate(starts) if st <= off)
        with open(arks[i], "rb") as f:
            f.seek(off - starts[i])
            data = f.read(size)
        dst = os.path.join(out, *path.split("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        open(dst, "wb").write(data)
    print("done")


if __name__ == "__main__":
    main()

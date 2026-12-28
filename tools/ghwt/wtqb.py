"""Guitar Hero World Tour (Xbox 360) QB reader: GHWT's script/data files, plain (not compressed).

usage: wtqb.py <file.qb | qb path in qb.pak, e.g. scripts\\guitar\\guitar_band_preset_profiles.qb>
               [--find <root name>] [--names <names.txt>]

Layout (big-endian; worked out from guitar_band_preset_profiles.qb, as GH3's QB with GHWT's
type words):

    file      u32 0, u32 size, 20 bytes, then root items from 0x1C to the end
    root item u32 0x0020TT00 (TT = type), u32 name key, u32 file key, u32 value or offset, u32 0
    struct    u32 0x00000100, u32 offset of the first item (0 = empty)
    item      u32 0x00FFTT00 (FF: 0x01 in a struct), u32 name key (0 = a bare flag), u32 value
              or offset, u32 offset of the next item (0 = last)
    array     u32 0x0001TT00, u32 count, then (count > 1) u32 offset of the values, else the one
              value in place; a struct or array element is an offset to its header
    types     01 int, 02 float, 03 string, 04 wide string, 05 vec2, 06 vec3 (offset to
              u32 0x00010000 + floats), 07 script (offset: u32 size, u32 stored size, bytes),
              0A struct, 0C array, 0D key, 1A/1B/1C key-like (string/QS keys)

Values come back as Python: int, float, str, Key(k) for keys, Struct (a list of (key, value)
pairs; `.get(name)` looks one up by name), lists, tuples for vectors, Script(bytes).
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import wtpak  # noqa: E402

qbkey = wtpak.qbkey

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_QB = rb_imports.path(r"extract\x_ghwt\DATA\COMPRESSED\PAK\qb.pak.xen")

T_INT, T_FLOAT, T_STR, T_WSTR, T_VEC2, T_VEC3, T_SCRIPT = 1, 2, 3, 4, 5, 6, 7
T_STRUCT, T_ARRAY, T_KEY = 0x0A, 0x0C, 0x0D
KEYLIKE = {0x0D, 0x1A, 0x1B, 0x1C}


class Key(int):
    names = {}

    def __repr__(self):
        n = Key.names.get(int(self))
        return n if n else f"0x{int(self):08x}"


class Script(bytes):
    def __repr__(self):
        return f"<script {len(self)} bytes>"


def _k(name):
    return name if isinstance(name, int) else qbkey(name)


class Struct(list):
    """(key, value) pairs in file order (unnamed flags have key 0, value a Key)."""

    def get(self, name, default=None):
        k = _k(name)
        for kk, v in self:
            if kk == k:
                return v
        return default

    def all(self, name):
        k = _k(name)
        return [v for kk, v in self if kk == k]

    def flags(self):
        return [v for kk, v in self if kk == 0]

    def __contains__(self, name):
        k = _k(name)
        return any(kk == k for kk, _ in self)


def lzss(src, n):
    """Okumura LZSS (4 KB ring from 4078, flag bits low first, 12-bit offset + 4-bit length + 3),
    as GH3's compressed script bodies."""
    ring = bytearray(4096)
    r = 4078
    out = bytearray()
    i = flags = 0
    while i < len(src) and len(out) < n:
        flags >>= 1
        if not flags & 0x100:
            flags = src[i] | 0xFF00
            i += 1
            continue_ = i < len(src)
            if not continue_:
                break
        if flags & 1:
            c = src[i]
            i += 1
            out.append(c)
            ring[r] = c
            r = (r + 1) & 0xFFF
        else:
            if i + 1 >= len(src):
                break
            lo, hi = src[i], src[i + 1]
            i += 2
            off = lo | ((hi & 0xF0) << 4)
            ln = (hi & 0x0F) + 3
            for k in range(ln):
                c = ring[(off + k) & 0xFFF]
                out.append(c)
                ring[r] = c
                r = (r + 1) & 0xFFF
    return bytes(out[:n])


class Reader:
    def __init__(self, b):
        self.b = b
        self.end = 0

    def u32(self, p):
        self.end = max(self.end, p + 4)
        return struct.unpack_from(">I", self.b, p)[0]

    def f32(self, p):
        self.end = max(self.end, p + 4)
        return struct.unpack_from(">f", self.b, p)[0]

    def string(self, p):
        e = self.b.index(b"\0", p)
        self.end = max(self.end, (e + 4) & ~3)
        return self.b[p:e].decode("latin-1")

    def wstring(self, p):
        e = p
        while self.b[e:e + 2] != b"\0\0":
            e += 2
        self.end = max(self.end, (e + 2 + 3) & ~3)
        return self.b[p:e].decode("utf-16-be")

    def vec(self, p, n):
        hdr = self.u32(p)
        if hdr != 0x00010000:
            raise ValueError(f"vector at {p:#x}: header {hdr:#x}")
        return tuple(self.f32(p + 4 + 4 * i) for i in range(n))

    def value(self, t, v):
        """A value word (inline or offset) of type t."""
        if t == T_INT:
            return v - (1 << 32) if v & 0x80000000 else v
        if t == T_FLOAT:
            return struct.unpack(">f", struct.pack(">I", v))[0]
        if t in KEYLIKE:
            return Key(v)
        if t == T_STR:
            return self.string(v)
        if t == T_WSTR:
            return self.wstring(v)
        if t == T_VEC2:
            return self.vec(v, 2)
        if t == T_VEC3:
            return self.vec(v, 3)
        if t == T_STRUCT:
            return self.struct(v)
        if t == T_ARRAY:
            return self.array(v)
        if t == T_SCRIPT:
            _crc, n, stored = self.u32(v), self.u32(v + 4), self.u32(v + 8)
            self.end = max(self.end, (v + 12 + stored + 3) & ~3)
            raw = self.b[v + 12:v + 12 + stored]
            return Script(raw if stored == n else lzss(raw, n))
        raise ValueError(f"QB type {t:#x}")

    def struct(self, p):
        hdr = self.u32(p)
        if hdr != 0x100:
            raise ValueError(f"struct at {p:#x}: header {hdr:#x}")
        out = Struct()
        q = self.u32(p + 4)
        while q:
            w = self.u32(q)
            t = (w >> 8) & 0xFF
            key, v, nxt = self.u32(q + 4), self.u32(q + 8), self.u32(q + 12)
            out.append((key, self.value(t, v)))
            q = nxt
        return out

    def array(self, p):
        w = self.u32(p)
        t = (w >> 8) & 0xFF
        n = self.u32(p + 4)
        if n == 0:
            return []
        if n == 1 and t not in (T_STRUCT, T_ARRAY, T_VEC2, T_VEC3, T_STR, T_WSTR):
            return [self.value(t, self.u32(p + 8))]
        base = self.u32(p + 8) if n > 1 else p + 8
        return [self.value(t, self.u32(base + 4 * i)) for i in range(n)]


def parse(b):
    """{root name key: value} in file order (a dict keeps insertion order)."""
    r = Reader(b)
    out = {}
    p = 0x1C
    while p + 20 <= len(b):
        w, key, _file, v = struct.unpack_from(">4I", b, p)
        if w == 0:
            break
        t = (w >> 8) & 0xFF
        r.end = p + 20
        out[key] = r.value(t, v)
        p = max(r.end, p + 20)
        p = (p + 3) & ~3
    return out


_PAK = {}


def load(name, qb_pak=DEFAULT_QB):
    """A QB file by its path in qb.pak (e.g. scripts\\guitar\\guitar_band_preset_profiles.qb) or
    on disk."""
    if os.path.isfile(name):
        with open(name, "rb") as f:
            return parse(f.read())
    if qb_pak not in _PAK:
        _PAK[qb_pak] = {e.full: e for e in wtpak.Pak(qb_pak).entries}
    k = qbkey(name.lower().replace("/", "\\"))
    e = _PAK[qb_pak].get(k)
    if e is None:
        raise FileNotFoundError(f"{name} not in {qb_pak}")
    return parse(e.data)


def use_names(names):
    Key.names = names


def fmt(v, ind=0, names=None):
    names = names if names is not None else Key.names
    sp = "  " * ind
    if isinstance(v, Struct):
        lines = []
        for k, x in v:
            label = names.get(k, f"0x{k:08x}") if k else ""
            if isinstance(x, (Struct, list)) and x:
                lines.append(f"{sp}{label} =" if label else f"{sp}-")
                lines.append(fmt(x, ind + 1, names))
            else:
                lines.append(f"{sp}{label} = {x!r}" if label else f"{sp}{x!r}")
        return "\n".join(lines) if lines else f"{sp}{{}}"
    if isinstance(v, list):
        if all(not isinstance(x, (Struct, list)) for x in v):
            return f"{sp}[{', '.join(repr(x) for x in v)}]"
        out = []
        for i, x in enumerate(v):
            out.append(f"{sp}[{i}]")
            out.append(fmt(x, ind + 1, names))
        return "\n".join(out)
    return f"{sp}{v!r}"


def main():
    import names as wtnames
    nm = wtnames.load(sys.argv[sys.argv.index("--names") + 1]) if "--names" in sys.argv else wtnames.load()
    use_names(nm)
    items = load(sys.argv[1])
    want = qbkey(sys.argv[sys.argv.index("--find") + 1]) if "--find" in sys.argv else None
    for k, v in items.items():
        if want is not None and k != want:
            continue
        print(f"{nm.get(k, f'0x{k:08x}')} =")
        print(fmt(v, 1))


if __name__ == "__main__":
    main()

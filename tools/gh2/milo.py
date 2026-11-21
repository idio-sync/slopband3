"""Minimal Milo reader for Guitar Hero II (Xbox 360) character scenes and RB3's skeleton.

GH2 360 milos are Milo v25 (magic 0xCBBEDEAF, raw deflate blocks) whose decompressed stream
is little-endian. RB3's are v28 big-endian (0xCDBEDEAF). Every object's data ends with the
marker AD DE AD DE and objects follow the table in order, so the stream is split on the
marker and each class parser must consume its chunk exactly (checked by `parse_object`).

Classes read (GH2 360 revisions in brackets): Trans [9], Mesh [28; also RB3's 37/38 with
compressed next-gen vertices, as glTFMilo writes them], Mat [28 read up to the maps; RB3's
68 whole], Tex
[10] with its embedded Bitmap, Group [12] (member names only). Format notes come
from reading MiloLib / Mackiloha as references; no code is copied.

usage: milo.py <file.milo_xbox> [--objects] [--check]
"""
import struct
import sys
import zlib

import numpy as np

MARKER = b"\xAD\xDE\xAD\xDE"


def decompress(buf):
    magic, start, nblk, _ = struct.unpack_from("<IIII", buf, 0)
    sizes = struct.unpack_from(f"<{nblk}I", buf, 16)
    out, p = bytearray(), start
    for raw in sizes:
        sz = raw & 0x00FFFFFF
        blk = buf[p:p + sz]
        p += sz
        if magic == 0xCABEDEAF:
            out += blk
        elif magic == 0xCBBEDEAF:
            out += zlib.decompress(blk, -15)
        elif magic == 0xCCBEDEAF:
            out += zlib.decompress(blk, 31)
        elif magic == 0xCDBEDEAF:
            out += blk if raw & 0x01000000 else zlib.decompress(blk[4:], -15)
        else:
            raise ValueError(f"unknown milo magic {magic:08x}")
    return magic, bytes(out)


class Reader:
    def __init__(self, b, endian, pos=0):
        self.b, self.e, self.p = b, endian, pos

    def _un(self, fmt, n):
        v = struct.unpack_from(self.e + fmt, self.b, self.p)[0]
        self.p += n
        return v

    def u8(self):
        return self._un("B", 1)

    def u16(self):
        return self._un("H", 2)

    def u32(self):
        return self._un("I", 4)

    def i32(self):
        return self._un("i", 4)

    def f32(self):
        return self._un("f", 4)

    def boolean(self):
        return self.u8() != 0

    def sym(self):
        n = self.u32()
        if n > 0x10000 or self.p + n > len(self.b):
            raise ValueError(f"bad string length {n} at {self.p - 4}")
        v = self.b[self.p:self.p + n].decode("latin-1")
        self.p += n
        return v

    def floats(self, n):
        v = struct.unpack_from(f"{self.e}{n}f", self.b, self.p)
        self.p += 4 * n
        return v

    def matrix(self):
        """Milo Transform: 3x3 rows (x, y, z axes) then position; row-vector convention.
        Returned as a 4x4 numpy matrix M with p_world = [p, 1] @ M."""
        f = self.floats(12)
        m = np.eye(4)
        m[0, :3], m[1, :3], m[2, :3], m[3, :3] = f[0:3], f[3:6], f[6:9], f[9:12]
        return m

    def raw(self, n):
        v = self.b[self.p:self.p + n]
        if len(v) != n:
            raise ValueError("short read")
        self.p += n
        return v

    def left(self):
        return len(self.b) - self.p


# ---------------------------------------------------------------- object fields / DTB

def _dtb_array(r):
    n = r.u16()
    r.u32()  # id / line
    return [_dtb_node(r) for _ in range(n)]


def _dtb_node(r):
    t = r.u32()
    if t in (0x00,):
        return r.i32()
    if t == 0x01:
        return r.f32()
    if t in (0x10, 0x11, 0x13):
        return _dtb_array(r)
    if t in (0x02, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x12, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25):
        return r.sym()
    raise ValueError(f"unhandled DTB node type {t:#x}")


def object_fields(r, dir_ver):
    """Hmx::Object fields (dir v > 10): rev, type, typeprops tree, note (rev > 0)."""
    if dir_ver <= 10:
        return {}
    rev = r.u32() & 0xFFFF
    out = {"obj_rev": rev, "type": r.sym()}
    if r.boolean():
        out["props"] = _dtb_array(r)
    if rev > 0:
        out["note"] = r.sym()
    return out


def revision(r):
    v = r.u32()
    return v & 0xFFFF, v >> 16


# ---------------------------------------------------------------- Rnd classes

def read_trans(r, dir_ver, standalone=True):
    rev, _ = revision(r)
    t = {"trans_rev": rev}
    if standalone:
        t.update(object_fields(r, dir_ver))
    t["local"] = r.matrix()
    t["world"] = r.matrix()
    if rev < 9:
        t["trans_objects"] = [r.sym() for _ in range(r.u32())]
    if rev > 0:
        t["constraint"] = r.u32()
    if rev != 0 and rev < 7:
        r.floats(3)
    if 1 < rev < 5:
        r.boolean()
    if 5 < rev < 8:
        r.floats(4)
    if rev > 5:
        t["target"] = r.sym()
    if rev > 6:
        t["preserve_scale"] = r.boolean()
        t["parent"] = r.sym()
    return t


def read_drawable(r, dir_ver):
    rev, _ = revision(r)
    d = {"draw_rev": rev, "showing": r.boolean()}
    if rev < 2:
        d["drawables"] = [r.sym() for _ in range(r.u32())]
    if rev > 0:
        d["sphere"] = r.floats(4)
    if rev > 2:
        d["draw_order"] = r.f32()
    if rev >= 4:
        if dir_ver == 25:
            d["depth_pass"] = r.u32()
        else:
            d["clip_planes"] = [r.sym() for _ in range(r.u32())]
    return d


def _half(u16):
    return np.frombuffer(np.asarray(u16, dtype=np.uint16).tobytes(), dtype=np.float16).astype(np.float64)


def _s10(x, shift):
    q = (x >> shift) & 0x3FF
    return np.where(q >= 512, q - 1024, q)


def read_ng_vertices(r, n):
    """RB3's next-gen vertex table (Mesh rev >= 36): bool next-gen, u32 vertex size, u32
    compression type, then the vertices. Only the Xbox compressed layout (type 1, 36 bytes)
    is read: f32 x, y, z; u32 colour; half u, v; u32 normal and u32 tangent (10:10:10 signed,
    x in the low bits, /511; the tangent's top 2 bits its sign); u32 weights (10:10:10
    unsigned /1023, w0 in the low bits, w3 = 1 - the rest); u8[4] bone indices into the mesh's
    bone list, bone k in byte k counted from the low end (so it pairs with weight k)."""
    ng = r.boolean()
    if not ng:
        raise ValueError("old-gen RB3 vertices not supported")
    size, ctype = r.u32(), r.u32()
    if size != 36 or ctype != 1:
        raise ValueError(f"vertex layout size {size} type {ctype} not supported")
    raw = r.raw(n * 36)
    f = np.frombuffer(raw, dtype=r.e + "f4").reshape(n, 9)
    u = np.frombuffer(raw, dtype=r.e + "u4").reshape(n, 9).astype(np.int64)
    out = {"pos": f[:, 0:3].astype(np.float64), "color": u[:, 3]}
    uv = u[:, 4]
    out["uv"] = np.c_[_half(uv >> 16), _half(uv & 0xFFFF)]
    out["normal"] = np.c_[_s10(u[:, 5], 0), _s10(u[:, 5], 10), _s10(u[:, 5], 20)] / 511.0
    out["tangent"] = np.c_[_s10(u[:, 6], 0), _s10(u[:, 6], 10), _s10(u[:, 6], 20)] / 511.0
    w = np.c_[(u[:, 7]) & 0x3FF, (u[:, 7] >> 10) & 0x3FF, (u[:, 7] >> 20) & 0x3FF] / 1023.0
    out["weights"] = np.c_[w, np.clip(1.0 - w.sum(1), 0.0, 1.0)]
    out["bone_idx"] = np.c_[u[:, 8] & 255, (u[:, 8] >> 8) & 255, (u[:, 8] >> 16) & 255, (u[:, 8] >> 24) & 255]
    return out


def read_mesh_rb3(r, dir_ver, rev, alt):
    """RB3 Mesh (rev 37/38, as glTFMilo writes it): bone list of any length, each bone a name
    and its offset matrix (mesh space -> bone space at bind), next-gen compressed vertices."""
    m = {"mesh_rev": rev}
    m.update(object_fields(r, dir_ver))
    m.update(read_trans(r, dir_ver, standalone=False))
    m.update(read_drawable(r, dir_ver))
    m["mat"] = r.sym()
    m["geom_owner"] = r.sym()
    m["mutable"] = r.u32()
    m["volume"] = r.u32()
    stack = 1
    while stack:
        stack -= 1
        if r.u8():
            r.floats(4)
            stack += 2
    n = r.u32()
    m["_verts_at"] = r.p + 9      # after the next-gen flag, vertex size and compression type
    m.update(read_ng_vertices(r, n))
    nf = r.u32()
    m["faces"] = np.frombuffer(r.raw(nf * 6), dtype=r.e + "u2").reshape(nf, 3).astype(np.int64)
    ng = r.u32()
    m["group_sizes"] = list(r.raw(ng))
    m["bones"] = [(r.sym(), r.matrix()) for _ in range(r.u32())]
    # rev 38: keep_mesh_data, has_ao_calculation (RndMesh::Load); the shader's ENABLE_AO needs
    # the second (ao.py)
    m["_tail_at"] = r.p
    m["tail"] = r.raw(r.left())
    return m


def read_mesh(r, dir_ver):
    rev, alt = revision(r)
    if rev in (37, 38):
        return read_mesh_rb3(r, dir_ver, rev, alt)
    if not (23 < rev < 33):
        raise ValueError(f"Mesh rev {rev} not supported (GH2 360 is 28; RB3's 37/38)")
    m = {"mesh_rev": rev}
    m.update(object_fields(r, dir_ver))
    m.update(read_trans(r, dir_ver, standalone=False))
    m.update(read_drawable(r, dir_ver))
    m["mat"] = r.sym()
    if rev == 27:
        m["mat2"] = r.sym()
    m["geom_owner"] = r.sym()
    m["mutable"] = r.u32()
    m["volume"] = r.u32()
    # BSP tree: presence byte, then (plane vec4, left, right) recursively.
    stack = 1
    while stack:
        stack -= 1
        if r.u8():
            r.floats(4)
            stack += 2
    n = r.u32()
    vb = np.frombuffer(r.raw(n * 48), dtype=r.e + "f4").reshape(n, 12)
    m["pos"] = vb[:, 0:3].astype(np.float64)
    m["normal"] = vb[:, 3:6].astype(np.float64)
    m["weights"] = vb[:, 6:10].astype(np.float64)
    m["uv"] = vb[:, 10:12].astype(np.float64)
    nf = r.u32()
    m["faces"] = np.frombuffer(r.raw(nf * 6), dtype=r.e + "u2").reshape(nf, 3).astype(np.int64)
    ng = r.u32()
    m["group_sizes"] = list(r.raw(ng))
    bones = []
    first = r.u32()
    if first:
        r.p -= 4
        names = [r.sym() for _ in range(4)]
        mats = [r.matrix() for _ in range(4)]
        bones = [(nm, mt) for nm, mt in zip(names, mats)]
    m["bones"] = bones
    if alt > 1:
        m["no_quant"] = r.boolean()
    if alt > 3:
        r.boolean()
    return m


def read_mat(r, dir_ver):
    """Mat rev 22..68: the fields up to the texture maps; for rev 68 (RB3's, glTFMilo's) the
    lighting tail too. `_at` holds each patchable field's offset in the chunk (matlight.py)."""
    rev, _ = revision(r)
    if not (21 < rev < 69):
        raise ValueError(f"Mat rev {rev} not supported")
    m = {"mat_rev": rev}
    at = m["_at"] = {}
    m.update(object_fields(r, dir_ver))
    m["blend"] = r.i32()
    at["color"] = r.p
    m["color"] = r.floats(4)
    m["use_environ"] = r.boolean()
    m["prelit"] = r.boolean()
    m["z_mode"] = r.i32()
    m["alpha_cut"] = r.boolean()
    if rev > 0x25:
        m["alpha_threshold"] = r.i32()
    m["alpha_write"] = r.boolean()
    m["tex_gen"] = r.i32()
    m["tex_wrap"] = r.i32()
    m["tex_xfm"] = r.matrix()
    m["diffuse"] = r.sym()
    m["next_pass"] = r.sym()
    m["intensify"] = r.boolean()
    m["cull"] = r.boolean()
    m["emissive_mult"] = r.f32()
    at["specular_rgb"] = r.p
    m["specular_rgb"] = r.floats(3)
    at["specular_power"] = r.p
    m["specular_power"] = r.f32()
    m["normal_map"] = r.sym()
    m["emissive_map"] = r.sym()
    m["specular_map"] = r.sym()
    if rev < 51:
        m["unk_sym"] = r.sym()
    at["environ_map"] = r.p          # a symbol's offset is its length word's
    m["environ_map"] = r.sym()
    if rev != 68:
        m["_partial"] = True  # remaining lighting fields not parsed
        return m
    # Rev 68's tail. The order is inferred from RB3's own character Mats, glTFMilo's and
    # Deluxe's: the values land where their names say (RB3's skin rim (0.925, 0.157, 0.027)
    # power 3, its hair's specular2 (0.204, 0.118, 0.180) power 10, shader variation 1 on skin
    # and 2 on hair, glTFMilo's rim power 4). Bytes whose meaning isn't pinned are kept raw.
    # tail_unk0 is environ_map_falloff and environ_map_specmask (RndMat +0x11f/+0x120): 1, 0 on
    # every RB3 instrument Mat with instruments.cube, 0, 0 with drum_shell.cube.
    at["tail_unk0"] = r.p
    m["tail_unk0"] = r.raw(2)
    m["per_pixel_lit"] = r.boolean()
    m["stencil_mode"] = r.i32()
    m["fur"] = r.sym()
    m["de_normal"], m["anisotropy"] = r.f32(), r.f32()
    at["normal_detail_tiling"] = r.p
    m["normal_detail_tiling"], m["normal_detail_strength"] = r.f32(), r.f32()
    at["normal_detail_map"] = r.p
    m["normal_detail_map"] = r.sym()
    m["point_lights"] = r.boolean()
    m["tail_unk1"] = r.raw(3)
    at["rim_rgb"] = r.p
    m["rim_rgb"] = r.floats(3)
    at["rim_power"] = r.p
    m["rim_power"] = r.f32()
    m["rim_map"] = r.sym()
    m["tail_unk2"] = r.raw(2)
    m["shader_variation"] = r.i32()
    at["specular2_rgb"] = r.p
    m["specular2_rgb"] = r.floats(3)
    at["specular2_power"] = r.p
    m["specular2_power"] = r.f32()
    m["tail_rest"] = r.raw(r.left())
    return m


def read_bitmap(r):
    b = {"bmp_rev": r.u8()}
    if b["bmp_rev"] > 1:
        b["crc"] = r.u32()
    b["bpp"] = r.u8()
    b["encoding"] = r.u8() if b["bmp_rev"] == 0 else r.u32()
    b["mips"] = r.u8()
    b["width"], b["height"], b["bpl"] = r.u16(), r.u16(), r.u16()
    r.u16()
    r.raw(4 if b["bmp_rev"] == 0 else 17 if b["bmp_rev"] == 1 else 13)
    size = b["bpl"] * b["height"]
    levels = []
    for _ in range(b["mips"] + 1):
        levels.append(r.raw(size))
        size >>= 2
    b["levels"] = levels
    return b


def read_tex(r, dir_ver):
    rev, _ = revision(r)
    if rev not in (9, 10, 11):
        raise ValueError(f"Tex rev {rev} not supported (GH2 360 is 10, RB3's 11)")
    t = {"tex_rev": rev}
    t.update(object_fields(r, dir_ver))
    t["width"], t["height"], t["bpp"] = r.u32(), r.u32(), r.u32()
    t["external"] = r.sym()
    t["mipmap_k"] = r.f32()
    t["tex_type"] = r.u32()
    t["use_external"] = r.u8()
    if rev >= 11:   # one more byte before the bitmap (0 in glTFMilo's output)
        t["rev11_byte"] = r.u8()
    t["bitmap"] = read_bitmap(r) if r.left() else None
    return t


def read_group(r, dir_ver):
    """Group: only the member list is wanted. Rather than parsing RndAnimatable/Trans/
    Drawable for every revision, read the tail: the object list is the last field for the
    revisions GH2 uses (12), followed by an environ symbol and draw-only symbol."""
    rev, _ = revision(r)
    return {"group_rev": rev, "_raw": r.raw(r.left())}


PARSERS = {"Trans": read_trans, "Mesh": read_mesh, "Mat": read_mat, "Tex": read_tex,
           "Group": read_group}


class MiloDir:
    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            self.magic, self.b = decompress(f.read())
        self.e = "<" if self.b[0] else ">"
        r = Reader(self.b, self.e)
        self.version = r.u32()
        if self.version not in (25, 28):
            raise ValueError(f"milo v{self.version} not supported")
        self.dir_type, self.dir_name = r.sym(), r.sym()
        r.u32(), r.u32()
        n = r.u32()
        if n == 0 and self.version == 28:
            r = self._find_inline_table()
            n = r.u32()
        self.entries = [(r.sym(), r.sym()) for _ in range(n)]
        chunks = self.b[r.p:].split(MARKER)
        if len(chunks) < n + 1:
            raise ValueError(f"{n} objects but only {len(chunks)} marker chunks")
        self.dir_data = chunks[0]
        self.data = {}
        self.types = {}
        for (t, nm), c in zip(self.entries, chunks[1:]):
            self.data[nm] = c
            self.types[nm] = t
        self._cache = {}

    def _find_inline_table(self):
        """RB3's skeleton.milo keeps its Trans objects in an inlined subdir; find its table
        (u32 count followed by "Trans" entries)."""
        key = struct.pack(self.e + "I", 5) + b"Trans"
        i = self.b.find(key)
        if i < 4:
            raise ValueError("no inline object table found")
        return Reader(self.b, self.e, i - 4)

    def get(self, name):
        if name in self._cache:
            return self._cache[name]
        t = self.types[name]
        r = Reader(self.data[name], self.e)
        obj = PARSERS[t](r, self.version)
        obj["class"], obj["name"] = t, name
        if r.left() and not obj.get("_partial"):
            obj["_left"] = r.left()
        self._cache[name] = obj
        return obj

    def names(self, cls):
        return [nm for t, nm in self.entries if t == cls]

    def group_members(self, name):
        """Names of known objects mentioned in a Group's data, in order."""
        raw = self.get(name)["_raw"]
        out, p = [], 0
        while p + 4 <= len(raw):
            n = struct.unpack_from(self.e + "I", raw, p)[0]
            if 0 < n < 128 and p + 4 + n <= len(raw):
                s = raw[p + 4:p + 4 + n].decode("latin-1", "replace")
                if s in self.types:
                    out.append(s)
                    p += 4 + n
                    continue
            p += 1
        return out


def main():
    d = MiloDir(sys.argv[1])
    print(f"milo v{d.version} {'LE' if d.e == '<' else 'BE'} {d.dir_type} '{d.dir_name}' "
          f"objects {len(d.entries)}")
    if "--objects" in sys.argv:
        for t, nm in d.entries:
            print(f"  {t:20s} {nm}")
    if "--check" in sys.argv:
        bad = 0
        revs = {}
        for t, nm in d.entries:
            if t not in PARSERS:
                continue
            try:
                o = d.get(nm)
            except Exception as ex:  # report and carry on
                print(f"  FAIL {t} {nm}: {ex}")
                bad += 1
                continue
            key = next(k for k in o if k.endswith("_rev"))
            revs.setdefault(t, set()).add(o[key])
            if o.get("_left"):
                print(f"  {t} {nm}: {o['_left']} bytes left over")
                bad += 1
        print("revisions:", {k: sorted(v) for k, v in revs.items()}, "problems:", bad)


if __name__ == "__main__":
    main()

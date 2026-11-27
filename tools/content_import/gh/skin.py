"""Guitar Hero III (Xbox 360) skinned model (.skin inside a character pak) reader.

usage: skin.py <file.pak.xen> [--obj <out.obj>]   (prints materials and meshes)

Layout as found on the 360 disc (big-endian; offsets in the scene part are relative to the
CScene start). Neversoft's "scene" format, shared with THAW/THPG; the GH3 modding
community's notes (NXTools) were read as a reference, nothing copied.

    0x00   u32 offset of the disqualifier block (+0x20), 28 bytes of FA AA BA CA
    0x20   material list: u8 version (4), u8 16, u16 count, u32 list size, u32, u32
           then `count` materials (see Material), then BA BE FA CE, u32 n, n pad bytes
    scene  bounds min/max (vec4), sphere (vec4), u16 14, u16 0x90, ...
           +0x48 mesh index list, +0x4C mesh count, +0x6C sector count, +0x70 sectors,
           +0x74 geoms, +0x80 sMesh table (128 bytes per mesh)
    sMesh  sphere (vec4), u16 2, u16 0x42, u32 material checksum, u32, u32 flags,
           u8 single bone (255 = skinned), 3 pad, u16 index count, u16 vertex count,
           u32 primitive (6 = strips split by 0x7FFF, 4 = triangles), 20 zero bytes,
           +0x40 i32 uv block, -1, -1, u32 uv block length, 0, 0,
           +0x58 u8, u8 uv flag, u8 uv stride, u8, +0x5C i32 index block, +0x60 i32 vertex block
    uv     32-byte header, then per vertex `stride` bytes: 16-bit float (u, v) per UV set,
           after a 4-byte vertex colour when the sMesh flags have 0x10
    index  32-byte header (12 bytes, u32, u32 x3 piece counts, u32), then u16 indices
    vertex CA FE BA B4 x4, u32 0, u32 n1, n2, n3 (pieces with 1, 2, 3 weights), then pieces:
           u32 vertex count, u8[4] bone indices (into the skeleton), u32, u32, and per vertex
           32 bytes: f32 x, y, z | u16 w1, u16 w0 (/65535) | u32 normal (11:11:10, signed,
           x/1024, y/1024, z/512) | u32 tangent | u32 bitangent | BA AD F0 0D.
           The third weight is 1 - w0 - w1. Vertices are numbered in piece order.

Positions are metres, Y up, the character facing +Z with its left at +X (the skeleton's space).
"""
import struct
import sys

import numpy as np

FACE_STRIP, FACE_TRIS = 6, 4
FLAG_VERTEX_COLOR = 0x10  # sMesh flags: a 4-byte vertex colour before each vertex's UVs


def unpack_normals(p):
    p = np.asarray(p, dtype=np.uint32)
    x = (p & 0x7FF).astype(np.float64) / 1024.0
    y = ((p >> 11) & 0x7FF).astype(np.float64) / 1024.0
    z = ((p >> 22) & 0x3FF).astype(np.float64) / 512.0
    x = np.where(x > 1.0, x - 2.0, x)
    y = np.where(y > 1.0, y - 2.0, y)
    z = np.where(z > 1.0, z - 2.0, z)
    n = np.stack([x, y, z], -1)
    return n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)


class Material:
    """A v4 material: checksum, template, texture checksums, flags."""

    def __init__(self, b, p):
        self.offset = p
        self.checksum, self.name_checksum = struct.unpack_from(">II", b, p)
        self.template = struct.unpack_from(">I", b, p + 0xA0)[0]
        (self.vs_count, vs_off, self.ps_count, ps_off, self.tex_count, tex_off, _,
         self.size) = struct.unpack_from(">8I", b, p + 0xA8)
        self.flags = struct.unpack_from(">I", b, p + 0xCC)[0]
        self.draw_order, self.blend, self.bloom = struct.unpack_from(">iII", b, p + 0xD4)
        self.alpha_cutoff = b[p + 0xE4]
        self.uv_mode = b[p + 0xE6]
        self.textures = list(struct.unpack_from(f">{self.tex_count}I", b, p + tex_off))
        self.ps = np.frombuffer(b, ">f4", self.ps_count * 4, p + ps_off).reshape(-1, 4) if self.ps_count else None

    def __repr__(self):
        return (f"<mat {self.checksum:08x} template {self.template:08x} blend {self.blend} "
                f"cutoff {self.alpha_cutoff} flags {self.flags:#x} tex "
                + " ".join(f"{t:08x}" for t in self.textures) + ">")


class Mesh:
    def __init__(self, b, scene, p):
        self.offset = p
        self.sphere = struct.unpack_from(">4f", b, p)
        (self.material, _, self.flags) = struct.unpack_from(">III", b, p + 0x14)
        self.single_bone = b[p + 0x20]
        self.index_count, self.vertex_count, self.prim = struct.unpack_from(">HHI", b, p + 0x24)
        uv_off = struct.unpack_from(">i", b, p + 0x40)[0]
        self.uv_len = struct.unpack_from(">I", b, p + 0x4C)[0]
        self.uv_stride = b[p + 0x5A]
        idx_off, vtx_off = struct.unpack_from(">ii", b, p + 0x5C)
        n = self.vertex_count
        # UVs. With flag 0x10 (vertex colours: the SkinShader_VertexColor meshes, e.g. Judy's)
        # each record starts with a 4-byte colour, then the UV sets (stride 16, not 12; the
        # block header's element list then has an 0x0A before the three 0x05s).
        uv = np.zeros((n, 2))
        self.colors = None
        at = 4 if self.flags & FLAG_VERTEX_COLOR else 0
        if uv_off >= 0 and self.uv_stride >= at + 4:
            base = scene + uv_off + 32
            raw = np.frombuffer(b, np.uint8, n * self.uv_stride, base).reshape(n, self.uv_stride)
            uv = raw[:, at:at + 4].copy().view(">f2").reshape(n, 2).astype(np.float64)
            if at:
                self.colors = raw[:, :4].copy()
        self.uv = uv
        # indices
        self.indices = np.zeros(0, np.int64)
        if idx_off >= 0:
            self.indices = np.frombuffer(b, ">u2", self.index_count, scene + idx_off + 32).astype(np.int64)
        # skinned vertices
        self.pos = np.zeros((n, 3))
        self.normal = np.zeros((n, 3))
        self.bones = np.zeros((n, 4), np.int64)
        self.weights = np.zeros((n, 4))
        self.pieces = []
        if vtx_off >= 0:
            self._read_vertices(b, scene + vtx_off)
        elif self.single_bone != 255:
            raise ValueError("unskinned meshes are not handled (none in GH3's character skins)")

    def _read_vertices(self, b, q):
        if b[q:q + 4] != b"\xCA\xFE\xBA\xB4":
            raise ValueError(f"no CAFEBAB4 at {q:x}")
        n1, n2, n3 = struct.unpack_from(">3I", b, q + 0x14)
        q += 0x20
        k = 0
        for i in range(n1 + n2 + n3):
            nw = 1 if i < n1 else 2 if i < n1 + n2 else 3
            cnt = struct.unpack_from(">I", b, q)[0]
            bones = list(b[q + 4:q + 8])
            q += 16
            rec = np.frombuffer(b, np.uint8, cnt * 32, q).reshape(cnt, 32)
            q += cnt * 32
            if not (rec[:, 28:32] == np.frombuffer(b"\xBA\xAD\xF0\x0D", np.uint8)).all():
                raise ValueError(f"vertex records out of step in piece {i}")
            self.pos[k:k + cnt] = rec[:, 0:12].copy().view(">f4").reshape(cnt, 3)
            w = rec[:, 12:16].copy().view(">u2").reshape(cnt, 2).astype(np.float64) / 65535.0
            w0, w1 = w[:, 1], w[:, 0]
            ws = np.zeros((cnt, 4))
            ws[:, 0] = w0
            if nw >= 2:
                ws[:, 1] = w1
            if nw == 3:
                ws[:, 2] = np.clip(1.0 - w0 - w1, 0.0, 1.0)
            ws /= np.maximum(ws.sum(1, keepdims=True), 1e-9)
            self.weights[k:k + cnt] = ws
            self.bones[k:k + cnt] = bones
            self.normal[k:k + cnt] = unpack_normals(rec[:, 16:20].copy().view(">u4").reshape(cnt))
            self.pieces.append((nw, bones, cnt))
            k += cnt
        if k != self.vertex_count:
            raise ValueError(f"pieces hold {k} vertices, mesh says {self.vertex_count}")

    def triangles(self):
        idx = self.indices
        if self.prim == FACE_TRIS:
            return idx[: len(idx) // 3 * 3].reshape(-1, 3)
        tris = []
        strip = []
        for v in list(idx) + [0x7FFF]:
            if v == 0x7FFF:
                for f in range(2, len(strip)):
                    a, c, d = strip[f - 2], strip[f - 1], strip[f]
                    if a == c or c == d or a == d:
                        continue
                    tris.append((a, c, d) if f % 2 == 0 else (a, d, c))
                strip = []
            else:
                strip.append(v)
        return np.array(tris, np.int64).reshape(-1, 3)


class Skin:
    def __init__(self, b):
        self.b = b
        ver, _, count, size = struct.unpack_from(">BBHI", b, 0x20)
        if ver != 4:
            raise ValueError(f"material list version {ver}")
        self.materials = []
        p = 0x30
        for _ in range(count):
            m = Material(b, p)
            self.materials.append(m)
            p += m.size
        p = 0x20 + size
        if struct.unpack_from(">I", b, p)[0] == 0xBABEFACE:
            p += 8 + struct.unpack_from(">I", b, p + 4)[0]
        self.scene = scene = p
        self.bounds = (struct.unpack_from(">3f", b, scene), struct.unpack_from(">3f", b, scene + 16))
        nmesh = struct.unpack_from(">I", b, scene + 0x4C)[0]
        smesh = scene + struct.unpack_from(">I", b, scene + 0x80)[0]
        self.meshes = [Mesh(b, scene, smesh + 128 * i) for i in range(nmesh)]
        self.mat_by_checksum = {m.checksum: m for m in self.materials}


def main():
    sys.path.insert(0, __import__("os").path.dirname(__import__("os").path.abspath(__file__)))
    import pak
    pk = pak.Pak(sys.argv[1])
    for e in pk.by_ext(".skin"):
        s = Skin(e.data)
        print(f"skin {e.full:08x}: {len(s.materials)} materials, {len(s.meshes)} meshes, bounds {s.bounds}")
        for m in s.materials:
            print(" ", m)
        for i, m in enumerate(s.meshes):
            t = m.triangles()
            used = sorted(set(m.bones[m.weights > 0].tolist()))
            print(f"  mesh {i}: mat {m.material:08x} flags {m.flags:#x} {m.vertex_count} verts {len(t)} tris "
                  f"stride {m.uv_stride} pieces {len(m.pieces)} bones {used}")
        if "--obj" in sys.argv:
            out = sys.argv[sys.argv.index("--obj") + 1]
            with open(out, "w") as f:
                base = 1
                for i, m in enumerate(s.meshes):
                    f.write(f"o mesh{i}\n")
                    for v in m.pos:
                        f.write(f"v {v[0]:.5f} {v[1]:.5f} {v[2]:.5f}\n")
                    for t in m.triangles():
                        f.write(f"f {t[0] + base} {t[1] + base} {t[2] + base}\n")
                    base += m.vertex_count


if __name__ == "__main__":
    main()

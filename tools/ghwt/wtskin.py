"""Guitar Hero World Tour (Xbox 360) skinned model (.skin.xen) reader.

usage: wtskin.py <name.skin.xen> [--obj <out.obj>]   (prints materials and meshes)

GHWT keeps GH3's scene format (tools/gh3/skin.py) with three changes, worked out from the talent
models (GHWT_FORMAT_NOTES.md, "Skin"):

    material  u32 key, u32 name key, 104 zero bytes, then at +0x70 u32 template, u32 0,
              u32 vs count, vs offset, ps count, ps offset, texture count, texture offset,
              u32 0, u32 size (offsets from the material start), +0x98 u32 0, +0x9C flags,
              +0xA0 u32 0, +0xA4 draw order, +0xA8 blend (3 = alpha blend), ...
              GH3's layout, 0x30 bytes shorter before the template.
    sMesh     0x70 bytes (GH3: 0x80): sphere (vec4), +0x10 i32 uv block, -1, -1, u32 uv length
              (vertex count x stride, the block's 32-byte header not counted), u32 0, u32 flags,
              u8 0, u8 0, u8 1, u8 uv stride, u32 0x00020040, u32 0, u32 material key, u32 0,
              u32 single bone (0xFF = skinned), u32 0, +0x44 u16 index count, u16 vertex count,
              u32 0, u32 0, +0x50 u32 (unknown, 0x1Exx00), u32 0, +0x58 i32 index block,
              +0x5C i32 vertex block, u32 0, +0x64 u32 primitive (4 = triangle list), 8 zero bytes.
    indices   triangle lists (primitive 4) on every talent mesh, not GH3's strips.

The uv, index and vertex blocks are GH3's: 32-byte headers, (u, v) half floats after an optional
4-byte colour (flag 0x10), CAFEBAB4 vertex pieces of 1/2/3 weights with bone indices into the
skeleton, 32-byte vertices ending BAADF00D. Space: metres, Y up, facing +Z, left at +X.
"""
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "gh3"))
import chnk  # noqa: E402
import skin as gh3skin  # noqa: E402

FLAG_VERTEX_COLOR = gh3skin.FLAG_VERTEX_COLOR
SMESH_SIZE = 0x70
TEMPLATE_SKIN_N2 = 0xDB49C07A   # ghwtgltf.TEMPLATE_SKIN_N2
gh3skin_BLEND_ALPHA = 3


class Material(gh3skin.Material):
    """GH3's v4 material, 0x30 bytes shorter before the template."""

    def __repr__(self):
        return super().__repr__()[:-1] + (" alpha-test>" if self.alpha_test else ">")

    def __init__(self, b, p):
        self.offset = p
        self.checksum, self.name_checksum = struct.unpack_from(">II", b, p)
        self.template = struct.unpack_from(">I", b, p + 0x70)[0]
        (self.vs_count, vs_off, self.ps_count, ps_off, self.tex_count, tex_off, _,
         self.size) = struct.unpack_from(">8I", b, p + 0x78)
        self.flags = struct.unpack_from(">I", b, p + 0x9C)[0]
        self.draw_order, self.blend, self.bloom = struct.unpack_from(">iII", b, p + 0xA4)
        self.alpha_cutoff = 0
        self.uv_mode = 0
        # +0xB8: 0x00020000 on most, 0x80020000 on the punch-through materials (hair cards, Ozzy's
        # chain: DXT1 diffuse with 1-bit alpha, blend 0). Reported as blend 3 so the GH3
        # exporter's alpha handling (cutout) applies; the stored blend stays in blend_raw.
        self.alpha_test = bool(struct.unpack_from(">I", b, p + 0xB8)[0] & 0x80000000)
        self.blend_raw = self.blend
        if self.alpha_test and self.blend == 0:
            self.blend = gh3skin_BLEND_ALPHA
        if not (0 < self.size < 0x1000 and tex_off + 4 * self.tex_count <= self.size):
            raise ValueError(f"material at {p:#x}: size {self.size:#x}, textures at {tex_off:#x}")
        self.textures = list(struct.unpack_from(f">{self.tex_count}I", b, p + tex_off))
        if self.template == TEMPLATE_SKIN_N2 and len(self.textures) == 4:
            # Guitar Hero: Metallica's two-normal-map head: N, N2, D, S -> N, D, S, N2
            n, n2, d, s = self.textures
            self.textures = [n, d, s, n2]
        self.ps = (np.frombuffer(b, ">f4", self.ps_count * 4, p + ps_off).reshape(-1, 4)
                   if self.ps_count else None)


def smesh_layout(b, smesh):
    """0x70 (GHWT) or 0x90 (Guitar Hero: Metallica / Van Halen): the later sMesh has a second
    block descriptor (the index block: i32 offset, -1, -1, u32 length, u32 0, u32 0x102) inserted
    at +0x2C, so everything after moves 0x18 on, and the vertex block's offset moves to +0x7C."""
    if struct.unpack_from(">I", b, smesh + 0x2C)[0] == 0x00020040:
        return 0x70
    if struct.unpack_from(">I", b, smesh + 0x44)[0] == 0x00020040:
        return 0x90
    raise ValueError(f"unknown sMesh layout at {smesh:#x}")


class Mesh(gh3skin.Mesh):
    def __init__(self, b, scene, p, size=SMESH_SIZE):
        self.offset = p
        self.size = size
        self.sphere = struct.unpack_from(">4f", b, p)
        uv_off, _, _, self.uv_len, _, self.flags = struct.unpack_from(">iiiIII", b, p + 0x10)
        self.uv_stride = b[p + 0x2B]
        s = 0x18 if size == 0x90 else 0
        self.material = struct.unpack_from(">I", b, p + 0x34 + s)[0]
        self.single_bone = struct.unpack_from(">I", b, p + 0x3C + s)[0] & 0xFF
        self.index_count, self.vertex_count = struct.unpack_from(">HH", b, p + 0x44 + s)
        if size == 0x90:
            idx_off = struct.unpack_from(">i", b, p + 0x2C)[0]
            vtx_off = struct.unpack_from(">i", b, p + 0x7C)[0]
            self.prim = struct.unpack_from(">I", b, p + 0x84)[0]
        else:
            idx_off, vtx_off, _, self.prim = struct.unpack_from(">iiII", b, p + 0x58)
        self.idx_off, self.vtx_off = idx_off, vtx_off
        n = self.vertex_count
        if uv_off >= 0 and self.uv_len != n * self.uv_stride:
            raise ValueError(f"sMesh at {p:#x}: uv length {self.uv_len} != {n} x {self.uv_stride}")
        uv = np.zeros((n, 2))
        self.colors = None
        at = 4 if self.flags & FLAG_VERTEX_COLOR else 0
        if uv_off >= 0 and self.uv_stride >= at + 4:
            base = scene + uv_off + 32
            raw = np.frombuffer(b, np.uint8, n * self.uv_stride, base).reshape(n, self.uv_stride)
            uv = raw[:, at:at + 4].copy().view(">f2").reshape(n, 2).astype(np.float64)
            if at:
                self.colors = raw[:, :4].copy()
            self.uv_sets = [raw[:, k:k + 4].copy().view(">f2").reshape(n, 2).astype(np.float64)
                            for k in range(at, self.uv_stride - 3, 4)]
        else:
            self.uv_sets = [uv]
        self.uv = uv
        self.indices = np.zeros(0, np.int64)
        if idx_off >= 0:
            self.indices = np.frombuffer(b, ">u2", self.index_count, scene + idx_off + 32).astype(np.int64)
        self.pos = np.zeros((n, 3))
        self.normal = np.zeros((n, 3))
        self.bones = np.zeros((n, 4), np.int64)
        self.weights = np.zeros((n, 4))
        self.pieces = []
        if vtx_off >= 0:
            self._read_vertices(b, scene + vtx_off)
        elif self.single_bone != 255:
            raise ValueError("unskinned meshes are not handled (none in GHWT's talent skins)")


class Skin(gh3skin.Skin):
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
        self.smesh_size = size = smesh_layout(b, smesh) if nmesh else SMESH_SIZE
        self.meshes = [Mesh(b, scene, smesh + size * i, size) for i in range(nmesh)]
        self.mat_by_checksum = {m.checksum: m for m in self.materials}


def load(path):
    return Skin(chnk.load(path))


def main():
    s = load(sys.argv[1])
    print(f"{len(s.materials)} materials, {len(s.meshes)} meshes, bounds {s.bounds}")
    for m in s.materials:
        print(" ", m)
    for i, m in enumerate(s.meshes):
        t = m.triangles()
        used = sorted(set(m.bones[m.weights > 0].tolist()))
        print(f"  mesh {i}: mat {m.material:08x} flags {m.flags:#x} {m.vertex_count} verts {len(t)} tris "
              f"prim {m.prim} stride {m.uv_stride} pieces {len(m.pieces)} bones {used}")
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

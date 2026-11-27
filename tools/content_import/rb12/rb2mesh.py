"""Read an RB2 (rev 34) Mesh object's vertices and faces, found by their counts.

find_layout(blob) -> (verts_off, count, stride, faces_off, face_count): a u32 vertex count V at
verts_off, V vertices of `stride` bytes, then a u32 face count F and F faces of 3 u16 indices,
every index < V. Vertex: position x y z w, normal x y z w (4 floats each at rev 34), then the
rest (UV and skinning) -- see uv_offset.
"""
import struct


def find_layout(blob, strides=range(32, 129, 4)):
    n = len(blob)
    best = None
    for p in range(0, min(n - 8, 4096)):
        v = struct.unpack_from(">I", blob, p)[0]
        if not 3 <= v <= 65535:
            continue
        for s in strides:
            q = p + 4 + v * s
            if q + 4 > n:
                continue
            f = struct.unpack_from(">I", blob, q)[0]
            if not 1 <= f <= 200000 or q + 4 + f * 6 > n:
                continue
            idx = struct.unpack_from(f">{f * 3}H", blob, q + 4)
            if max(idx) < v and max(idx) >= v - 1 - v // 4:
                cand = (p, v, s, q, f)
                if best is None or v > best[1]:
                    best = cand
    return best


def vertices(blob, layout):
    p, v, s, q, f = layout
    out = []
    for i in range(v):
        out.append(blob[p + 4 + i * s:p + 4 + (i + 1) * s])
    faces = [struct.unpack_from(">3H", blob, q + 4 + i * 6) for i in range(f)]
    return out, faces


def floats(vert):
    return struct.unpack(f">{len(vert) // 4}f", vert[:len(vert) // 4 * 4])

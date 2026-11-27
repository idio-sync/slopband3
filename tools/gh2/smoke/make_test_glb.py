"""A minimal skinned glb for the glTFMilo -> band3 smoke test: boxes on the chest,
head and left forearm, each weighted 100% to one RB3 bone, joints at RB3's rest pose
(from rb3_skeleton.json, written by rb3skel.py). Coordinates are Milo's (Z up,
inches): glTFMilo --type character writes positions unconverted.
usage: make_test_glb.py <rb3_skeleton.json> <out.glb> [r,g,b | pattern<size>]
(a solid 64x64 colour, default orange, or the quadrant test pattern at that size)"""
import json
import struct
import sys
import zlib


def mat_mul(a, b):  # 4x4, row-vector convention: v * a * b
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def to44(m12):
    return [list(m12[0:3]) + [0], list(m12[3:6]) + [0], list(m12[6:9]) + [0], list(m12[9:12]) + [1]]


def png_solid(w, h, rgb):
    raw = b''.join(b'\x00' + bytes(rgb) * w for _ in range(h))

    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


QUADS = [(220, 30, 30), (30, 200, 30), (30, 60, 230), (240, 240, 240)]  # TL, TR, BL, BR


def quadrant_rgb(x, y, size):
    """The test pattern: four colour quadrants (red top left, green top right, blue
    bottom left, white bottom right, as the image is stored: row 0 at the top), with
    black lines every eighth."""
    step = size // 8
    if x % step < max(2, size // 128) or y % step < max(2, size // 128):
        return (0, 0, 0)
    return QUADS[(y >= size // 2) * 2 + (x >= size // 2)]


def png_pattern(size):
    rows = []
    for y in range(size):
        rows.append(b'\x00' + b''.join(bytes(quadrant_rgb(x, y, size)) for x in range(size)))
    raw = b''.join(rows)

    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def box(lo, hi):
    """24 vertices (4 per face), normals, uvs, 36 indices."""
    (x0, y0, z0), (x1, y1, z1) = lo, hi
    faces = [  # normal, 4 corners (counter-clockwise seen from outside)
        ((1, 0, 0), [(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)]),
        ((-1, 0, 0), [(x0, y1, z0), (x0, y0, z0), (x0, y0, z1), (x0, y1, z1)]),
        ((0, 1, 0), [(x1, y1, z0), (x0, y1, z0), (x0, y1, z1), (x1, y1, z1)]),
        ((0, -1, 0), [(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)]),
        ((0, 0, 1), [(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]),
        ((0, 0, -1), [(x0, y1, z0), (x1, y1, z0), (x1, y0, z0), (x0, y0, z0)]),
    ]
    pos, nrm, uv, idx = [], [], [], []
    for n, corners in faces:
        base = len(pos)
        pos += corners
        nrm += [n] * 4
        uv += [(0, 0), (1, 0), (1, 1), (0, 1)]
        idx += [base, base + 1, base + 2, base, base + 2, base + 3]
    return pos, nrm, uv, idx


def main():
    skel = json.load(open(sys.argv[1]))
    out = sys.argv[2]
    colour = sys.argv[3] if len(sys.argv) > 3 else '255,120,0'
    if colour.startswith('pattern'):  # pattern<size>: the quadrant test pattern
        image = png_pattern(int(colour[7:] or 256))
    else:
        image = png_solid(64, 64, tuple(int(c) for c in colour.split(',')))
    targets = ['bone_spine3.mesh', 'bone_head.mesh', 'bone_L-foreArm.mesh']
    # joints: the targets and all their ancestors in RB3's skeleton
    joints = []
    for t in targets:
        chain, n = [], t
        while n in skel:
            chain.append(n)
            n = skel[n]['parent']
        for n in reversed(chain):
            if n not in joints:
                joints.append(n)
    # check the locals compose to the stored worlds
    world = {}
    for n in joints:
        p = skel[n]['parent']
        loc = to44(skel[n]['local'])
        world[n] = mat_mul(loc, world[p]) if p in world else loc
        stored = to44(skel[n]['world'])
        err = max(abs(world[n][i][j] - stored[i][j]) for i in range(4) for j in range(4))
        assert err < 0.05, (n, err)

    def wpos(n):
        return skel[n]['world'][9:12]
    chest = wpos('bone_spine3.mesh')
    head = wpos('bone_head.mesh')
    fa = wpos('bone_L-foreArm.mesh')
    hand = wpos('bone_L-hand.mesh')
    boxes = [
        ('bone_spine3.mesh', (chest[0] - 7, chest[1] - 4.5, chest[2] - 9),
         (chest[0] + 7, chest[1] + 4.5, chest[2] + 5)),
        ('bone_head.mesh', (head[0] - 4, head[1] - 4.5, head[2] - 1),
         (head[0] + 4, head[1] + 4.5, head[2] + 9)),
        ('bone_L-foreArm.mesh', tuple(min(a, b) - 1.5 for a, b in zip(fa, hand)),
         tuple(max(a, b) + 1.5 for a, b in zip(fa, hand))),
    ]
    P, N, UV, J, W, I = [], [], [], [], [], []
    for bone, lo, hi in boxes:
        p, n, uv, idx = box(lo, hi)
        base = len(P)
        P += p
        N += n
        UV += uv
        J += [(joints.index(bone), 0, 0, 0)] * len(p)
        W += [(1.0, 0.0, 0.0, 0.0)] * len(p)
        I += [base + i for i in idx]

    bin_ = bytearray()
    views = []
    accessors = []

    def add(data, target=None):
        while len(bin_) % 4:
            bin_.append(0)
        off = len(bin_)
        bin_.extend(data)
        v = {'buffer': 0, 'byteOffset': off, 'byteLength': len(data)}
        if target:
            v['target'] = target
        views.append(v)
        return len(views) - 1

    def acc(view, ctype, count, typ, **kw):
        accessors.append(dict(bufferView=view, componentType=ctype, count=count, type=typ, **kw))
        return len(accessors) - 1
    a_pos = acc(add(b''.join(struct.pack('<3f', *v) for v in P), 34962), 5126, len(P), 'VEC3',
                min=[min(v[i] for v in P) for i in range(3)], max=[max(v[i] for v in P) for i in range(3)])
    a_nrm = acc(add(b''.join(struct.pack('<3f', *v) for v in N), 34962), 5126, len(N), 'VEC3')
    a_uv = acc(add(b''.join(struct.pack('<2f', *v) for v in UV), 34962), 5126, len(UV), 'VEC2')
    a_j = acc(add(b''.join(struct.pack('<4H', *v) for v in J), 34962), 5123, len(J), 'VEC4')
    a_w = acc(add(b''.join(struct.pack('<4f', *v) for v in W), 34962), 5126, len(W), 'VEC4')
    a_i = acc(add(b''.join(struct.pack('<I', v) for v in I), 34963), 5125, len(I), 'SCALAR')
    # inverse bind matrices (glTFMilo ignores them, but glTF wants them right);
    # glTF's column-major column-vector matrix is the row-vector matrix row by row
    ibm = bytearray()
    for n in joints:
        m = world[n]
        r = [m[i][:3] for i in range(3)]
        t = m[3][:3]
        rt = [[r[j][i] for j in range(3)] for i in range(3)]  # orthonormal: inverse = transpose
        ti = [-sum(t[k] * rt[k][j] for k in range(3)) for j in range(3)]
        inv = [rt[0] + [0], rt[1] + [0], rt[2] + [0], ti + [1]]
        ibm += struct.pack('<16f', *[inv[i][j] for i in range(4) for j in range(4)])
    a_ibm = acc(add(bytes(ibm)), 5126, len(joints), 'MAT4')
    img_view = add(image)

    nodes = []
    for n in joints:
        loc = to44(skel[n]['local'])
        nodes.append({'name': n, 'matrix': [loc[i][j] for i in range(4) for j in range(4)]})
    for k, n in enumerate(joints):
        kids = [joints.index(c) for c in joints if skel[c]['parent'] == n]
        if kids:
            nodes[k]['children'] = kids
    mesh_node = len(nodes)
    nodes.append({'name': 'gltf_gh2test_body', 'mesh': 0, 'skin': 0})
    roots = [k for k, n in enumerate(joints) if skel[n]['parent'] not in joints]
    gltf = {
        'asset': {'version': '2.0', 'generator': 'band3 gh2 smoke test'},
        'scene': 0, 'scenes': [{'nodes': roots + [mesh_node]}],
        'nodes': nodes,
        'meshes': [{'name': 'gltf_gh2test_body', 'primitives': [{
            'attributes': {'POSITION': a_pos, 'NORMAL': a_nrm, 'TEXCOORD_0': a_uv,
                           'JOINTS_0': a_j, 'WEIGHTS_0': a_w},
            'indices': a_i, 'material': 0}]}],
        'skins': [{'joints': list(range(len(joints))), 'inverseBindMatrices': a_ibm,
                   'skeleton': roots[0]}],
        'materials': [{'name': 'gh2test', 'pbrMetallicRoughness': {
            'baseColorTexture': {'index': 0}, 'metallicFactor': 0.0}}],
        'textures': [{'source': 0, 'sampler': 0}],
        'samplers': [{'wrapS': 10497, 'wrapT': 10497}],
        'images': [{'bufferView': img_view, 'mimeType': 'image/png'}],
        'accessors': accessors, 'bufferViews': views,
        'buffers': [{'byteLength': 0}],
    }
    while len(bin_) % 4:
        bin_.append(0)
    gltf['buffers'][0]['byteLength'] = len(bin_)
    js = json.dumps(gltf, separators=(',', ':')).encode()
    js += b' ' * (-len(js) % 4)
    glb = (struct.pack('<III', 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(bin_))
           + struct.pack('<II', len(js), 0x4E4F534A) + js
           + struct.pack('<II', len(bin_), 0x004E4942) + bytes(bin_))
    open(out, 'wb').write(glb)
    print(f'{out}: {len(joints)} joints, {len(P)} vertices, {len(I) // 3} triangles, {len(glb)} bytes')
    print('joints:', joints)


main()

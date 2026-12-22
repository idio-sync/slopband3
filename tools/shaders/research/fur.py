"""RB3's fur (ShaderType 8, NgFur) and the spotlights' sheet of light (ShaderType
2 with option bit 1), modelled and checked against the game's microcode.

DxMesh::DrawFur draws a mesh with a fur material N times, as shells ever
further out along its normals. The vertex shader (CEE4363FD073D82F) skins the
position by two palettes, the bones now (c92..) and, c51.y bones on, the same
bones lagging behind; c50 limits how far the hairs follow the lagging ones and
droop. The pixel shader (FE9FB14CB00F1191) cuts the hairs from s12's alpha.
RenderSheet's pixel shader is 27E3E9CFBEA49E4C (spot_model.hlsli's SpotSheet).

`python fur.py` runs each shader on random inputs against the model and exits
1 on a mismatch; `python fur.py --cases` prints kFurCases in
tests/fur_test.cpp from the microcode.
"""
import math, random, re, sys
import xsim
from hyp import rv, dot, sat, box, close

VS = 'CEE4363FD073D82F'
PS = 'FE9FB14CB00F1191'
SHEET = '27E3E9CFBEA49E4C'
FUR_LITS = {255: [0.0, 1.0, 3.0, 0.0]}
SHEET_LITS = {254: [1.0, 0, 0, 0], 255: [0.5, -0.5, 0.01, 0.625]}
BONES = 3


def deform(c, pos, nrm, bones, weights):
    """the shell's world position and normal"""
    n = int(c[51][1])
    def skin(first, v, w):
        rows = [[c[92 + 3 * (first + int(b)) + r] for r in range(3)] for b in bones]
        return [sum(wt * (dot(m[r], v) + m[r][3] * w) for m, wt in zip(rows, weights))
                for r in range(3)]
    p, N, q = skin(0, pos, 1.0), skin(0, nrm, 0.0), skin(n, pos, 1.0)
    d = [q[k] - p[k] for k in range(3)]
    dn = dot(d, N)
    along = min(max(dn, 0.0), c[50][0])
    t = [d[k] - dn * N[k] for k in range(3)]
    l = math.sqrt(dot(t, t))
    across = min(l, c[50][1])
    g = [N[0] * N[2], N[1] * N[2], N[2] * N[2] - 1]
    gl = math.sqrt(dot(g, g))
    droop = min(c[50][1] - across, max(c[50][3], 0.0))
    hang = max(-N[2], 0.0) * min(c[50][0] - along, max(c[50][2], 0.0))
    x = [p[k] + N[k] * (c[51][0] + along) + (g[k] / gl * droop if gl else 0) +
         (t[k] / l * across if l else 0) for k in range(3)]
    x[2] -= hang
    return x, N


def run_vs(seed):
    random.seed(seed)
    c = {i: [round(v, 3) for v in rv(-1, 1)] for i in range(256)}
    c.update(FUR_LITS)
    c[50] = [round(random.uniform(0, 1.5), 3) for _ in range(2)] + \
            [round(random.uniform(-0.3, 1), 3) for _ in range(2)]
    c[51] = [round(random.uniform(0, 1), 3), float(BONES), 0, 0]
    c[64][3], c[67][3] = -0.01, 1.2
    pos, nrm, uv = ([round(v, 3) for v in rv(lo, 1)] for lo in (-1, -1, 0))
    w = [0.5, 0.25, 0.125] if seed % 3 else [1.0, 0.0, 0.0]
    if seed % 4 == 3:  # nothing lags
        for i in range(3 * BONES):
            c[92 + 3 * BONES + i] = list(c[92 + i])
    bones = [float(random.randrange(BONES)) for _ in range(4)]

    def fetch(op, unit, coord, line):
        m = re.search(r'Offset=(\d+)', line)
        return {0: pos, 4: uv, 5: nrm, 7: w + [0], 8: bones}[int(m.group(1)) if m else 0]
    st = xsim.State(c, {0: [0, 0, 0, 0]}, fetch)
    xsim.run(xsim.load(VS, 'vert'), st)
    return st, c, pos[:3], nrm[:3], bones, w + [1 - sum(w)]


def check_vs(trials):
    bad = 0
    for seed in range(trials):
        st, c, pos, nrm, bones, w = run_vs(seed)
        P, N = deform(c, pos, nrm, bones, w)
        clip = [dot(c[4 + r], P) + c[4 + r][3] for r in range(4)]
        l = math.sqrt(dot(N, N))
        n = [v / l for v in N]
        to = [c[64][k] - P[k] for k in range(3)]
        d = math.sqrt(dot(to, to))
        light = sat(d * c[64][3] + c[67][3]) * sat(dot(n, to) / d)
        b = box(n, c)
        col = [c[0][k] * (c[1][k] + b[k] + light * c[67][k]) for k in range(3)] + [c[0][3] * c[1][3]]
        if not (close(st.o['o1'][:3], P) and close(st.o['oPos'], clip) and close(st.o['o2'], col)):
            bad += 1
            print('MISMATCH', VS, seed, st.o['o1'], P, st.o['o2'], col)
    print(VS, 'vs', trials - bad, '/', trials)
    return bad


def check_ps(trials):
    bad = 0
    for seed in range(trials):
        random.seed(seed)
        c = {11: rv(-1, 3), 12: rv(0, 1)}
        t = {'tf0': rv(0, 1), 'tf12': rv(0, 1)}
        uv, col = rv(0, 1), rv(0, 2)
        st = xsim.State(c, {0: list(uv), 1: rv(), 2: list(col)}, lambda op, unit, *a: t[unit])
        xsim.run(xsim.load(PS), st)
        want = [t['tf0'][k] * col[k] * c[12][k] for k in range(3)]
        want.append(sat(c[11][0] * t['tf12'][3] * t['tf0'][3] * col[3] + c[11][1]) * c[12][3])
        at = [a[2] for a in st.log if a[1] == 'tf12'][0]
        if not (close(st.o['oC0'], want) and close(at[:2], [uv[k] * c[11][2] for k in range(2)])):
            bad += 1
            print('MISMATCH', PS, seed, st.o['oC0'], want)
    print(PS, 'ps', trials - bad, '/', trials)
    return bad


def check_sheet(trials):
    bad = 0
    for seed in range(trials):
        random.seed(seed)
        near, far = 10.0, 10000.0
        c = {i: rv() for i in (10, 90, 91)}
        c.update(SHEET_LITS)
        c[9] = [0.125] * 4
        c[89] = [near, far, 1.0 / 0.9, 0.1 / 0.9]
        c[127] = [random.uniform(0, 5), 1 / far, random.uniform(0, 2000), random.uniform(0, 2000)]
        clip, p = rv(), [v * 50 for v in rv()]
        clip[3] = random.uniform(20, 400)
        depth = random.uniform(20, 400)
        # s9, the scene's depth; s12's is 0, the far plane (RenderBeams binds
        # its default texture)
        z = 1 - ((far - near * far / depth) / (far - near) + c[89][3]) / c[89][2]
        t = {'tf9': [z] * 4, 'tf12': [0.0] * 4, 'tf11': rv(0, 1), 'tf5': rv(0, 1)}
        alpha = random.random()
        st = xsim.State(c, {0: list(clip), 1: list(p), 2: rv(0, 1), 3: [0, 0, 0, alpha]},
                        lambda op, unit, *a: t[unit])
        xsim.run(xsim.load(SHEET), st)
        d = [p[k] - c[10][k] for k in range(3)]
        facing = abs(dot(d, c[91][:3]) / math.sqrt(dot(d, d)) + 0.01)
        dens = t['tf5'][1]
        fog = sat(clip[3] - c[127][0]) * c[127][1] * (c[127][2] + c[127][3] * dens / (0.125 + dens))
        i = c[91][3] * t['tf11'][0] * alpha * (depth >= clip[3]) * (1 - sat(fog)) / facing
        want = [i * c[90][k] for k in range(3)]
        if not close(st.o['oC0'][:3], want):
            bad += 1
            print('MISMATCH', SHEET, seed, st.o['oC0'], want)
    print(SHEET, 'ps', trials - bad, '/', trials)
    return bad


def print_cases():
    f = lambda vs: '{' + ', '.join('%.7gf' % v if '.' in '%.7g' % v else '%.7g' % v for v in vs) + '}'
    for seed in (1, 2, 3, 5, 6, 8):
        st, c, pos, nrm, bones, w = run_vs(seed)
        rows = [v for i in range(6 * BONES) for v in c[92 + i]]
        print('    {%s, %s, %s,\n     {%s},\n     %s, %s,\n     %s,\n     %s},' % (
            f(pos), f(nrm), f(w), ', '.join('%d' % b for b in bones), f(c[50]), '%.7gf' % c[51][0],
            f(rows), f(st.o['o1'][:3])))


if __name__ == '__main__':
    if '--cases' in sys.argv:
        print_cases()
        sys.exit(0)
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 300
    sys.exit(1 if check_vs(n) + check_ps(n) + check_sheet(n) else 0)

"""Deformation measures of a skinned pose against the character's bind (authored) shape.

Per triangle: edge length ratios (posed / bind; the max and the min), area ratio, and a flip
(the posed geometric normal against the bind normal carried by the triangle's own skinning
rotation). Per vertex: drift, the distance between where the blend puts it and where its
dominant bone alone would (a vertex weighted to a bone far from it drifts by inches as soon as
the two bones move differently).

A triangle is flagged when any of: an edge longer than STRETCH x its bind length, an edge
shorter than COMPRESS x, the area grown past AREA x, flipped, or a corner drifting more than
DRIFT inches. Thresholds sit beyond what clean RB3-style skinning shows at bent elbows/knees.
"""
import numpy as np

STRETCH = 1.8
COMPRESS = 0.35
AREA = 3.0
DRIFT = 2.0
DRIFT_WEIGHT = 0.25
MIN_EDGE = 0.02      # inches; shorter bind edges are left out of the ratios


class MeshRest:
    """What doesn't change between poses."""

    def __init__(self, mesh):
        self.mesh = mesh
        f = mesh.faces
        p = np.c_[mesh.pos, np.ones(len(mesh.pos))] @ mesh.world
        self.p = p[:, :3]
        self.f = f
        self.e = self._edges(self.p)
        self.area, self.nrm = self._area_normal(self.p)
        self.valid = (self.area > 1e-6) & (self.e.min(1) > MIN_EDGE)
        self.dom = mesh.dominant() if len(mesh.bones) else np.zeros(len(mesh.pos), int)

    def _edges(self, p):
        f = self.f
        return np.stack([np.linalg.norm(p[f[:, 1]] - p[f[:, 0]], axis=1),
                         np.linalg.norm(p[f[:, 2]] - p[f[:, 1]], axis=1),
                         np.linalg.norm(p[f[:, 0]] - p[f[:, 2]], axis=1)], 1)

    def _area_normal(self, p):
        f = self.f
        c = np.cross(p[f[:, 1]] - p[f[:, 0]], p[f[:, 2]] - p[f[:, 0]])
        a = np.linalg.norm(c, axis=1)
        return 0.5 * a, c / np.maximum(a, 1e-12)[:, None]


def measure(rest, posed_p, S):
    """Per triangle arrays for one mesh in one pose."""
    m = rest.mesh
    e = rest._edges(posed_p)
    ratio = e / np.maximum(rest.e, 1e-9)
    area, nrm = rest._area_normal(posed_p)
    aratio = area / np.maximum(rest.area, 1e-9)
    if len(m.bones):
        M = np.einsum("vk,vkij->vij", m.weights, S[m.slots])[:, :3, :3]
        Mt = M[rest.f].mean(1)
        expect = np.einsum("fi,fij->fj", rest.nrm, Mt)
        p_dom = np.einsum("vi,vij->vj", np.c_[m.pos, np.ones(len(m.pos))], S[rest.dom])[:, :3]
        drift = np.linalg.norm(posed_p - p_dom, axis=1)
    else:
        expect = rest.nrm
        drift = np.zeros(len(posed_p))
    flip = (np.einsum("fi,fi->f", nrm, expect) < 0) & (area > 1e-4)
    tdrift = drift[rest.f].max(1)
    v = rest.valid
    rmax = np.where(v, ratio.max(1), 1.0)
    rmin = np.where(v, ratio.min(1), 1.0)
    ar = np.where(v, aratio, 1.0)
    flags = np.zeros(len(rest.f), np.uint8)
    flags |= (rmax > STRETCH).astype(np.uint8) * 1
    flags |= (rmin < COMPRESS).astype(np.uint8) * 2
    flags |= (ar > AREA).astype(np.uint8) * 4
    flags |= (flip & v).astype(np.uint8) * 8
    flags |= (tdrift > DRIFT).astype(np.uint8) * 16
    # severity per triangle: how far past the limits (0 = clean)
    sev = np.maximum.reduce([np.log2(np.maximum(rmax / STRETCH, 1)),
                             np.log2(np.maximum(COMPRESS / np.maximum(rmin, 1e-3), 1)),
                             np.log2(np.maximum(ar / AREA, 1)) * 0.5,
                             (flip & v) * 1.0,
                             # drift alone (no stretch) is a smooth swing of a part weighted
                             # to distant bones (wings, robes); it counts a quarter
                             DRIFT_WEIGHT * np.maximum(tdrift - DRIFT, 0) / DRIFT])
    return {"rmax": rmax, "rmin": rmin, "aratio": ar, "flip": flip & v, "drift": tdrift,
            "vdrift": drift, "flags": flags, "sev": sev}


FLAG_NAMES = {1: "stretch", 2: "compress", 4: "area", 8: "flip", 16: "drift", 32: "poke"}


def flag_text(fl):
    return "+".join(n for b, n in FLAG_NAMES.items() if fl & b) or "-"


# --- eyes poking through ---------------------------------------------------------------------

POKE = 0.04          # inches an eyeball vertex may come out in front of the skin covering it
POKE_PAIR = 0.6      # an eyeball vertex is paired with skin no farther than this at the bind
EYE_MESH = ("eye-l", "eye-r", "eye_l", "eye_r", "eyeball")


class EyeCover:
    """Eyeballs coming out through the lids or the face: no triangle stretches when an eyeball
    pokes through, so the triangle measures miss it. Each eyeball vertex the skin covers at the
    bind (behind the nearest skin vertex's surface, within POKE_PAIR) is paired with that skin
    vertex; in a pose it is flagged when it lies more than POKE in front of it (along the
    skin's posed normal). Eyeballs: vertices led by bone_L/R-eye, or meshes named like GH2's
    eye-L/eye-R (rigid on the head). Skin: meshes of 200+ vertices with some led by a lid
    bone (the face)."""

    def __init__(self, meshes, rests):
        self.pairs = []     # (eye mesh i, eye vertex idx, skin mesh j, skin vertex idx, d0)
        eye_sel = {}
        for i, (m, r) in enumerate(zip(meshes, rests)):
            if not len(m.bones):
                continue
            nm = m.name.lower()
            dom = [m.bones[k] for k in r.dom]
            sel = np.array([b in ("bone_L-eye.mesh", "bone_R-eye.mesh") for b in dom])
            if any(k in nm for k in EYE_MESH) and "lash" not in nm and "brow" not in nm:
                sel[:] = True
            if sel.any():
                eye_sel[i] = np.nonzero(sel)[0]
        skins = []
        for j, (m, r) in enumerate(zip(meshes, rests)):
            if j in eye_sel or len(m.pos) < 200 or not len(m.bones):
                continue
            if any("lid" in m.bones[k] for k in np.unique(r.dom)):
                n = m.normal @ m.world[:3, :3]
                skins.append((j, r.p, n / np.maximum(np.linalg.norm(n, axis=1), 1e-9)[:, None]))
        for i, idx in eye_sel.items():
            pe = rests[i].p[idx]
            best = np.full(len(idx), np.inf)
            who = [None] * len(idx)
            for j, ps, ns in skins:
                dd = np.linalg.norm(pe[:, None, :] - ps[None, :, :], axis=2)
                k = dd.argmin(1)
                dk = dd[np.arange(len(idx)), k]
                for t in np.nonzero(dk < best)[0]:
                    best[t] = dk[t]
                    who[t] = (j, int(k[t]), float((pe[t] - ps[k[t]]) @ ns[k[t]]))
            for t, v in enumerate(idx):
                if who[t] is not None and best[t] < POKE_PAIR and who[t][2] < -0.01:
                    self.pairs.append((i, int(v), who[t][0], who[t][1], who[t][2]))
        self.eye_meshes = sorted(eye_sel)

    def measure(self, posed, rests):
        """posed: {mesh index: (positions, normals)}. {eye mesh index: (per triangle flag
        bits (32 = poke), per triangle severity, per vertex poke inches)}."""
        out = {}
        if not self.pairs:
            return out
        poke = {i: np.zeros(len(rests[i].p)) for i in self.eye_meshes}
        for i, v, j, k, d0 in self.pairs:
            pe = posed[i][0][v]
            ps, ns = posed[j][0][k], posed[j][1][k]
            d = float((pe - ps) @ ns) / max(float(np.linalg.norm(ns)), 1e-9)
            poke[i][v] = max(poke[i][v], d)
        for i, pk in poke.items():
            tri = pk[rests[i].f].max(1)
            flags = (tri > POKE).astype(np.uint8) * 32
            sev = np.where(tri > POKE, np.minimum(np.log2(1 + np.maximum(tri - POKE, 0) / POKE), 4.0), 0.0)
            out[i] = (flags, sev, pk)
        return out


def measure_character(meshes, rests, worlds, cover=None):
    """measure() for every mesh in one pose, the eye poke (EyeCover) merged into the eyeball
    meshes' flags and severity. Returns [(result, positions, S)] per mesh."""
    out, posed = [], {}
    for i, (m, r) in enumerate(zip(meshes, rests)):
        S = m.skin_mats(worlds)
        p, n = m.skin(worlds, S)
        posed[i] = (p, n)
        out.append((measure(r, p, S), p, S))
    if cover is not None:
        for i, (fl, sev, pk) in cover.measure(posed, rests).items():
            res = out[i][0]
            res["flags"] = res["flags"] | fl
            res["sev"] = np.maximum(res["sev"], sev)
            res["poke"] = pk
    return out

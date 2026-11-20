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


FLAG_NAMES = {1: "stretch", 2: "compress", 4: "area", 8: "flip", 16: "drift"}


def flag_text(fl):
    return "+".join(n for b, n in FLAG_NAMES.items() if fl & b) or "-"

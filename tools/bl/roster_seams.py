"""Smooth short-edge weight discontinuities at the wings and upper arms."""
import numpy as np


TARGETS = {
    "doviculus": {7: .28, 8: .55, 10: .28},
    "drowned_ophelia": {12: .90},
}


def smooth(part, joint_count, radius=.55):
    """Blend on closely spaced connected vertices while retaining long-edge weights."""
    positions = part.positions
    v, j = np.where(part.weights > 0)
    weights = np.zeros((len(positions), joint_count), dtype=np.float32)
    np.add.at(weights, (v, part.joints[v, j]), part.weights[v, j])
    faces = part.faces
    edges = np.vstack((faces[:, [0, 1]], faces[:, [1, 2]], faces[:, [0, 2]]))
    edges = np.unique(np.sort(edges, axis=1), axis=0)
    d = np.linalg.norm(positions[edges[:, 0]] - positions[edges[:, 1]], axis=1)
    valid = d < 2.8 * radius
    edges, d = edges[valid].astype(int), d[valid]
    # Treat duplicated vertices at the source's hard normal and UV seams as neighbors.
    _, weld = np.unique(np.round(positions * 128).astype(int), axis=0, return_inverse=True)
    size = np.bincount(weld)
    welded = np.zeros((len(size), joint_count), dtype=np.float32)
    for _ in range(5):
        welded[:] = 0
        np.add.at(welded, weld, weights)
        weights = welded[weld] / size[weld, None]
        a, b = edges.T
        strength = np.exp(-.5 * (d / radius) ** 2) * 2
        total = np.ones(len(positions))
        np.add.at(total, a, strength)
        np.add.at(total, b, strength)
        blended = weights.copy()
        np.add.at(blended, a, weights[b] * strength[:, None])
        np.add.at(blended, b, weights[a] * strength[:, None])
        weights = blended / total[:, None]
    joints = np.argsort(weights, axis=1)[:, -4:][:, ::-1]
    chosen = np.take_along_axis(weights, joints, axis=1)
    part.weights = (chosen / chosen.sum(1, keepdims=True)).astype(np.float32)
    part.joints = np.where(part.weights > 0, joints, 0)

"""Smooth short-edge weight discontinuities at the wings and upper arms."""
import numpy as np


TARGETS = {
    # Doviculus's skin (7, 8) tears at the armpits (~45 edges past 3x in venue captures). 1.5 in
    # took ghcheck 59.5 -> 45.2, but in game the upper arms then stretched along their length
    # (~237 edges past 3x, p99 10x, twice); smoothing only within 9 in of the shoulders did the
    # same (160-173). Both reorder mesh 7's bone list (L-clavicle slot 10 -> 1; indices in range,
    # weights sum to 1), which no other smoothed mesh did: suspect the game's or the native
    # renderer's handling of that palette, not the weights. Left unsmoothed (2026-11-24).
    "doviculus": {7: .28, 8: .55, 10: .28},
    "drowned_ophelia": {12: .90},
    # Kage's thick legs (2, 5) and arms (7, 9) tore at the knees and elbows: a wide blend
    # took ghcheck 512 -> 371 and the rest-pose tear 89 -> 37 in2. Smoothing Mangus, or
    # splitting the Sleeve helpers onto the clavicles, made him worse (2026-11-24).
    "kage": {2: 3.0, 5: 3.0, 7: 3.0, 9: 3.0},
    # Ozzy's hood (16) and robe (17) tore at the armpits and over the clavicles (16 edges past
    # 3x in a venue capture): ghcheck 88 -> 27.5, shoulders 411 -> 181, rest tear 4.9 -> 0 in2
    "ozzy": {16: 3.0, 17: 3.0},
    # Ophelia (Robed)'s robe (13) at the arms: ghcheck 131 -> 95; in game 0 edges past 3x twice
    "ophelia_robed": {13: 3.0},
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

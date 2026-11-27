"""Hang hair strands that the source rig binds sticking out, before the mesh is bound to Band3.

General Lionwhyte's hair is his wings: his bind pose spreads them about 245 in wide. On the
ground Brütal Legend simulates only the top strands (the SimulationData
characters/bipeds/l01_lionwhyte/l01_lionwhyte lists Tp_* chains alone; the wing chains are in
l01_lionwhyte_fly), pulled toward a posed shape from his animations (HairPoseWeight,
HairPosedConstraints), which aren't read here. build_roster keeps only the compact head pieces,
whose top strands then stood out from his head like a starburst. `drape` turns each matched
chain about its root so it falls outward, back and down, as gravity would, and re-skins the
vertices the chains carry with the source weights; the mesh is then bound rigidly to the head.
"""
import re

import numpy as np


def _subtree(parents, root):
    out, stack = [], [root]
    while stack:
        j = stack.pop()
        out.append(j)
        stack.extend(i for i, p in enumerate(parents) if p == j)
    return out


def _depth(parents, j):
    d = 0
    while parents[j] >= 0:
        j = parents[j]
        d += 1
    return d


def _align(a, b):
    """Rotation matrix (row-vector convention: v @ R) turning direction a onto b."""
    a = a / np.linalg.norm(a)
    b = b / np.linalg.norm(b)
    v = np.cross(a, b)
    c = float(np.dot(a, b))
    if np.linalg.norm(v) < 1e-8:
        return np.eye(3)
    k = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    m = np.eye(3) + k + k @ k * (1 / (1 + c))  # column convention: m @ a = b
    return m.T


def drape(names, parents, worlds, parts, pattern, droop_deg=45.0, forward_max=-0.25):
    """Pose the chains whose joints match `pattern` (group 1: the chain, group 2: its link)
    so each points outward and back, `droop_deg` below horizontal (chains already lower keep
    theirs), its forward component at most `forward_max`; re-skin `parts` in place.
    The source rig is Y up, +Z forward, joint worlds row-vector 4x4. Returns the chains moved."""
    chains = {}
    for i, n in enumerate(names):
        m = re.fullmatch(pattern, n)
        if m:
            chains.setdefault(m[1], []).append((int(m[2]), i))
    posed = worlds.astype(np.float64).copy()
    moved = []
    for key, links in sorted(chains.items(), key=lambda kv: _depth(parents, min(kv[1])[1])):
        links.sort()
        root, tip = links[0][1], links[-1][1]
        p = posed[root, 3, :3].copy()
        d = posed[tip, 3, :3] - p
        if np.linalg.norm(d) < 1e-6:
            continue
        d = d / np.linalg.norm(d)
        side = np.array([d[0], 0.0, min(d[2], forward_max)])
        if np.linalg.norm(side) < 1e-3:
            side = np.array([0.0, 0.0, -1.0])
        side /= np.linalg.norm(side)
        drop = np.radians(droop_deg)
        target = side * np.cos(drop) - np.array([0.0, 1.0, 0.0]) * np.sin(drop)
        if d[1] < target[1] and d[2] <= forward_max:
            continue  # already hangs lower, and not over the face
        r = _align(d, target)
        for j in _subtree(parents, root):
            posed[j, :3, :3] = posed[j, :3, :3] @ r
            posed[j, 3, :3] = (posed[j, 3, :3] - p) @ r + p
        moved.append(key)
    skin = np.einsum("jab,jbc->jac", np.linalg.inv(worlds.astype(np.float64)), posed)
    changed = np.flatnonzero(np.abs(skin - np.eye(4)).max(axis=(1, 2)) > 1e-7)
    for part in parts:
        if not len(part.faces) or not np.isin(part.joints[part.weights > 0], changed).any():
            continue
        m = np.einsum("vk,vkab->vab", part.weights, skin[part.joints])
        pos = np.c_[part.positions.astype(np.float64), np.ones(len(part.positions))]
        part.positions = np.einsum("va,vab->vb", pos, m)[:, :3].astype(part.positions.dtype)
        n = np.einsum("va,vab->vb", part.normals.astype(np.float64), m[:, :3, :3])
        part.normals = (n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)).astype(part.normals.dtype)
    return moved

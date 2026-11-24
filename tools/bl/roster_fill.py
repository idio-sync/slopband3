"""Fill body the source never modelled because a costume always hid it.

Emperor Doviculus has no hips or upper thighs: his torso ends near the pelvis (z 53 in the bind)
and his boots start at z 38; in Brütal Legend his long tabard covers the gap. build_roster pins
that tabard to the pelvis (weighted to the legs it tears between the knees, and any thigh
weight swings it up when he sits at the drums), so in a wide stance the boots swung out from
under it with nothing joining them to him. `hips` adds one tapered tube per leg from the waist
into the boot top, in the boots' own material and colour, weighted from the pelvis at the top
to the thigh below the hip joint: the top stays with the body, the rest follows the boot.
"""
import numpy as np

from lita_probe import Part

SEGMENTS = 16


def hips(parts, joints, fitted, materials, material, z_top=53.0, z_bottom=35.0, blend=(49.0, 43.0)):
    """Append the two leg tubes as a Part on `material` (a source material path); return it.
    Positions are the fitted bind (inches, Milo axes, z up). Each tube's lower rings take the
    size of its boot's top (the material's vertices just above z_bottom led by that thigh)."""
    index = {j: i for i, j in enumerate(joints)}
    pelvis = index["bone_pelvis.mesh"]
    mat = materials.index(material)
    boots = [p for p in parts if p.material == mat and len(p.faces)]
    pos, nrm, uv, jnt, wts, faces = [], [], [], [], [], []
    for side in ("L", "R"):
        thigh = index[f"bone_{side}-thigh.mesh"]
        tw = fitted[thigh][3, :3]
        # the boot's top: its vertices just above z_bottom led by this thigh
        top = [(p.positions[sel], p.uv[sel]) for p in boots
               for sel in [((p.positions[:, 2] > z_bottom - 2) & (p.positions[:, 2] < z_bottom + 4)
                            & (p.joints[np.arange(len(p.joints)), p.weights.argmax(1)] == thigh))] if sel.any()]
        if not top:
            raise ValueError(f"no boot top for {side}")
        bp = np.concatenate([t[0] for t in top])
        buv = np.concatenate([t[1] for t in top]).mean(0)
        b_centre = bp.mean(0)
        b_radius = float(np.percentile(np.linalg.norm(bp[:, :2] - b_centre[:2], axis=1), 90)) + .15
        rings = np.linspace(z_top, z_bottom, 7)
        base = len(pos)
        for ri, z in enumerate(rings):
            t = (z_top - z) / (z_top - z_bottom)  # 0 at the waist, 1 at the boot
            cx = tw[0] * (.6 + .4 * t) + (b_centre[0] - tw[0]) * t
            cy = tw[1] * (1 - t) + b_centre[1] * t
            r = 4.6 * (1 - t) + b_radius * t
            w_thigh = float(np.clip((blend[0] - z) / (blend[0] - blend[1]), 0, 1))
            for k in range(SEGMENTS):
                a = 2 * np.pi * k / SEGMENTS
                d = np.array([np.cos(a), np.sin(a), 0.0])
                pos.append([cx + r * d[0], cy + r * d[1], z])
                nrm.append(d)
                # a small patch of the boot's texture (not one point: the tangents need a span)
                uv.append(buv + np.array([.02 * k / SEGMENTS, .01 * ri / len(rings)]))
                jnt.append([thigh, pelvis, 0, 0])
                wts.append([w_thigh, 1 - w_thigh, 0, 0])
        for ring in range(len(rings) - 1):
            for k in range(SEGMENTS):
                a = base + ring * SEGMENTS + k
                b = base + ring * SEGMENTS + (k + 1) % SEGMENTS
                c, d = a + SEGMENTS, b + SEGMENTS
                faces += [[a, c, b], [b, c, d]]
    weights = np.array(wts, np.float32)
    joints_ = np.array(jnt)
    joints_ = np.where(weights > 0, joints_, 0)
    part = Part(mat, np.array(pos, "<f4"), np.array(nrm, "<f4"), np.array(uv, np.float32),
                joints_, weights, np.array(faces, np.int64),
                np.array(uv, np.float32), np.zeros(len(pos), np.float32))
    parts.append(part)
    return part

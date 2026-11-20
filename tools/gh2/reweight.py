"""Targeted reweighting of a converted Guitar Hero character's skin weights (an experiment for
the bind question: what moving weights off the torso buys against the tearing, without
changing the character's proportions). Applied to the exporters' primitives before the bind
(gh2gltf.py / gh3gltf.py --reweight), with positions and joints in the bind (Milo space).

Rules (a preset name or a JSON file holding a list of them):

  {"rule": "sleeves", "from": [bones], "start": -0.15, "band": 0.4, "radius": 5.0}
      Weight on the `from` bones (default spine3 and the clavicles) of a vertex around and past
      the shoulder along the upper arm (its projection on shoulder -> elbow, as a fraction s of
      the arm's length) and within `radius` in of the arm's axis moves to the arm: a share
      smoothstep((s - start) / band) of it, to upperTwist1, upperTwist2 or upperArm by s
      (thirds; the shoulder cap to upperTwist1). Sleeves and jacket shoulders then turn with
      the arm instead of staying with the chest.
  {"rule": "rigid", "match": "hair", "from": [bones], "to": bone}
      In primitives whose name holds `match`, the `from` bones' weight (default spine3, spine2,
      neck) moves to `to` (default the head): hair tips then follow the head, not the back.
  {"rule": "far", "from": [bones], "to": bone, "r0": 7.0, "r1": 5.0}
      A vertex farther than r0 in from `to`'s bone segment (default spine3 -> neck) moves a
      share smoothstep((d - r0) / r1) of the `from` bones' weight (default the clavicles) to
      `to` (default spine3): wings and capes ride rigidly on the upper back, not half on a
      shoulder.

The drop-ins (dropin.py --reweight auto, the default) use "hair" for everyone and "hair+far"
for GH3's Grim Ripper (AUTO): neither changes a proportion; the sleeve rule made Judy worse.
"""
import json
import os

import numpy as np

SIDES = ("L", "R")
ARM = ("upperTwist1", "upperTwist2", "upperArm")
PRESETS = {
    # GH3 Judy Nails' top: sleeves on spine3 (torso accessories folded) and the upper twists
    "sleeves": [{"rule": "sleeves"}],
    "sleeves+hair": [{"rule": "sleeves"}, {"rule": "rigid", "match": "hair"}],
    # Grim Ripper's wings and cape: half on a clavicle, half on spine3
    "wings": [{"rule": "far"}, {"rule": "sleeves", "from": ["bone_spine3.mesh"]}],
    # the drop-ins' defaults (dropin.py): no proportion change, no sleeve moves
    "hair": [{"rule": "rigid", "match": "hair"}],
    "hair+far": [{"rule": "rigid", "match": "hair"}, {"rule": "far"}],
}
# dropin.py --reweight auto: per prefab, else "hair"
AUTO = {"prefab_gh3_ripper_1": "hair+far"}


def auto(prefab):
    return AUTO.get(prefab, "hair")


def b(name):
    return f"bone_{name}.mesh"


def smoothstep(x):
    x = np.clip(x, 0.0, 1.0)
    return x * x * (3 - 2 * x)


def seg_dist(p, a, c):
    """Distance from points p to the segment a-c, and the fraction along it."""
    d = c - a
    t = np.clip(((p - a) @ d) / max(float(d @ d), 1e-9), 0.0, 1.0)
    return np.linalg.norm(p - (a + t[:, None] * d), axis=1), t


def load(spec):
    if spec in PRESETS:
        return PRESETS[spec]
    with open(spec, encoding="utf-8") as f:
        return json.load(f)


def apply(prims, worlds, rules, names=None, note=print):
    """prims: the exporters' {key: {"pos": [arrays], "inf": [{joint: weight}]}}; worlds: the
    bind's joint world matrices; names: {key: name} for the rigid rule's `match`."""
    names = names or {k: str(k) for k in prims}
    pos_of = {j: w[3, :3] for j, w in worlds.items()}
    for rule in rules:
        kind = rule["rule"]
        moved = 0.0
        touched = 0
        for key, p in prims.items():
            pos = np.concatenate(p["pos"]) if p["pos"] else np.zeros((0, 3))
            inf = p["inf"]
            if kind == "sleeves":
                src = set(rule.get("from", [b("spine3"), b("L-clavicle"), b("R-clavicle")]))
                start = float(rule.get("start", -0.15))
                band = float(rule.get("band", 0.4))
                radius = float(rule.get("radius", 5.0))
                for s in SIDES:
                    sh, el = b(f"{s}-upperArm"), b(f"{s}-foreArm")
                    if sh not in pos_of or el not in pos_of:
                        continue
                    a, c = pos_of[sh], pos_of[el]
                    axis = c - a
                    ln = float(np.linalg.norm(axis))
                    frac = ((pos - a) @ axis) / (ln * ln)
                    radial = np.linalg.norm(pos - (a + frac[:, None] * axis), axis=1)
                    share = smoothstep((frac - start) / band) * (radial < radius)
                    for v in np.nonzero(share > 0)[0]:
                        acc = inf[v]
                        w = sum(acc.get(j, 0.0) for j in src)
                        if w <= 0:
                            continue
                        k = min(max(int(frac[v] * 3), 0), 2)
                        target = b(f"{s}-{ARM[k]}")
                        if target not in worlds:
                            target = sh
                        m = w * float(share[v])
                        for j in src:
                            if j in acc:
                                acc[j] -= acc[j] * float(share[v])
                        acc[target] = acc.get(target, 0.0) + m
                        moved += m
                        touched += 1
            elif kind == "rigid":
                if rule.get("match", "hair") not in names.get(key, str(key)).lower():
                    continue
                src = set(rule.get("from", [b("spine3"), b("spine2"), b("neck")]))
                to = rule.get("to", b("head"))
                for acc in inf:
                    w = sum(acc.pop(j, 0.0) for j in list(acc) if j in src)
                    if w > 0:
                        acc[to] = acc.get(to, 0.0) + w
                        moved += w
                        touched += 1
            elif kind == "far":
                src = set(rule.get("from", [b("L-clavicle"), b("R-clavicle")]))
                to = rule.get("to", b("spine3"))
                end = rule.get("end", b("neck"))
                r0, r1 = float(rule.get("r0", 7.0)), float(rule.get("r1", 5.0))
                d, _ = seg_dist(pos, pos_of[to], pos_of.get(end, pos_of[to]))
                share = smoothstep((d - r0) / r1)
                for v in np.nonzero(share > 0)[0]:
                    acc = inf[v]
                    w = 0.0
                    for j in src:
                        if j in acc:
                            m = acc[j] * float(share[v])
                            acc[j] -= m
                            w += m
                    if w > 0:
                        acc[to] = acc.get(to, 0.0) + w
                        moved += w
                        touched += 1
            else:
                raise ValueError(f"unknown reweight rule {kind!r}")
            for acc in inf:
                for j in [j for j, w in acc.items() if w <= 1e-6]:
                    del acc[j]
        note(f"reweight {kind}: {touched} vertices, {moved:.1f} weight moved")


def describe(spec):
    rules = load(spec)
    return spec if spec in PRESETS else os.path.basename(spec), rules

"""Adapt the source's weighted hanging pieces to Band3's CharHair simulation."""
from collections import defaultdict
import re

import hairphys
import numpy as np


# Ozzy's ((?:Lf|Rt)_Bk_Hair) and Drowned Ophelia's ((?:Lf|Rt)_Hair[A-Z]) hair stay rigid: in
# tools/ghcheck/clothsim.py over RB3's clips Ozzy's stretched 7.5x (16 faces past 3x; rigid
# 1.3x) and Drowned Ophelia's went into her face more than rigid (31 vertices to 17) (2026-11-24)
HAIR = {
    "ophelia": r"([A-I]Hair|WhispyHair)(\d+)",
    "lars": r"(HairChunk[A-I])(\d+)",
    "kill_master": r"((?:Lf|Md|Rt)_Hair)(\d+)",
    "eddie": r"(Fr_Hair|Hair[A-E])(\d+)",
    "lita": r"(Hair[A-N]Chunk)(\d+)",
}
CLOTH = {
    "ophelia_robed": (r"(?:Lf|Rt)_(Bk_Robe|Fr_Robe)(\d+)", "pelvis"),
    "lionwhyte": (r"((?:Lf|Rt)_Sash)(\d+)", "pelvis"),
    "doviculus": (r"((?:Bk|Ft)_Skirt)(\d+)", "pelvis"),
}


# How far Ozzy's sleeve tassels follow their strands: at .55 they flapped out 19 in and
# jittered in clothsim; at .25 they swing up to 8.7 in
TASSEL_WEIGHT = .25


def add_physics(character, source_names, source_world, original, parts, rig, joints, parents, fitted, note):
    name = character.id
    objects, tips = [], {}
    world = dict(zip(joints, fitted))
    scale = character.scale
    locations = source_world[:, 3, [0, 2, 1]].copy() * (-scale, scale, scale)
    meshes = [(src, part) for src, part in zip(original, parts) if len(part.faces)]
    pts = np.concatenate([p.positions for _, p in meshes])
    dominant = [joints[j] for _, p in meshes for j in p.joints[np.arange(len(p.positions)), p.weights.argmax(1)]]
    templates = []
    patterns = []
    if name in HAIR:
        patterns.append(("hair", HAIR[name], "head", None))
        templates.extend(hairphys.rb3_templates(character.gender))
    if name in CLOTH:
        pattern, parent = CLOTH[name]
        patterns.append(("cloth", pattern, parent, hairphys.F_LEGS))
        templates.extend(hairphys.rb3_leg_templates(character.gender))
    if name == "ozzy":
        for source, side, flags in (("Lf", "L", hairphys.F_LEFT), ("Rt", "R", hairphys.F_RIGHT)):
            patterns.append(("tassels", rf"({source}_TassleChain[AB])(\d+)", f"{side}-upperArm", flags))
            patterns.append(("tassels", rf"({source}_TassleChain[CD])(\d+)", f"{side}-foreArm", flags))
    if not patterns:
        return fitted, None
    collides = hairphys.fit_collides(templates, rig.world, rig.ancestors, world, pts, dominant,
                                   rig.ancestors, note=note)
    for kind, pattern, parent, hookup in patterns:
        anchor = f"bone_{parent}.mesh"
        anchor_id = joints.index(anchor)
        groups = defaultdict(list)
        for idx, source_name in enumerate(source_names):
            match = re.fullmatch(pattern, source_name)
            if match:
                groups[match[1]].append((int(match[2]), idx))
        strands = []
        for group, members in sorted(groups.items()):
            first = min(link for link, _ in members)
            roots = [idx for link, idx in members if link == first]
            hair = kind == "hair"
            if hair:
                second = [idx for link, idx in members if link == first + 1]
                if second:
                    roots = second
            root = locations[roots].mean(0)
            weights = [np.sum(np.where(np.isin(src.joints, [j for _, j in members]), src.weights, 0), axis=1)
                       for src, _ in meshes]
            delta = pts - root
            # Take the weighted tips below the pivot. Strands near the scalp
            # or wrapping forward over the face retain their rigid attachment.
            weight = np.concatenate(weights)
            tips_mask = (weight > .22) & (delta[:, 2] < -2)
            if tips_mask.sum() < 12:
                continue
            reach = np.average(delta[tips_mask], axis=0, weights=weight[tips_mask])
            if reach[2] > -.45 * np.linalg.norm(reach):
                continue
            if hair and root[1] > world[anchor][3, 1] + 1.25:
                continue
            direction = reach / np.linalg.norm(reach)
            projection = delta @ direction
            length = float(np.clip(np.percentile(projection[tips_mask], 87), 3, 17 if hair else 29))
            transfer = np.clip((projection - .25) / (length * .55), 0, 1) * weight
            weight_limit = .27 if name == "ozzy" and hair else .82
            if kind != "hair":
                weight_limit = .24 if name == "ophelia_robed" else TASSEL_WEIGHT if kind == "tassels" else .66
            transfer *= weight_limit
            if transfer.max() < .06:
                continue
            joint = f"bone_hair_{'cloth_' if not hair else ''}{group.lower()}-01"
            frame, = hairphys.chain_frames([root], direction)
            new_id = len(joints)
            offset = 0
            assigned = 0
            for _, part in meshes:
                amount = transfer[offset:offset + len(part.positions)]
                offset += len(part.positions)
                for vertex in np.flatnonzero(amount > .018):
                    row = dict(zip(part.joints[vertex][part.weights[vertex] > 0],
                                   part.weights[vertex][part.weights[vertex] > 0]))
                    head_weight = row.get(anchor_id, 0)
                    mass = min(float(amount[vertex]), head_weight)
                    if mass <= .015:
                        continue
                    row[anchor_id] -= mass
                    row[new_id] = mass
                    take = sorted(row.items(), key=lambda item: item[1], reverse=True)[:4]
                    if new_id not in dict(take):
                        continue
                    part.joints[vertex] = 0
                    part.weights[vertex] = 0
                    total = sum(w for _, w in take)
                    for col, (j, w) in enumerate(take):
                        part.joints[vertex, col] = j if w > 0 else 0
                        part.weights[vertex, col] = w / total
                    assigned += 1
            if not assigned:
                continue
            joints.append(joint)
            parents.append(anchor_id)
            world[joint] = frame
            tips[joint] = length
            region = hairphys.strand_kind(np.array([root, root + direction * length]), world[anchor]) if hair else "cloth"
            strands.append({"joints": [joint], "parent": anchor, "kind": region,
                            "hookup": hairphys.HOOKUP[region] if hair else hookup,
                            "radius": .35, "outer": .75})
        if strands:
            obj = next((obj for obj in objects if obj["name"] == f"bl_{kind}.hair"), None)
            if obj:
                obj["strands"].extend(strands)
            else:
                objects.append({"name": f"bl_{kind}.hair", "strands": strands,
                                "physics": {"stiffness": .30 if kind == "hair" else .48,
                                            "torsion": .94, "inertia": .3, "gravity": .45, "weight": .7}})
    if not objects:
        return fitted, None
    spec = hairphys.build_spec_objects(objects, world, tips, world["bone_head.mesh"], collides, note=note)
    return np.array([world[joint] for joint in joints]), spec

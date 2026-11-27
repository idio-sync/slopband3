"""Build an isolated Band3 drop-in from the decoded Lita assets."""
from pathlib import Path


from lita_probe import WORK, REPO, load, export, np

from gh2gltf import DEFAULT_SKELETON, Skeleton, hand_fit_transforms, orthonormal, swing
from gh2_meta import chardesc
from dropin import convert, write_lengths

PREFAB = "prefab_bl_lita"
PROFILE = WORK / "dropin"
CHARACTERS = PROFILE / "game" / "char" / "main" / "custom" / "characters"


def rb3(short):
    return f"bone_{short}.mesh"


def direct_map():
    names = {
        "Root": "pelvis", "Pelvis": "pelvis", "Spine1": "spine1", "Spine2": "spine2",
        "Spine3": "spine3", "SpineTop": "spine3", "Neck1": "neck", "Neck2": "neck",
        "Head": "head", "Jaw": "jaw",
    }
    limbs = {
        "Leg": "thigh", "Knee": "knee", "Ankle": "ankle", "Toe": "toe",
        "Clavicle": "clavicle", "Shoulder": "upperArm", "Elbow": "foreArm",
        "Forearm": "foreArm", "Wrist": "hand",
        "Metacarpal": "hand",
    }
    for source, target in (("Lf", "L"), ("Rt", "R")):
        names.update({f"{source}_{key}": f"{target}-{value}" for key, value in limbs.items()})
        for digit, game_name in (("Index", "index"), ("Middle", "middlefinger"), ("Pinky", "pinky"),
                                 ("Ring", "ringfinger"), ("Thumb", "thumb")):
            for link in range(1, 4):
                names[f"{source}_{digit}{link}"] = f"{target}-{game_name}{link:02d}"
    return {source: rb3(target) for source, target in names.items()}


def fit(names, parents, worlds, parts, rig, stable_torso=False, scale=35.0, extra_map=None):
    """extra_map: more {source joint: RB3 joint} (build_roster's eyes and lids)."""
    axis = np.array([[-1, 0, 0], [0, 0, 1], [0, 1, 0]], np.float64)
    direct = direct_map()
    direct.update(extra_map or {})
    unknown = set(direct.values()) - rig.world.keys()
    if unknown:
        raise ValueError(f"Unknown RB3 bones: {sorted(unknown)}")
    targets = []
    anchors = {}
    for i, name in enumerate(names):
        target = direct.get(name)
        if target is None:
            target = targets[parents[i]]
        elif name not in {"SpineTop", "Neck2", "Jaw", "Lf_Forearm", "Rt_Forearm",
                          "Lf_Metacarpal", "Rt_Metacarpal"}:
            anchors[target] = worlds[i, 3, :3] @ axis * scale
        targets.append(target)

    required = set(targets)
    for joint in set(required):
        required.update(parent for parent in rig.ancestors(joint) if parent.startswith("bone_"))
    order = sorted(required, key=lambda j: (len(rig.ancestors(j)), j))
    child_for = {
        "spine1": "spine2", "spine2": "spine3", "spine3": "neck", "neck": "head",
    }
    for side in ("L", "R"):
        child_for.update({f"{side}-{parent}": f"{side}-{child}"
                          for parent, child in (("clavicle", "upperArm"), ("upperArm", "foreArm"),
                                                ("foreArm", "hand"), ("hand", "middlefinger01"),
                                                ("thigh", "knee"), ("knee", "ankle"), ("ankle", "toe"))})
    parent_by_joint = {joint: next((p for p in rig.ancestors(joint) if p in required), None)
                       for joint in order}
    children = {joint: [child for child, parent in parent_by_joint.items() if parent == joint]
                for joint in order}
    rests = {joint: orthonormal(rig.world[joint]) for joint in order}
    torso = {rb3(short) for short in ("spine1", "spine2", "spine3", "neck", "head_nod", "head",
                                    "L-clavicle", "R-clavicle")}
    fitted, swings = {}, {}
    for joint in order:
        parent = parent_by_joint[joint]
        rest = rests[joint]
        choice = child_for.get(joint[len("bone_"):-len(".mesh")])
        child = rb3(choice) if choice else (children[joint][0] if len(children[joint]) == 1 else None)
        rotation = swings.get(parent, np.eye(3))
        if stable_torso and joint in torso:
            rotation = np.eye(3)
        elif (joint != rb3("pelvis") and not rig.under_head(joint)
                and joint in anchors and child in anchors):
            start_dir = rests[child][3, :3] - rest[3, :3]
            end_dir = anchors[child] - anchors[joint]
            if np.linalg.norm(start_dir) > .05 and np.linalg.norm(end_dir) > .05:
                rotation = swing(start_dir, end_dir)
        if joint in anchors:
            fitted[joint] = rest.copy()
            fitted[joint][:3, :3] = rest[:3, :3] @ rotation
            fitted[joint][3, :3] = anchors[joint]
        else:
            fitted[joint] = rest @ np.linalg.inv(rests[parent]) @ fitted[parent]
        swings[joint] = rotation

    ids = {joint: i for i, joint in enumerate(order)}
    mapped = np.array([ids[target] for target in targets])
    hand_fit, hand_worlds = hand_fit_transforms(rig, order, fitted)
    hand_xf = np.array([hand_fit.get(joint, np.eye(4)) for joint in order])
    jaw, head = ids[rb3("jaw")], ids[rb3("head")]
    for part in parts:
        part.positions = (part.positions @ axis * scale).astype("<f4")
        part.normals = (part.normals @ axis).astype("<f4")
        slots = mapped[part.joints]
        transforms = np.einsum("vi,vijk->vjk", part.weights, hand_xf[slots])
        part.positions = np.einsum("vi,vij->vj", np.c_[part.positions, np.ones(len(slots))],
                                   transforms)[:, :3].astype("<f4")
        inverse_normal = np.linalg.inv(transforms[:, :3, :3]).transpose(0, 2, 1)
        normals = np.einsum("vi,vij->vj", part.normals, inverse_normal)
        part.normals = (normals / np.linalg.norm(normals, axis=1, keepdims=True)).astype("<f4")
        # Collapse multiple source bones that now point to the same RB3 joint.
        for vertex in range(len(slots)):
            seen = {}
            for column in range(slots.shape[1]):
                if part.weights[vertex, column] == 0:
                    continue
                joint = slots[vertex, column]
                if joint in seen:
                    part.weights[vertex, seen[joint]] += part.weights[vertex, column]
                    part.weights[vertex, column] = 0
                else:
                    seen[joint] = column
            if jaw in seen:
                column = seen[jaw]
                excess = part.weights[vertex, column] * 0.35
                if head in seen:
                    head_column = seen[head]
                else:
                    free = np.flatnonzero(part.weights[vertex] == 0)
                    if not len(free):
                        continue
                    head_column = free[0]
                    slots[vertex, head_column] = head
                part.weights[vertex, column] -= excess
                part.weights[vertex, head_column] += excess
        part.joints = np.where(part.weights > 0, slots, 0)
    fitted.update(hand_worlds)
    return order, [ids.get(parent_by_joint[joint], -1) for joint in order], np.array([fitted[j] for j in order])


def main():
    names, parents, worlds, parts, materials = load()
    skeleton = Skeleton(DEFAULT_SKELETON, "female")
    names, parents, worlds = fit(names, parents, worlds, parts, skeleton)
    print(f"Mapped to {len(names)} RB3 joints")
    glb = WORK / f"{PREFAB}.glb"
    export(glb, names, parents, worlds, parts, materials)

    gen = CHARACTERS / "gen"
    gen.mkdir(parents=True, exist_ok=True)
    milo = gen / f"{PREFAB}.milo_xbox"
    exe = REPO / "out" / "thirdparty" / "gltfmilo" / "release" / "MiloGLTFUtils.exe"
    ok, log = convert(str(exe), str(glb), str(milo), str(WORK))
    (WORK / "gltfmilo.log").write_text(log, encoding="utf-8")
    if not ok:
        raise RuntimeError(f"glTFMilo did not finish. See {WORK / 'gltfmilo.log'}")
    write_lengths(str(glb), PREFAB, "female", DEFAULT_SKELETON, "full", str(PROFILE))
    (gen / PREFAB).write_bytes(chardesc(PREFAB, "female"))
    (CHARACTERS / "names_bl.txt").write_text(f"{PREFAB}\t[BL] Lita\n", encoding="ascii")
    print(f"Built {milo} ({milo.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()

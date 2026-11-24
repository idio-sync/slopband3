from build_roster import *
import subprocess


def smooth_shoulders(part, names, mode):
    fix = {names.index(n) for n in ("SpineTop", "Spine3", "Lf_Shoulder", "Lf_Sleeve",
                                   "Rt_Shoulder", "Rt_Sleeve", "Lf_Clavicle", "Rt_Clavicle")}
    spine = names.index("Spine3")
    shoulder = [names.index(side + "_Shoulder") for side in ("Rt", "Lf")]
    for v, pos in enumerate(part.positions):
        valid = part.weights[v] > 0
        w = dict()
        group = 0.
        for j, mass in zip(part.joints[v][valid], part.weights[v][valid]):
            if j in fix:
                group += mass
            else:
                w[j] = w.get(j, 0.) + mass
        if group < .04:
            continue
        x, y, z = pos * 35
        x = abs(x)
        if mode == "wide":
            lower, upper = 7.5, 23.0
        elif mode == "stable":
            lower, upper = 12.0, 24.0
        else:
            lower, upper = 8.0, 16.5
        amount = np.clip((x - lower) / (upper - lower), 0., 1.)
        amount = amount * amount * (3 - 2 * amount)
        if y < 51 and x < 17:
            amount *= np.clip((y - 40) / 11, 0., 1.)
        arm = shoulder[int(pos[0] >= 0)]
        w[arm] = group * amount
        w[spine] = group * (1 - amount)
        weighted = sorted(w.items(), key=lambda item: -item[1])[:4]
        norm = sum(mass for _, mass in weighted)
        part.weights[v] = 0
        part.joints[v] = 0
        for k, (j, mass) in enumerate(weighted):
            part.joints[v, k] = j
            part.weights[v, k] = mass / norm


def trial(mode):
    c = next(c for c in CAST if c.id == "mangus")
    names, parents, worlds = read_rig(resources("Rig",[c.path])[c.path])
    raw,size = get_mesh(c.path)
    parts,mats = read_mesh(raw, size, len(names))
    surfaces = Materials(mats, parts)
    configure_parts(c, names, parents, worlds, parts, mats, source=False)
    for i in (0, 3, 4, 7, 10, 14, 17, 18):
        smooth_shoulders(parts[i], names, mode)
    rig = Skeleton(DEFAULT_SKELETON, c.gender)
    joints, hierarchy, fitted = fit(names, parents, worlds, parts, rig, stable_torso=True, scale=c.scale)
    work = OUT / "mangus_trials" / mode
    work.mkdir(parents=True, exist_ok=True)
    glb = work / (c.prefab + ".glb")
    target = work / (c.prefab + ".milo_xbox")
    export(glb, joints, hierarchy, fitted, parts, mats, mesh_tag=c.id, material_writer=surfaces)
    converter = REPO / "out/thirdparty/gltfmilo/release/MiloGLTFUtils.exe"
    ok, log = convert(str(converter), str(glb), str(target), str(work))
    if not ok:
        raise RuntimeError(log)
    from shutil import copy2
    copy2(CUSTOM / "gen" / (c.prefab + ".lengths"), work)
    subprocess.run([sys.executable, "-B", str(REPO / "tools/ghcheck/check.py"), c.id,
                    "--milo", str(target), "--out", str(work / "check"), "--quick", "--no-render",
                    "--write-poses", "0", "--lengths", "sidecar"], check=True)


if __name__ == "__main__":
    for mode in sys.argv[1:]:
        trial(mode)

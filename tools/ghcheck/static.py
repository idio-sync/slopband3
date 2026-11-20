"""Static checks on a converted character milo (no animation): geometry, normals, UVs,
weights, vertex colours, materials, and how far each joint is bound from where the game's
skeleton puts it (the joint misfit, measured in the parent joint's frame, which is what tears
a mesh at that joint in every pose).
"""
import os
import re
import struct
import json

import numpy as np

import character

FAR_WEIGHT_IN = 10.0     # an influence > 5% on a bone farther than this from the vertex


def build_dir(ch):
    root = character.DROPINS.get(ch.game)
    if not root:
        return None
    pak = re.sub(r"^prefab_gh[23]_", "", ch.prefab)
    d = os.path.join(root, "build", pak)
    return d if os.path.isdir(d) else None


def glb_attributes(path):
    with open(path, "rb") as f:
        data = f.read()
    ln = struct.unpack_from("<I", data, 12)[0]
    js = json.loads(data[20:20 + ln])
    out = {}
    for mesh in js.get("meshes", []):
        for p in mesh["primitives"]:
            out[mesh["name"]] = sorted(p["attributes"])
    return out


def joint_misfit(ch, rig):
    """Per bone: |offset from its parent joint in the bind - in the game's rest|, both in the
    parent's own frame (the parent = nearest RB3 ancestor the character binds)."""
    bw = ch.bind_worlds()
    gw = rig.worlds(rig.game_rest(ch.gender))
    out = {}
    for b, w in bw.items():
        p = rig.parent.get(b)
        while p is not None and p not in bw:
            p = rig.parent.get(p)
        if p is None or b not in gw:
            continue
        ob = (w[3, :3] - bw[p][3, :3]) @ np.linalg.inv(bw[p][:3, :3])
        og = (gw[b][3, :3] - gw[p][3, :3]) @ np.linalg.inv(gw[p][:3, :3])
        out[b] = {"parent": p, "misfit_in": round(float(np.linalg.norm(ob - og)), 3),
                  "bind_len": round(float(np.linalg.norm(ob)), 3), "game_len": round(float(np.linalg.norm(og)), 3)}
    return out


def check(ch, rig):
    meshes = []
    findings = []
    for m in ch.meshes:
        f = m.faces
        p = np.c_[m.pos, np.ones(len(m.pos))] @ m.world
        p = p[:, :3]
        cr = np.cross(p[f[:, 1]] - p[f[:, 0]], p[f[:, 2]] - p[f[:, 0]])
        area = 0.5 * np.linalg.norm(cr, axis=1)
        degen = int(((f[:, 0] == f[:, 1]) | (f[:, 1] == f[:, 2]) | (f[:, 0] == f[:, 2]) | (area < 1e-7)).sum())
        uv_nan = int(np.isnan(m.uv).any(1).sum())
        uv_far = int((np.abs(np.nan_to_num(m.uv)) > 8).any(1).sum())
        nlen = np.linalg.norm(m.normal, axis=1)
        short_n = int((nlen < 0.5).sum())
        # vertex normal vs the area-weighted normal of its faces
        acc = np.zeros_like(p)
        for k in range(3):
            np.add.at(acc, f[:, k], cr)
        gn = acc / np.maximum(np.linalg.norm(acc, axis=1, keepdims=True), 1e-12)
        nn = (m.normal @ m.world[:3, :3])
        nn = nn / np.maximum(np.linalg.norm(nn, axis=1, keepdims=True), 1e-12)
        used = np.zeros(len(p), bool)
        used[f.reshape(-1)] = True
        dots = np.einsum("vi,vi->v", nn, gn)
        flipped_n = int(((dots < 0) & used).sum())
        off_n = int(((dots < 0.5) & used).sum())
        wraw = m.raw["weights"][:, :3].sum(1)
        over = int((wraw > 1.0 + 1e-3).sum())
        # far weights
        far = 0
        far_bones = {}
        if m.bones:
            bpos = np.stack([np.linalg.inv(o)[3, :3] @ np.eye(3) for o in m.offsets])  # bone pos in mesh space
            bpos_w = (np.c_[bpos, np.ones(len(bpos))] @ m.world)[:, :3]
            ddom = np.linalg.norm(p - bpos_w[m.dominant()], axis=1)
            for k in range(4):
                w = m.weights[:, k]
                d = np.linalg.norm(p - bpos_w[m.slots[:, k]], axis=1)
                # far, and much farther than the bone the vertex mostly follows
                sel = (w > 0.05) & (d > FAR_WEIGHT_IN) & (d > 2.0 * ddom + 4.0)
                far += int(sel.sum())
                for s in np.unique(m.slots[sel, k]):
                    far_bones[m.bones[s]] = far_bones.get(m.bones[s], 0) + int((m.slots[sel, k] == s).sum())
        colors = np.unique(m.color) if m.color is not None else []
        mt = ch.mats.get(m.mat, {})
        row = {"mesh": m.name, "verts": len(p), "tris": len(f), "bones": len(m.bones), "mat": m.mat,
               "degenerate_tris": degen, "uv_nan": uv_nan, "uv_far": uv_far,
               "short_normals": short_n, "normals_against_faces": flipped_n, "normals_off_60deg": off_n,
               "weights_over_1": over, "bad_bone_slots": m.bad_slots, "far_weights": far,
               "far_weight_bones": far_bones, "vertex_colours": len(colors),
               "all_white": bool(len(colors) == 1 and int(colors[0]) == 0xFFFFFFFF),
               "mat_blend": mt.get("blend"), "mat_alpha_cut": mt.get("alpha_cut"),
               "mat_prelit": mt.get("prelit"), "mat_cull": mt.get("cull"),
               "has_diffuse": bool(mt.get("diffuse")), "has_normal_map": bool(mt.get("normal_map"))}
        meshes.append(row)
        nm = m.name
        if degen:
            findings.append(f"{nm}: {degen} degenerate triangles")
        if uv_nan or uv_far:
            findings.append(f"{nm}: UVs NaN {uv_nan}, |uv| > 8 {uv_far}")
        if short_n:
            findings.append(f"{nm}: {short_n} vertex normals shorter than 0.5")
        if flipped_n > 0.02 * used.sum():
            findings.append(f"{nm}: {flipped_n} of {int(used.sum())} vertex normals point against their faces")
        if over:
            findings.append(f"{nm}: {over} vertices with weights summing over 1 (clipped by the format)")
        if m.bad_slots:
            findings.append(f"{nm}: {m.bad_slots} influences index past the bone list")
        if far:
            fb = ", ".join(f"{b.replace('bone_', '').replace('.mesh', '')} {n}"
                           for b, n in sorted(far_bones.items(), key=lambda kv: -kv[1])[:5])
            findings.append(f"{nm}: {far} influences >5% on bones over {FAR_WEIGHT_IN:.0f} in away and over twice as far as the main bone ({fb})")
        if not mt.get("diffuse"):
            findings.append(f"{nm}: material {m.mat} has no diffuse texture")
        if mt.get("prelit"):
            findings.append(f"{nm}: material {m.mat} is pre-lit")
    # converter side: the glb and its report
    conv = {}
    bd = build_dir(ch)
    if bd:
        glb = os.path.join(bd, ch.prefab + ".glb")
        if os.path.exists(glb):
            attrs = glb_attributes(glb)
            conv["glb_vertex_colours"] = sorted(n for n, a in attrs.items() if "COLOR_0" in a)
            conv["glb_joints_1"] = sorted(n for n, a in attrs.items() if "JOINTS_1" in a)
        rep = os.path.join(bd, ch.prefab + ".report.txt")
        if os.path.exists(rep):
            with open(rep, encoding="utf-8", errors="replace") as fh:
                txt = fh.read()
            mm = re.search(r"influences per vertex before trimming: (.*)", txt)
            if mm:
                conv["influences_before_trim"] = mm.group(1).strip()
                cnt = {int(k): int(v) for k, v in re.findall(r"(\d+): (\d+)", mm.group(1))}
                dropped = sum(v for k, v in cnt.items() if k > 4)
                if dropped:
                    findings.append(f"converter: {dropped} vertices had more than 4 influences (trimmed to 4)")
            vc = re.findall(r".*vertex colou?r.*", txt, re.I)
            if vc:
                conv["report_vertex_colour_lines"] = vc[:6]
            folded = re.findall(r"remap (.*?) -> (bone_\S+) \(folded to ancestor\): (\d+) influences", txt)
            conv["folded_to_ancestor"] = [(a, b, int(n)) for a, b, n in folded]
            for a, b, n in folded:
                if b in ("bone_spine3.mesh", "bone_spine2.mesh", "bone_neck.mesh") and "hair" in a.lower():
                    findings.append(f"converter: {a} folded into {b} ({n} influences): hair "
                                    f"strands split between the head and the torso")
        log = os.path.join(bd, ch.prefab + ".convert.log")
        if os.path.exists(log):
            with open(log, encoding="utf-8", errors="replace") as fh:
                lg = fh.read()
            warns = [ln.strip() for ln in lg.splitlines() if "warn" in ln.lower()]
            conv["gltfmilo_warnings"] = warns[:20]
    mis = joint_misfit(ch, rig)
    worst = sorted(mis.items(), key=lambda kv: -kv[1]["misfit_in"])
    for b, v in worst[:6]:
        if v["misfit_in"] > 0.5:
            findings.append(f"joint {b.replace('bone_', '').replace('.mesh', '')} bound "
                            f"{v['misfit_in']:.2f} in off the game's ({ch.gender}) skeleton, "
                            f"relative to {v['parent'].replace('bone_', '').replace('.mesh', '')}")
    return {"findings": findings, "meshes": meshes, "converter": conv,
            "joint_misfit": {b: v for b, v in worst}}

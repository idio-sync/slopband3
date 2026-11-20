"""Software renderer for the check's close-ups: perspective camera, z-buffer, the diffuse
texture lit by a head light (Lambert on the skinned vertex normals, so bad normals show),
flagged triangles painted red.

closeups() renders, for a character's worst poses: the face, each hand, the shoulders and
the worst region, each as a pair (plain | flagged in red), into <dir>/<view>_<n>.png.
"""
import os

import numpy as np
from PIL import Image, ImageDraw

import metrics

BG = np.array([40, 44, 52], np.float64)
RED = np.array([235, 30, 30], np.float64)


def look_at(eye, target, up=(0, 0, 1)):
    f = target - eye
    f = f / np.linalg.norm(f)
    up = np.asarray(up, float)
    if abs(np.dot(f, up)) > 0.98:
        up = np.array([0, 1.0, 0]) if abs(f[1]) < 0.9 else np.array([1.0, 0, 0])
    r = np.cross(f, up)
    r /= np.linalg.norm(r)
    u = np.cross(r, f)
    return np.stack([r, u, f]), eye


def project(p, cam, size, fov=30.0):
    R, eye = cam
    q = (p - eye) @ R.T                 # x right, y up, z forward
    k = 0.5 * size / np.tan(np.radians(fov) / 2)
    z = q[:, 2]
    sx = size / 2 + k * q[:, 0] / np.maximum(z, 1e-6)
    sy = size / 2 - k * q[:, 1] / np.maximum(z, 1e-6)
    return np.c_[sx, sy], z


def render(items, cam, size=420, fov=30.0, light_dir=None, near=1.0, title=None):
    """items: [(positions, normals, uv, faces, texture or None, red mask per face or None,
    alpha cutoff or -1)]."""
    color = np.tile(BG, (size, size, 1))
    zbuf = np.full((size, size), np.inf)
    R, eye = cam
    L = -R[2] if light_dir is None else light_dir
    L = L / np.linalg.norm(L)
    for pos, nrm, uv, faces, tex, red, cutoff in items:
        s, z = project(pos, cam, size, fov)
        nn = nrm / np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
        shade_v = 0.25 + 0.75 * np.clip(nn @ L, 0, 1)
        keep = (z[faces] > near).all(1)
        fs = s[faces]
        inside = ((fs[:, :, 0].max(1) >= 0) & (fs[:, :, 0].min(1) < size) &
                  (fs[:, :, 1].max(1) >= 0) & (fs[:, :, 1].min(1) < size))
        th, tw = (tex.shape[:2] if tex is not None else (1, 1))
        for t in np.nonzero(keep & inside)[0]:
            a, b, c = faces[t]
            xs, ys = fs[t, :, 0], fs[t, :, 1]
            minx, maxx = int(max(np.floor(xs.min()), 0)), int(min(np.ceil(xs.max()), size - 1))
            miny, maxy = int(max(np.floor(ys.min()), 0)), int(min(np.ceil(ys.max()), size - 1))
            if minx > maxx or miny > maxy:
                continue
            den = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
            if abs(den) < 1e-9:
                continue
            gy, gx = np.mgrid[miny:maxy + 1, minx:maxx + 1] + 0.5
            l0 = ((ys[1] - ys[2]) * (gx - xs[2]) + (xs[2] - xs[1]) * (gy - ys[2])) / den
            l1 = ((ys[2] - ys[0]) * (gx - xs[2]) + (xs[0] - xs[2]) * (gy - ys[2])) / den
            l2 = 1 - l0 - l1
            ins = (l0 >= -1e-6) & (l1 >= -1e-6) & (l2 >= -1e-6)
            if not ins.any():
                continue
            # perspective-correct depth and attributes
            iz = l0 / z[a] + l1 / z[b] + l2 / z[c]
            zz = 1.0 / iz
            sub = zbuf[miny:maxy + 1, minx:maxx + 1]
            vis = ins & (zz < sub)
            if not vis.any():
                continue
            w0, w1, w2 = l0 / z[a] * zz, l1 / z[b] * zz, l2 / z[c] * zz
            if tex is not None:
                u = w0 * uv[a, 0] + w1 * uv[b, 0] + w2 * uv[c, 0]
                v = w0 * uv[a, 1] + w1 * uv[b, 1] + w2 * uv[c, 1]
                u = np.nan_to_num(u)
                v = np.nan_to_num(v)
                tx = (np.mod(u, 1.0) * tw).astype(int).clip(0, tw - 1)
                ty = (np.mod(v, 1.0) * th).astype(int).clip(0, th - 1)
                texel = tex[ty, tx].astype(np.float64)
                if cutoff >= 0:
                    vis &= texel[..., 3] >= cutoff * 255
                    if not vis.any():
                        continue
                base = texel[..., :3]
            else:
                base = np.full(gx.shape + (3,), 190.0)
            sh = w0 * shade_v[a] + w1 * shade_v[b] + w2 * shade_v[c]
            col = base * sh[..., None]
            if red is not None and red[t]:
                col = 0.35 * col + 0.65 * RED
            sub[vis] = zz[vis]
            color[miny:maxy + 1, minx:maxx + 1][vis] = col[vis]
    img = np.clip(color, 0, 255).astype(np.uint8)
    if title:
        im = Image.fromarray(img)
        ImageDraw.Draw(im).text((6, 4), title, fill=(255, 255, 255))
        img = np.asarray(im)
    return img


def pose_items(ch, worlds, flag_masks=None, focus=None):
    """focus: (centre, radius) keeps only triangles with a corner within radius (so nothing
    in front of a close-up hides it)."""
    items = []
    for mi, m in enumerate(ch.meshes):
        if not m.showing:
            continue
        p, n = m.skin(worlds)
        tex = ch.texture(m.mat)
        mt = ch.mats.get(m.mat) or {}
        cutoff = 0.5 if mt.get("alpha_cut") else -1
        red = None if flag_masks is None else flag_masks[mi]
        faces = m.faces
        if focus is not None:
            near = np.linalg.norm(p - focus[0], axis=1) < focus[1]
            sel = near[faces].any(1)
            faces = faces[sel]
            red = None if red is None else red[sel]
        items.append((p, n, m.uv, faces, tex, red, cutoff))
    return items


def forward_axis(rest_world, bone, world_dir=(0, 1, 0)):
    """The bone's local direction that points along world_dir at rest."""
    R = rest_world[bone][:3, :3]
    v = np.asarray(world_dir, float) @ np.linalg.inv(R)
    return v / np.linalg.norm(v)


def bone_cam(worlds, rest_worlds, bone, dist, target=None, side=(0, 1, 0), lift=0.0):
    """Camera looking at `target` (default the bone) from the bone's posed 'front'."""
    t = worlds[bone][3, :3] if target is None else target
    d = forward_axis(rest_worlds, bone, side) @ worlds[bone][:3, :3]
    d = d / np.linalg.norm(d)
    eye = t + d * dist + np.array([0, 0, lift])
    return look_at(eye, t)


def flag_masks_for(ch, rig, pose, rests=None):
    kind, cid, fr, body, face, eye = pose
    worlds = rig.pose(ch.gender, body=body, face=face, eye=eye)
    masks = []
    rests = rests or [metrics.MeshRest(m) for m in ch.meshes]
    for m, r in zip(ch.meshes, rests):
        S = m.skin_mats(worlds)
        p, _ = m.skin(worlds, S)
        masks.append(metrics.measure(r, p, S)["flags"] > 0)
    return worlds, masks


def pair(ch, worlds, masks, cam, label, size=380, focus=None):
    a = render(pose_items(ch, worlds, focus=focus), cam, size, title=label)
    b = render(pose_items(ch, worlds, masks, focus=focus), cam, size, title="flagged red")
    return np.concatenate([a, np.full((size, 4, 3), 255, np.uint8), b], 1)


VIEWS = {
    # name: (target bone, camera distance, side in the facing bone's rest frame (+Y = the
    # character's front), facing bone, focus radius)
    "face": ("bone_head.mesh", 17.0, (0.35, 1, 0.1), "bone_head.mesh", 7.5),
    "hand_L": ("bone_L-hand.mesh", 13.0, (-0.5, 1, 0.4), "bone_spine3.mesh", 6.0),
    "hand_R": ("bone_R-hand.mesh", 13.0, (0.5, 1, 0.4), "bone_spine3.mesh", 6.0),
    "shoulders": ("bone_spine3.mesh", 32.0, (0, 1, 0.25), "bone_spine3.mesh", 16.0),
    "shoulder_L": ("bone_L-upperArm.mesh", 16.0, (-0.6, 1, 0.5), "bone_spine3.mesh", 8.0),
    "shoulder_R": ("bone_R-upperArm.mesh", 16.0, (0.6, 1, 0.5), "bone_spine3.mesh", 8.0),
}
CLOSEUPS = ("face", "hand_L", "hand_R", "shoulders")


def view_cam(name, worlds, rest_worlds):
    """(camera, focus) of a named close-up."""
    bone, dist, side, facing, rad = VIEWS[name]
    t = worlds[bone][3, :3].copy()
    if name == "face" and "bone_L-eye.mesh" in worlds:
        t = 0.5 * (worlds["bone_L-eye.mesh"][3, :3] + worlds["bone_R-eye.mesh"][3, :3])
        t = t - np.array([0, 0, 1.0])
    if name == "hand_L" or name == "hand_R":
        # the palm's middle, a bit past the hand joint towards the fingers
        f = worlds[bone.replace("hand", "middlefinger01")][3, :3] if bone.replace("hand", "middlefinger01") in worlds else t
        t = 0.5 * (t + f)
    if name == "shoulders":
        t = t + np.array([0, 0, 3.0])
    return bone_cam(worlds, rest_worlds, facing, dist, target=t, side=side), (t, rad)


def closeups(ch, rig, pose_list, run, regions, worst, odir, n_poses=2):
    """The face, hands and shoulders in the worst poses, and each of the top regions in its
    own worst pose. Returns {name: png path}."""
    out = {}
    rests = run["rests"]
    rest_w = rig.worlds(rig.game_rest(ch.gender))
    shown = []
    for w in worst[:n_poses]:
        shown.append(w["index"])
    for pi in shown:
        pose = pose_list[pi]
        worlds, masks = flag_masks_for(ch, rig, pose, rests)
        rows = []
        for v in CLOSEUPS:
            cam, focus = view_cam(v, worlds, rest_w)
            rows.append(pair(ch, worlds, masks, cam, f"{v}: {pose[1]} f{pose[2]}", focus=focus))
        img = np.concatenate([np.concatenate(rows[:2], 1), np.concatenate(rows[2:], 1)], 0)
        path = os.path.join(odir, f"worstpose_{len(out)}.png")
        Image.fromarray(img).save(path)
        out[f"worstpose_{len(out)}"] = path
    picks = list(regions[:4])
    for cat in ("face", "hands", "shoulders"):     # the worst of each, if not among them
        r = next((g for g in regions if g.get("category") == cat), None)
        if r is not None and r not in picks:
            picks.append(r)
    for ri, reg in enumerate(picks):
        pose = pose_list[reg["worst_pose"]["index"]]
        worlds, masks = flag_masks_for(ch, rig, pose, rests)
        mi = next(i for i, m in enumerate(ch.meshes) if m.name == reg["mesh"])
        m, r = ch.meshes[mi], rests[mi]
        p, _ = m.skin(worlds)
        sel = masks[mi]
        cen = p[r.f[sel]].reshape(-1, 3).mean(0) if sel.any() else p.mean(0)
        ext = float(np.percentile(np.linalg.norm(p[r.f[sel]].reshape(-1, 3) - cen, axis=1), 90)) if sel.any() else 6
        dist = max(8.0, 3.2 * ext)
        rowsr = []
        for side in ((0, 1, 0.2), (1, 0.4, 0.2)):
            d = forward_axis(rest_w, "bone_spine3.mesh", side) @ worlds["bone_spine3.mesh"][:3, :3]
            cam = look_at(cen + d / np.linalg.norm(d) * dist, cen)
            rowsr.append(pair(ch, worlds, masks, cam,
                              f"region {ri}: {m.name.replace('gltf_', '')} {'/'.join(reg['bones'][:3])} {pose[1]} f{pose[2]}",
                              focus=(cen, max(6.0, 2.0 * ext))))
        rest_side = rest_view(ch, rig, rests, mi, cen_bind=np.array(reg["bind_centre"]), dist=dist,
                              rad=max(6.0, 2.0 * ext))
        img = np.concatenate([np.concatenate(rowsr, 1), rest_side], 0)
        name = f"region_{ri}_{reg.get('category', 'x')}"
        path = os.path.join(odir, name + ".png")
        Image.fromarray(img).save(path)
        out[name] = path
    return out


def rest_view(ch, rig, rests, mi, cen_bind, dist, size=380, rad=8.0):
    """The same region at the bind (as authored) and at the game's rest, front."""
    bw = ch.bind_worlds()
    full_bind = dict(rig.rest_world)
    full_bind.update(bw)
    panels = []
    for label, worlds in (("bind (as converted)", full_bind),
                          ("game rest (deform+Base)", rig.pose(ch.gender))):
        cam = look_at(cen_bind + np.array([0, 1.0, 0.2]) / np.linalg.norm([0, 1, 0.2]) * dist, cen_bind)
        focus = (cen_bind, rad)
        if label.startswith("game"):
            masks = []
            for m, r in zip(ch.meshes, rests):
                S = m.skin_mats(worlds)
                pp, _ = m.skin(worlds, S)
                masks.append(metrics.measure(r, pp, S)["flags"] > 0)
            panels.append(render(pose_items(ch, worlds, masks, focus=focus), cam, size,
                                 title=label + ", flagged red"))
        else:
            panels.append(render(pose_items(ch, worlds, focus=focus), cam, size, title=label))
    pad = np.full((size, 4, 3), 255, np.uint8)
    row = np.concatenate([panels[0], pad, panels[1]], 1)
    full_w = 2 * (2 * size + 4)
    out = np.full((size, full_w, 3), 255, np.uint8)
    out[:, :row.shape[1]] = row
    return out

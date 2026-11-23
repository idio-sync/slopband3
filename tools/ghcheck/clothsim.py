"""Offline CharHair simulation of a converted character's simulated strands (hair, GH2 cloth,
GH3 Grim Ripper's wings) over RB3's own body clips, played back to back at the console's 30
steps a second, each sized for 30 fps (a 30 fps venue on a 60 Hz console; band3 steps hair the
same with console_hair_physics, at any frame rate), on the character's own bone lengths: what
the in-game venue captures show, without a game.

usage: clothsim.py <prefab.milo_xbox> [--gender male] [--lengths <prefab.lengths>]
                   [--inst guitar,drum] [--sets fast_spazz,fast_banger,medium_rocker]
                   [--clips 2] [--every 4] [--out DIR] [--label NAME] [--rate 30] [--fps F]

Each step poses RB3's skeleton (rig.Rig.pose: the gender's deform rest, the character's
<prefab>.lengths beside the milo, the clip frame, CharIKScale's pelvis height) and runs every
CharHair of the milo once, as RB3's CharHair::SimulateInternal(f) does (read from the
public decompilation github.com/DarkRTA/rb3, no code copied): each strand's root pinned to
its parent bone at its bind local; per point, the last step's carried motion and gravity
(3.858 in x gravity x 60/f^2 a step), the length to the previous point, the rest target (straight
on from the previous segment; the first point along the root's RootMat in the parent's
frame), torsion carrying the twist, the push out of every CharCollide whose flags meet the
strand's hookup (sphere, or cigar along its X with radii r0..r1), then the bone's frame (Y to
the point) and the motion carried to the next step: (1 - (1 - stiffness)^((60/f)^2)) x (rest -
pos) + inertia x the step's move (inertia isn't scaled by f: the step count matters). f is
the step's fps, 30 by default (--fps; the rate's own when given only --rate). The collides are
the milo's own (hairphys's fitted RB3 shapes) on their bones. The first pose is settled for 60
steps without inertia, as CharHair::DoReset does.

Every --every steps the meshes are skinned with the simulated strand bones and measured
against the rigid placement of the same vertices (each strand bone carried by its parent at
its bind local, as ghcheck's static check and venue_cloth.py's `inside_rigid` do):
  inside / inside_rigid  strand-led vertices (>= 5% weight) gone into the body, by
                         venue_cloth.inside_count (behind the nearest body vertex's surface by
                         more than 0.3 in, within 2 in, and not so at the bind)
  swing                  the strand-led vertices' distance from the rigid place (p99, max)
  stretch                the worst edge of a face with a strand-led corner against its rest
                         length, over the mesh's median ratio, and faces past 3x
  jerk                   the strand points' largest step-to-step change of velocity (in a
                         step^2) beyond their root's: jitter shows as spikes
Writes <out>/<label>.json (per sample and summary) and <out>/<label>_worst.png (the frames with
the most inside and the most swing, front/side/back, strand-led faces orange, inside red).
"""
import argparse
import glob
import importlib.util
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(TOOLS, "gh2"))
sys.path.insert(0, os.path.join(TOOLS, "ghvenue"))
import character  # noqa: E402
import hairphys  # noqa: E402
import milo  # noqa: E402
import poses as poses_mod  # noqa: E402
import rig as rig_mod  # noqa: E402
import venue_cloth as vcl  # noqa: E402

STEPS_PER_S = 30.0      # the console's: a 30 fps venue on a 60 Hz console polls hair 30 times a second
GRAVITY = 3.858268      # in / step at 60 fps per unit of gravity (SimulateInternal: x 60 / f^2)
AHEAD = 3.0             # in in front of spine3: a back piece (wings, a cape) come round to the front


def load_lengths(path):
    spec = importlib.util.spec_from_file_location("gh2_lengths", os.path.join(TOOLS, "gh2", "lengths.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m.read(path)


def unit(v):
    n = np.linalg.norm(v)
    return v / n if n > 1e-9 else v


class Strands:
    """The milo's CharHairs, simulated."""

    def __init__(self, path, extras, fps=STEPS_PER_S):
        self.fps = fps
        d = milo.MiloDir(path)
        self.hairs = [hairphys.read_hair(milo.Reader(d.data[n], d.e)) for n in d.names("CharHair")]
        self.names = d.names("CharHair")
        self.collides = list(hairphys.rb3_collides(path).values())
        self.extras = extras
        self.state = None

    def root_world(self, s, worlds):
        local, parent = self.extras[s["root"]]
        return local @ worlds[parent], parent

    def collide_worlds(self, worlds):
        out = []
        for c in self.collides:
            if c["parent"] in worlds:
                out.append((c, np.asarray(c["local"], float).reshape(4, 4) @ worlds[c["parent"]]))
        return out

    def reset(self, worlds, steps=60):
        self.state = []
        for h in self.hairs:
            hs = []
            for s in h["strands"]:
                rw, parent = self.root_world(s, worlds)
                inv_bind_parent = None
                pts = []
                for p in s["points"]:
                    # the reset position (in the root parent's frame) carried by the parent now
                    q = np.r_[np.asarray(p["reset"], float), 1.0] @ worlds[parent]
                    pts.append({"pos": q[:3].copy(), "force": np.zeros(3), "lastZ": None})
                hs.append(pts)
            self.state.append(hs)
        for _ in range(steps):
            self.step(worlds, inertia_off=True)

    def step(self, worlds, inertia_off=False):
        """One SimulateInternal(f) at self.fps; returns {bone: world} of every strand bone."""
        cws = self.collide_worlds(worlds)
        bones = {}
        g = np.zeros(3)
        for h, hs in zip(self.hairs, self.state):
            sixty = 60.0 / self.fps
            # the spring's share a step: 1 - (1 - stiffness)^((60/f)^2), stiffness itself at 60
            stiff = 1.0 - (1.0 - h["stiffness"]) ** (sixty * sixty)
            inertia = 0.0 if inertia_off else h["inertia"]
            g = np.array([0.0, 0.0, -GRAVITY * h["gravity"] * sixty / self.fps])
            for s, pts in zip(h["strands"], hs):
                rw, parent = self.root_world(s, worlds)
                rm = np.asarray(s["root_mat"], float).reshape(3, 3) @ worlds[parent][:3, :3]
                frame = np.array([unit(rm[0]), unit(rm[1]), unit(rm[2])])
                at = rw[3, :3].copy()
                hooked = [(c, cw) for c, cw in cws if c["flags"] & s["hookup"]]
                for p, sp in zip(pts, s["points"]):
                    before = p["pos"].copy()
                    pos = p["pos"] + p["force"] + g
                    pos = at + unit(pos - at) * sp["length"]
                    rest = at + frame[1] * sp["length"]
                    z_ref = frame[2] if p["lastZ"] is None else unit(p["lastZ"] + (frame[2] - p["lastZ"]) * h["torsion"])
                    r = max(sp["radius"], sp["outer"])
                    for c, cw in hooked:
                        cen = cw[3, :3]
                        if c["shape"] in (3, 4):
                            ax = unit(cw[0, :3])
                            t = float(np.clip((pos - cen) @ ax, c["l0"], c["l1"]))
                            rad = c["r0"] + (c["r1"] - c["r0"]) * (t - c["l0"]) / max(c["l1"] - c["l0"], 1e-6)
                            near = cen + t * ax
                        else:
                            rad, near = c["r0"], cen
                        v = pos - near
                        dist = np.linalg.norm(v)
                        if dist < rad + r and dist > 1e-6:
                            pos = near + v / dist * (rad + r)
                    y = unit(pos - at)
                    x = unit(np.cross(y, z_ref))
                    z = np.cross(x, y)
                    m = np.eye(4)
                    m[0, :3], m[1, :3], m[2, :3], m[3, :3] = x, y, z, at
                    bones[sp["bone"]] = m
                    p["lastZ"] = z
                    p["force"] = (rest - pos) * stiff + inertia * (pos - before)
                    p["pos"] = pos
                    frame = np.array([x, y, z])
                    at = pos.copy()
        return bones

    def points(self):
        return [p["pos"].copy() for hs in self.state for pts in hs for p in pts]

    def roots(self, worlds):
        out = []
        for h in self.hairs:
            for s in h["strands"]:
                rw, _ = self.root_world(s, worlds)
                out += [rw[3, :3].copy()] * len(s["points"])
        return out


def sequence(gender, insts, sets, nclips, rate=STEPS_PER_S):
    """[(label, clip, frame)] at `rate` steps a second: each set's first clips back to back."""
    out = []
    for inst in insts:
        for st in sets:
            f = os.path.join(poses_mod.ANIM, inst, "body", gender, "gen", st + ".milo_xbox")
            if not os.path.isfile(f):
                continue
            cs = poses_mod.ClipCache().get(f)
            for nm in sorted(cs)[:nclips]:
                c = cs[nm]
                fps = float(c.d.get("fps", 30.0)) or 30.0
                nf = c.nframes
                for k in range(int(nf / fps * rate)):
                    out.append((f"{inst}/{st}/{nm}", c, k * fps / rate))
    return out


def measure(ch, worlds, sim_bones, strand_names, rest_cache):
    """Skin with the simulated strand bones and with the rigid placement; the metrics."""
    rigid_w = dict(worlds)
    sim_w = dict(worlds)
    sim_w.update(sim_bones)
    cloth, cloth_rigid, cloth_rest, body = [], [], [], []
    stretch, over3, faces_out = 0.0, 0, []
    if "fwd_local" not in rest_cache:
        # the character faces +Y at the bind: that direction in spine3's bind frame
        rest_cache["fwd_local"] = np.array([0.0, 1.0, 0.0]) @ np.linalg.inv(
            ch.bind_worlds()["bone_spine3.mesh"][:3, :3])
    for mi, m in enumerate(ch.meshes):
        if not len(m.pos) or not m.bones:
            continue
        ps, _ = m.skin(sim_w)
        pr, _ = m.skin(rigid_w)
        if mi not in rest_cache:
            k = [i for i, b in enumerate(m.bones) if b in strand_names]
            wc = np.zeros(len(m.pos))
            for i in k:
                wc += np.where(m.slots == i, m.weights, 0.0).sum(1)
            is_cloth = wc >= 0.05
            f = np.asarray(m.faces, int)
            rest = np.asarray(m.pos, float)
            garment = vcl.garment(f, len(rest), is_cloth, rest) if is_cloth.any() else np.zeros(len(rest), bool)
            r0 = [np.linalg.norm(rest[f[:, a]] - rest[f[:, b]], axis=1) for a, b in ((0, 1), (1, 2), (2, 0))]
            rest_cache[mi] = (is_cloth, garment, f, rest, vcl.normals(rest, f), r0)
        is_cloth, garment, f, rest, rn, r0 = rest_cache[mi]
        vn = vcl.normals(ps, f)
        if is_cloth.any():
            cloth.append(ps[is_cloth])
            cloth_rigid.append(pr[is_cloth])
            cloth_rest.append(rest[is_cloth])
            on = is_cloth[f].any(1)
            ratios = np.stack([np.linalg.norm(ps[f[:, a]] - ps[f[:, b]], axis=1) / np.maximum(r, 1e-6)
                               for (a, b), r in zip(((0, 1), (1, 2), (2, 0)), r0)], 1)
            med = float(np.median(ratios)) or 1.0
            worst = ratios.max(1) / med
            if on.any():
                stretch = max(stretch, float(worst[on].max()))
                over3 += int((worst[on] > 3.0).sum())
        b = ~garment
        body.append((ps[b], vn[b], rest[b], rn[b], pr[b], vcl.normals(pr, f)[b]))
        faces_out.append((mi, ps, pr, f, is_cloth))
    if not cloth:
        return None
    C, CR, Q = np.concatenate(cloth), np.concatenate(cloth_rigid), np.concatenate(cloth_rest)
    bw = np.concatenate([x[0] for x in body])
    bn = np.concatenate([x[1] for x in body])
    br = np.concatenate([x[2] for x in body])
    brn = np.concatenate([x[3] for x in body])
    bwr = np.concatenate([x[4] for x in body])
    bnr = np.concatenate([x[5] for x in body])
    ins = vcl.inside_count(C, Q, (bw, bn, br, brn))
    ins_r = vcl.inside_count(CR, Q, (bwr, bnr, br, brn))
    sw = np.linalg.norm(C - CR, axis=1)
    # what comes round to the front: strand-led vertices more than AHEAD in in front of spine3
    # (its bind forward carried by its pose), against the rigid placement
    s3 = worlds["bone_spine3.mesh"]
    fwd = unit(rest_cache["fwd_local"] @ s3[:3, :3])
    ahead = int(((C - s3[3, :3]) @ fwd > AHEAD).sum())
    ahead_r = int(((CR - s3[3, :3]) @ fwd > AHEAD).sum())
    return {"inside": int(ins.sum()), "inside_rigid": int(ins_r.sum()), "ahead": ahead, "ahead_rigid": ahead_r,
            "swing_p99": float(np.percentile(sw, 99)),
            "swing_max": float(sw.max()), "stretch": stretch, "over3": over3}, (faces_out, ins)


def picture(frames, path, size=300):
    """Rows of (title, faces_out, inside): front, side, back flat views."""
    from PIL import Image, ImageDraw
    views = [("front", lambda p: (-p[0], -p[2]), lambda p: p[1]),
             ("side", lambda p: (-p[1], -p[2]), lambda p: p[0]),
             ("back", lambda p: (p[0], -p[2]), lambda p: -p[1])]
    img = Image.new("RGB", (size * 3, size * len(frames)), (235, 235, 235))
    d = ImageDraw.Draw(img)
    for row, (title, faces_out, ins) in enumerate(frames):
        tris = []
        per_mesh = np.split(ins, np.cumsum([int(c.sum()) for _, _, _, _, c in faces_out])[:-1])
        for (mi, ps, pr, f, is_cloth), mine in zip(faces_out, per_mesh):
            bad = np.zeros(len(ps), bool)
            if is_cloth.any():
                bad[np.nonzero(is_cloth)[0][mine]] = True
            col = np.where(bad[f].any(1), 2, np.where(is_cloth[f].any(1), 1, 0))
            for t, c in zip(f, col):
                tris.append((ps[t], c))
        allp = np.concatenate([t[0] for t in tris])
        lo, hi = allp.min(0), allp.max(0)
        cen = (lo + hi) / 2
        scale = size * 0.9 / max(float((hi - lo).max()), 1.0)
        for v, (vname, proj, depth) in enumerate(views):
            order = sorted(range(len(tris)), key=lambda i: -float(np.mean([depth(p) for p in tris[i][0]])))
            ox, oy = v * size + size / 2, row * size + size / 2
            for i in order:
                pts, c = tris[i]
                poly = [(ox + proj(p - cen)[0] * scale, oy + proj(p - cen)[1] * scale) for p in pts]
                d.polygon(poly, fill=[(150, 150, 150), (230, 140, 40), (220, 20, 20)][c])
        d.text((4, row * size + 4), title, fill=(0, 0, 0))
    img.save(path)
    return path


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("milo")
    ap.add_argument("--gender", default="male")
    ap.add_argument("--lengths", help="default: <milo without .milo_xbox>.lengths if it exists")
    ap.add_argument("--inst", default="guitar,drum")
    ap.add_argument("--sets", default="fast_spazz,fast_banger,medium_rocker")
    ap.add_argument("--clips", type=int, default=2)
    ap.add_argument("--every", type=int, default=4)
    ap.add_argument("--out", default=".")
    ap.add_argument("--label", default="clothsim")
    ap.add_argument("--rate", type=float, default=STEPS_PER_S,
                    help="simulation steps per second of clip time (default 30, the console's for a 30 fps "
                         "venue, which band3 keeps at any frame rate with console_hair_physics). 60 is a "
                         "console with Deluxe's Venue FPS 60; console_hair_physics off steps once per venue "
                         "poll (up to 210 a second at 240 Hz) with the poll rate as f")
    ap.add_argument("--fps", type=float,
                    help="each step's size, as CharHair::GetFPS gives it (default: --rate)")
    ap.add_argument("--set", action="append", default=[],
                    help="override a CharHair's physics for a trial: <hair name>.<key>=<value>, e.g. "
                         "wings.hair.stiffness=0.3 (key also hookup=0x.. for every strand of it)")
    a = ap.parse_args()
    ch = character.Character(a.milo)
    extras = ch.meshes[0].extras
    lp = a.lengths or a.milo[:-len(".milo_xbox")] + ".lengths"
    lengths = load_lengths(lp) if os.path.isfile(lp) else {}
    rig = rig_mod.Rig()
    sim = Strands(a.milo, extras, a.fps or a.rate)
    for s in a.set:
        key, val = s.split("=", 1)
        hname, prop = key.rsplit(".", 1)
        h = sim.hairs[sim.names.index(hname)]
        if prop == "hookup":
            for st in h["strands"]:
                st["hookup"] = int(val, 0)
        elif prop == "radius":
            for st in h["strands"]:
                for p in st["points"]:
                    p["radius"] = float(val)
        else:
            h[prop] = float(val)
    strand_names = {sp["bone"] for h in sim.hairs for s in h["strands"] for sp in s["points"]}
    out, rest_cache, worst_in, worst_sw = [], {}, None, None
    for inst in a.inst.split(","):
        seq = sequence(a.gender, [inst], a.sets.split(","), a.clips, a.rate)
        if not seq:
            continue
        prev, prev2, root_prev, root_prev2 = None, None, None, None
        jerk_max = 0.0
        for k, (label, clip, fr) in enumerate(seq):
            worlds = rig.pose(a.gender, body=clip.channel_values(fr), lengths=lengths, ikscale=True)
            if k == 0:
                sim.reset(worlds)
            bones = sim.step(worlds)
            pts, roots = np.array(sim.points()), np.array(sim.roots(worlds))
            if prev2 is not None:
                acc = (pts - 2 * prev + prev2) - (roots - 2 * root_prev + root_prev2)
                jerk_max = max(jerk_max, float(np.linalg.norm(acc, axis=1).max()))
            prev2, prev, root_prev2, root_prev = prev, pts, root_prev, roots
            if k % a.every:
                continue
            r = measure(ch, worlds, bones, strand_names, rest_cache)
            if r is None:
                continue
            m, frame = r
            m.update({"inst": inst, "clip": label, "frame": round(fr, 2), "step": k})
            out.append(m)
            if worst_in is None or m["inside"] - m["inside_rigid"] > worst_in[0]:
                worst_in = (m["inside"] - m["inside_rigid"], f"{inst} most inside: {m['inside']} (rigid "
                                                             f"{m['inside_rigid']}) {label} f{fr:.0f}", frame)
            if worst_sw is None or m["swing_max"] > worst_sw[0]:
                worst_sw = (m["swing_max"], f"{inst} most swing: {m['swing_max']:.1f} in {label} f{fr:.0f}", frame)
        print(f"{inst}: {len(seq)} steps, jerk max {jerk_max:.3f} in/step^2", flush=True)
        out.append({"inst": inst, "jerk_max": jerk_max})
    samples = [m for m in out if "inside" in m]
    summ = {}
    for inst in a.inst.split(","):
        s = [m for m in samples if m["inst"] == inst]
        if not s:
            continue
        summ[inst] = {"samples": len(s), "inside_mean": float(np.mean([m["inside"] for m in s])),
                      "inside_rigid_mean": float(np.mean([m["inside_rigid"] for m in s])),
                      "inside_max": max(m["inside"] for m in s), "inside_rigid_max": max(m["inside_rigid"] for m in s),
                      "worse_than_rigid": sum(1 for m in s if m["inside"] > m["inside_rigid"]),
                      "ahead_mean": float(np.mean([m["ahead"] for m in s])),
                      "ahead_rigid_mean": float(np.mean([m["ahead_rigid"] for m in s])),
                      "ahead_max": max(m["ahead"] for m in s), "ahead_rigid_max": max(m["ahead_rigid"] for m in s),
                      "swing_p99_mean": float(np.mean([m["swing_p99"] for m in s])),
                      "swing_max": max(m["swing_max"] for m in s), "stretch_max": max(m["stretch"] for m in s),
                      "over3_max": max(m["over3"] for m in s),
                      "jerk_max": next(m["jerk_max"] for m in out if m.get("inst") == inst and "jerk_max" in m)}
        print(inst, json.dumps({k: (round(v, 2) if isinstance(v, float) else v) for k, v in summ[inst].items()}))
    os.makedirs(a.out, exist_ok=True)
    with open(os.path.join(a.out, a.label + ".json"), "w", encoding="utf-8") as f:
        json.dump({"milo": a.milo, "summary": summ, "samples": out}, f, indent=1)
    rows = [(w[1], *w[2]) for w in (worst_in, worst_sw) if w]
    if rows:
        print(picture(rows, os.path.join(a.out, a.label + "_worst.png")))


if __name__ == "__main__":
    main()

"""Coat tails, kilts and skirts against the legs: a converted character played over RB3's guitar,
seated drum and walking/kicking clips at the console's 30 steps a second, its CharHairs (if any)
simulated as clothsim.py does, and the leg region's mesh measured the way the in-game check
(char_inspect.h, ghvenue/venue_closeups.py) does it: edges stretched past 3x their rest length.

usage: legcloth.py <label>=<prefab.milo_xbox> [...] --panel m09,m10 [--gender male]
                   [--programs guitar,drum,walk] [--every 3] [--out DIR] [--png]

Per milo (its <prefab>.lengths beside it, as band3 poses it):
  leg region     vertices with at least 25% of their weight on the pelvis, spine1, thighs, knees,
                 butts or cloth strands (bone_hair_cloth_*), at the bind between 24 in below the
                 pelvis joint (the hems under the knees, not the boots) and 8 in above it
  over3 / over2  leg-region edges past 3x / 2x their rest length (summed over the samples; the
                 per-sample mean and max too)
  stretch        the worst leg-region edge ratio (max over samples, and its p99 over samples)
  inside         --panel meshes' leg-region vertices gone into the other meshes' leg region
                 (venue_cloth.inside_count: behind the nearest body vertex's surface by > 0.3 in,
                 within 2 in, and not so at the bind), mean and max per sample
  jerk           strand points' largest step-to-step change of velocity beyond their root's
                 (in/step^2), when the milo simulates
Programs: guitar (body fast_spazz, medium_rocker; dircut kneel_rocker), drum (seated: body
fast_banger, medium_rocker; dircut cam_sit_raisefist_b; RB3's pelvis height, no CharIKScale, as
band3 keeps it on drums), walk (guitar dircut walk_around, intro_walk01, cam_rhythm_walk_fwd_01,
cam_rhythm_kick, trio_fwd_kick). Writes <out>/legcloth.json and, with --png, each label's worst
sample per program from the front and the side (<out>/<label>_<program>.png, edges past 3x red).
"""
import argparse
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
import clothsim  # noqa: E402
import poses as poses_mod  # noqa: E402
import rig as rig_mod  # noqa: E402
import venue_cloth as vcl  # noqa: E402

LEG = {"bone_pelvis.mesh", "bone_spine1.mesh", "bone_L-thigh.mesh", "bone_R-thigh.mesh",
       "bone_L-knee.mesh", "bone_R-knee.mesh", "bone_L-butt.mesh", "bone_R-butt.mesh"}
CLOTH = "bone_hair_cloth_"
ABOVE_PELVIS = 8.0
PANEL_GREY = np.array([[[150, 175, 215, 255]]], np.uint8)     # the --panel meshes in the pictures
BELOW_PELVIS = 24.0    # down to ~6 in under the knee joint: the hems, not the boots
PROGRAMS = {
    "guitar": [("guitar", "body", "fast_spazz", 2), ("guitar", "body", "medium_rocker", 2),
               ("guitar", "dircut", "kneel_rocker", 1)],
    "drum": [("drum", "body", "fast_banger", 2), ("drum", "body", "medium_rocker", 2),
             ("drum", "dircut", "cam_sit_raisefist_b", 1)],
    "walk": [("guitar", "dircut", "walk_around", 1), ("guitar", "dircut", "intro_walk01", 1),
             ("guitar", "dircut", "cam_rhythm_walk_fwd_01", 1), ("guitar", "dircut", "cam_rhythm_kick", 1),
             ("guitar", "dircut", "trio_fwd_kick", 1)],
}


def sequence(gender, program, rate=clothsim.STEPS_PER_S):
    out = []
    cache = poses_mod.ClipCache()
    for inst, kind, st, n in PROGRAMS[program]:
        f = os.path.join(poses_mod.ANIM, inst, kind, gender, "gen", st + ".milo_xbox")
        if not os.path.isfile(f):
            continue
        cs = cache.get(f)
        for nm in sorted(cs)[:n]:
            c = cs[nm]
            fps = float(c.d.get("fps", 30.0)) or 30.0
            for k in range(int(c.nframes / fps * rate)):
                out.append((f"{inst}/{st}/{nm}", c, k * fps / rate))
    return out


class Region:
    """The leg region of each mesh: vertices, unique edges and their rest lengths."""

    def __init__(self, ch, panel):
        bw = ch.bind_worlds()
        self.pelvis_z = float(bw["bone_pelvis.mesh"][3, 2])
        self.fwd_local = np.array([0.0, 1.0, 0.0]) @ np.linalg.inv(bw["bone_pelvis.mesh"][:3, :3])
        self.items = []
        for mi, m in enumerate(ch.meshes):
            if not len(m.pos) or not m.bones:
                continue
            leg_slots = [k for k, b in enumerate(m.bones) if b in LEG or b.startswith(CLOTH)]
            w = np.zeros(len(m.pos))
            for k in leg_slots:
                w += np.where(m.slots == k, m.weights, 0.0).sum(1)
            rest, _ = m.skin(bw)
            vin = ((w >= 0.25) & (rest[:, 2] < self.pelvis_z + ABOVE_PELVIS)
                   & (rest[:, 2] > self.pelvis_z - BELOW_PELVIS))
            if not vin.any():
                continue
            f = np.asarray(m.faces, int)
            fin = vin[f].any(1)
            e = np.concatenate([f[fin][:, [0, 1]], f[fin][:, [1, 2]], f[fin][:, [2, 0]]])
            e = np.unique(np.sort(e, 1), axis=0)
            r0 = np.linalg.norm(rest[e[:, 0]] - rest[e[:, 1]], axis=1)
            ok = r0 > 1e-4
            is_panel = any(m.name.endswith(f"_{p}.mesh") or f"_{p}_" in m.name for p in panel)
            self.items.append({"mi": mi, "vin": vin, "edges": e[ok], "r0": r0[ok], "faces": f, "fin": fin,
                               "rest": rest, "panel": is_panel, "rn": vcl.normals(rest, f)})

    def measure(self, ch, worlds):
        ratios, cloth, cloth_rest, body = [], [], [], []
        posed = {}
        for it in self.items:
            m = ch.meshes[it["mi"]]
            p, _ = m.skin(worlds)
            posed[it["mi"]] = p
            e = it["edges"]
            ratios.append(np.linalg.norm(p[e[:, 0]] - p[e[:, 1]], axis=1) / it["r0"])
            vn = vcl.normals(p, it["faces"])
            if it["panel"]:
                cloth.append(p[it["vin"]])
                cloth_rest.append(it["rest"][it["vin"]])
            else:
                body.append((p[it["vin"]], vn[it["vin"]], it["rest"][it["vin"]], it["rn"][it["vin"]]))
        r = np.concatenate(ratios)
        rp = np.concatenate([x for x, it in zip(ratios, self.items) if it["panel"]] or [np.zeros(1)])
        out = {"over3": int((r > 3).sum()), "over2": int((r > 2).sum()), "stretch": float(r.max()),
               "over3_panel": int((rp > 3).sum()), "stretch_panel": float(rp.max())}
        if cloth and body:
            C, Q = np.concatenate(cloth), np.concatenate(cloth_rest)
            B = tuple(np.concatenate([b[k] for b in body]) for k in range(4))
            ins = vcl.inside_count(C, Q, B)
            out["inside"] = int(ins.sum())
            # per panel item: which of its vertices went in (for the pictures' --mark inside)
            self.inside = {}
            k = 0
            for it in self.items:
                if it["panel"]:
                    mask = np.zeros(len(it["vin"]), bool)
                    n = int(it["vin"].sum())
                    mask[np.nonzero(it["vin"])[0]] = ins[k:k + n]
                    self.inside[it["mi"]] = mask
                    k += n
        return out, posed, ratios


def ghcheck_render():
    """tools/ghcheck/render.py (tools/gh2 has a render.py too, earlier on the path)."""
    import importlib.util
    spec = importlib.util.spec_from_file_location("ghcheck_render", os.path.join(HERE, "render.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def picture(ch, region, posed, ratios, worlds, path, title, inside=None):
    """Front, three-quarter and back views of the leg region: faces with an edge past 3x red, or
    with `inside` ({mesh index: vertex mask}) the panel faces gone into the body."""
    rnd = ghcheck_render()
    from PIL import Image, ImageDraw
    pel = worlds["bone_pelvis.mesh"]
    pts = np.concatenate([posed[it["mi"]][it["vin"]] for it in region.items])
    lo, hi = np.percentile(pts, 2, axis=0), np.percentile(pts, 98, axis=0)
    t = (lo + hi) / 2
    rad = max(float(np.linalg.norm(hi - lo)) * 0.55, 10.0)
    # the character's front: the bind's +Y in the pelvis' bind frame, carried by its pose
    fwd = region.fwd_local @ pel[:3, :3]
    fwd[2] = 0
    fwd /= max(np.linalg.norm(fwd), 1e-9)
    side = np.cross([0, 0, 1.0], fwd)
    imgs = []
    dist = rad / np.tan(np.radians(20))
    for d in (fwd, fwd * 0.5 + side * 0.87, -fwd):
        cam = rnd.look_at(t + d * dist + np.array([0, 0, dist * 0.15]), t)
        items = []
        for it, rr in zip(region.items, ratios):
            m = ch.meshes[it["mi"]]
            p = posed[it["mi"]]
            _, n = m.skin(worlds)
            bad = np.zeros(len(p), bool)
            e = it["edges"][rr > 3]
            bad[e.ravel()] = True
            red = bad[it["faces"]].sum(1) >= 2
            if inside is not None:
                red = inside.get(it["mi"], np.zeros(len(p), bool))[it["faces"]].any(1)
            # flat grey (the coats are black: a texture hides the folds), the panel meshes lighter
            tex = PANEL_GREY if it["panel"] else None
            items.append((p, n, m.uv, it["faces"], tex, red, -1))
        imgs.append(rnd.render(items, cam, 360, fov=40))
    im = Image.fromarray(np.concatenate(imgs, 1))
    ImageDraw.Draw(im).text((6, 4), title, fill=(255, 255, 0))
    im.save(path)


def run(label, path, a, rig):
    ch = character.Character(path)
    gender = a.gender or ch.gender
    lp = path[:-len(".milo_xbox")] + ".lengths"
    lengths = clothsim.load_lengths(lp) if os.path.isfile(lp) else {}
    region = Region(ch, a.panel.split(","))
    has_hair = bool(ch.dir.names("CharHair"))
    res = {"milo": path, "programs": {}}
    for prog in a.programs.split(","):
        seq = sequence(gender, prog)
        sim = clothsim.Strands(path, ch.meshes[0].extras) if has_hair else None
        # jerk over the cloth strands' points only (the hair's is clothsim's business)
        cloth_pt = (np.array([sp["bone"].startswith(CLOTH) for h in sim.hairs for s in h["strands"]
                              for sp in s["points"]], bool) if sim is not None else None)
        if cloth_pt is not None and not cloth_pt.any():
            cloth_pt = None
        samples, worst = [], None
        prev = prev2 = rp = rp2 = None
        jerk = 0.0
        for k, (clip, c, fr) in enumerate(seq):
            worlds = rig.pose(gender, body=c.channel_values(fr), lengths=lengths, ikscale=prog != "drum")
            if sim is not None:
                if k == 0:
                    sim.reset(worlds)
                bones = sim.step(worlds)
                pts, roots = np.array(sim.points()), np.array(sim.roots(worlds))
                if prev2 is not None and cloth_pt is not None:
                    acc = (pts - 2 * prev + prev2) - (roots - 2 * rp + rp2)
                    jerk = max(jerk, float(np.linalg.norm(acc[cloth_pt], axis=1).max()))
                prev2, prev, rp2, rp = prev, pts, rp, roots
                worlds = dict(worlds, **bones)
            if k % a.every:
                continue
            m, posed, ratios = region.measure(ch, worlds)
            m.update({"clip": clip, "frame": round(fr, 1)})
            samples.append(m)
            key = (m.get("inside", 0), m["over3"]) if a.mark == "inside" else (m["over3"], m["stretch"])
            if worst is None or key > worst[4]:
                worst = (m, posed, ratios, worlds, key, dict(getattr(region, "inside", {})))
        s = {"samples": len(samples),
             "over3_sum": sum(x["over3"] for x in samples), "over3_mean": float(np.mean([x["over3"] for x in samples])),
             "over3_max": max(x["over3"] for x in samples),
             "over2_mean": float(np.mean([x["over2"] for x in samples])),
             "panel_over3_mean": float(np.mean([x["over3_panel"] for x in samples])),
             "panel_over3_max": max(x["over3_panel"] for x in samples),
             "panel_stretch_max": max(x["stretch_panel"] for x in samples),
             "stretch_max": max(x["stretch"] for x in samples),
             "stretch_p99": float(np.percentile([x["stretch"] for x in samples], 99)),
             "frames_over3": sum(1 for x in samples if x["over3"]),
             "worst": {k: worst[0][k] for k in ("clip", "frame", "over3", "stretch")}}
        if "inside" in samples[0]:
            s["inside_mean"] = float(np.mean([x["inside"] for x in samples]))
            s["inside_max"] = max(x["inside"] for x in samples)
        if cloth_pt is not None:
            s["cloth_jerk_max"] = jerk
        res["programs"][prog] = s
        print(f"{label:14s} {prog:6s} " + " ".join(f"{k} {v:.2f}" if isinstance(v, float) else f"{k} {v}"
                                                for k, v in s.items() if k != "worst")
              + f"  worst {s['worst']['clip']} f{s['worst']['frame']}", flush=True)
        if a.png:
            w = worst
            suffix = "" if a.mark == "stretch" else "_inside"
            picture(ch, region, w[1], w[2], w[3], os.path.join(a.out, f"{label}_{prog}{suffix}.png"),
                    f"{label} {prog}: {w[0]['clip']} f{w[0]['frame']}  >3x {w[0]['over3']}  max {w[0]['stretch']:.1f}x"
                    f"  inside {w[0].get('inside', 0)}" + ("  (red: panel faces inside the body)" if suffix else ""),
                    w[5] if a.mark == "inside" else None)
    return res


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("milos", nargs="+", help="label=path")
    ap.add_argument("--panel", default="", help="mesh suffixes (m09,m10) of the coat/kilt meshes")
    ap.add_argument("--gender")
    ap.add_argument("--programs", default="guitar,drum,walk")
    ap.add_argument("--every", type=int, default=3)
    ap.add_argument("--out", default=".")
    ap.add_argument("--png", action="store_true")
    ap.add_argument("--mark", choices=("stretch", "inside"), default="stretch",
                    help="the pictures' worst sample and red faces: edges past 3x, or panel vertices inside the body")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    rig = rig_mod.Rig()
    jp = os.path.join(a.out, "legcloth.json")
    allres = json.load(open(jp, encoding="utf-8")) if os.path.isfile(jp) else {}
    for spec in a.milos:
        label, path = spec.split("=", 1)
        allres[label] = run(label, path, a, rig)
        with open(jp, "w", encoding="utf-8") as f:
            json.dump(allres, f, indent=1)


if __name__ == "__main__":
    main()

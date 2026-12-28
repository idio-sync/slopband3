"""Offline trial of "own bone lengths": RB3's clips played on each converted character with the
character's own joint offsets (tools/gh2/lengths.py, the full or the partial set) in place of
the deform rest's local translations, against RB3's lengths. Where the hands and feet land.

usage: python -I tools/ghcheck/ownlen.py measure [prefab ...] [--out DIR] [--jobs N]
       python -I tools/ghcheck/ownlen.py sheets PREFAB ... [--out DIR] [--base DIR]
       python -I tools/ghcheck/ownlen.py report [--out DIR] [--base DIR]
       python -I tools/ghcheck/ownlen.py floor [prefab ...] [--write]
       python -I tools/ghcheck/ownlen.py pedals [prefab ...] [--write]

The tearing itself is check.py's (check.py --lengths full|partial --out <out>/full|partial);
`measure` adds, per body clip frame (poses.body_poses, the four instruments and their dircut
sets), with CharIKScale's pelvis height scale (rig.Rig.ikscale) in both:
 - hands: the IK target each hand is put on in the venue (CharIKHand, rigging/<instrument>:
   guitar fret/pegs/strum, drum sticks, keys, the mic) is taken where RB3's own FK hand is, in
   the instrument's frame (the guitar hangs off spine1; drums, keys and mic stand on the
   floor). FK miss = the own-length FK hand's distance from it (no IK); reach short = how far
   it is beyond the own arm's reach from the own shoulder (upper arm + forearm), i.e. how
   far the IK'd hand still falls short.
 - feet: standing clips (guitar, keyboard, mic): the GH foot's sole (the bind's floor under
   the ankle and toe joints, carried by them) of the lower foot, for own and RB3 lengths (+
   floats, - sinks). Drums (feet IK'd onto the pedals): the leg's reach short to RB3's ankle,
   and the seat (pelvis) height change.
Worst over the clip frames (and the median). <out>/measure.json, <out>/ownlen.md.
`floor`: the lowest posed vertex over the standing clips on each drop-in sidecar; with
--write, a sidecar whose median is more than 1 in off the floor gets the bone_pelvis z that
stands it on it (tools/gh2/dropin.py runs this on each sidecar it writes).
`pedals`: where a seated drummer's FK kick foot lands against RB3's (band3 keeps RB3's seat); with
--write, a sidecar whose kick foot lands off it gets the drum_seat line (forward, down) band3 moves its
seat by (tools/gh2/dropin.py runs this too).
"""
import argparse
import concurrent.futures as cf
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import character  # noqa: E402
import poses as poses_mod  # noqa: E402
import rb3clip  # noqa: E402
import rig as rig_mod  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_OUT = rb_imports.path(r"ghcheck\ownlen")
DEFAULT_BASE = rb_imports.path(r"ghcheck\baseline")
VARIANTS = ("rb3", "full", "partial")
LABEL = {"rb3": "RB3 lengths (baseline)", "full": "own lengths, full", "partial": "own lengths, partial"}
SHEET_CHARS = ("prefab_gh3_axel_1", "prefab_gh2_deathmetal1", "prefab_gh3_judy_1", "prefab_gh3_satan",
               "prefab_gh3_rockgod_1")
STANDING = ("guitar", "keyboard", "mic")
# the frame each instrument's hand targets ride in (None: the world, the instrument stands)
INSTRUMENT_FRAME = {"guitar": "bone_guitar.mesh"}


def b(s):
    return f"bone_{s}.mesh"


def lengths_mod():
    import importlib.util
    spec = importlib.util.spec_from_file_location("gh2_lengths", os.path.join(os.path.dirname(HERE), "gh2",
                                                                                "lengths.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def own_sets(rig, milo, prefab, gender):
    import check
    return {v: check.own_lengths(milo, prefab, v, rig, gender) for v in ("full", "partial")}


def posed(rig, gender, body, lengths):
    """World matrices (no face/eyes/servos: only body joints are measured) with CharIKScale."""
    loc = rb3clip.apply_channels(rig.rest, rig._deform[gender].channel_values(0))
    loc = rig.with_lengths(loc, lengths)
    s = rig.ikscale(gender, loc)
    loc = rb3clip.apply_channels(loc, body)
    if "bone_pelvis.pos" in body:
        m = loc[b("pelvis")].copy()
        m[3, 2] *= s
        loc[b("pelvis")] = m
    return rig.worlds(loc)


def seglen(rig, lengths, j, gender_rest):
    t = lengths.get(j) if lengths else None
    return float(np.linalg.norm(t if t is not None else gender_rest[j][3, :3]))


def sole_points(bw):
    """The GH foot's sole under the ankle and under the toe joint at the bind (z = 0, the
    bind's floor), each with the joint that carries it."""
    out = []
    for s in "LR":
        for j in (b(f"{s}-ankle"), b(f"{s}-toe")):
            if j in bw:
                p = np.asarray(bw[j], float)[3, :3].copy()
                p[2] = 0.0
                out.append((s, j, np.r_[p, 1.0] @ np.linalg.inv(bw[j])))
    return out


def planted_sole(worlds, soles):
    """Per foot the lowest of its sole points as posed (skinned rigidly by their joints); the
    lower foot's height (the planted one)."""
    h = {}
    for s, j, p in soles:
        z = float((p @ worlds[j])[2])
        h[s] = min(h.get(s, z), z)
    return min(h.values()) if h else 0.0


def measure_one(args):
    game, prefab, milo, desc = args
    import check
    rig = rig_mod.Rig()
    ch_gender = character.gender_of(desc)
    cache = poses_mod.ClipCache()
    body = [p for p in poses_mod.body_poses(ch_gender, cache)]
    sets = own_sets(rig, milo, prefab, ch_gender)
    sets["rb3"] = {}
    rest_loc = rb3clip.apply_channels(rig.rest, rig._deform[ch_gender].channel_values(0))
    out = {"prefab": prefab, "gender": ch_gender, "variants": {}}
    glb = check.build_glb(milo, prefab)
    soles = sole_points(lengths_mod().glb_worlds(glb)) if glb else []
    base_sole = []
    for kind, cid, fr, vals, _, _ in body:
        if cid.split("/")[0] in STANDING:
            base_sole.append(planted_sole(posed(rig, ch_gender, vals, {}), soles))
    if base_sole:
        a = np.array(base_sole)
        out["rb3_sole"] = {"median": round(float(np.median(a)), 2), "p5": round(float(np.percentile(a, 5)), 2),
                           "p95": round(float(np.percentile(a, 95)), 2)}
    for v in ("full", "partial"):
        L = sets[v]
        if L is None:
            continue
        reach = {s: seglen(rig, L, b(f"{s}-foreArm"), rest_loc) + seglen(rig, L, b(f"{s}-hand"), rest_loc)
                 for s in "LR"}
        leg = {s: seglen(rig, L, b(f"{s}-knee"), rest_loc) + seglen(rig, L, b(f"{s}-ankle"), rest_loc)
               for s in "LR"}
        acc = {}
        sole = []

        def add(key, val, clip):
            acc.setdefault(key, []).append((float(val), clip))

        for kind, cid, fr, vals, _, _ in body:
            inst = cid.split("/")[0].split("-")[0]
            dircut = "dircut" in cid.split("/")[0]
            wr = posed(rig, ch_gender, vals, {})
            wo = posed(rig, ch_gender, vals, L)
            frame = INSTRUMENT_FRAME.get(inst)
            tag = f"{cid} f{fr}"
            grp = inst + ("-dircut" if dircut else "")
            for s in "LR":
                hand = b(f"{s}-hand")
                tgt = wr[hand][3, :3]
                if frame:
                    tgt = (np.r_[tgt, 1.0] @ np.linalg.inv(wr[frame]) @ wo[frame])[:3]
                add(f"{grp}|{s}-hand FK miss", np.linalg.norm(wo[hand][3, :3] - tgt), tag)
                sh = wo[b(f"{s}-upperArm")][3, :3]
                add(f"{grp}|{s}-hand reach short", max(0.0, np.linalg.norm(tgt - sh) - reach[s]), tag)
                if inst in STANDING:
                    fr_ = min(wr[b(f"{s}-ankle")][3, 2], wr[b(f"{s}-toe")][3, 2])
                    fo_ = min(wo[b(f"{s}-ankle")][3, 2], wo[b(f"{s}-toe")][3, 2])
                    add(f"{grp}|{s}-foot height", fo_ - fr_, tag)
                else:
                    at = wr[b(f"{s}-ankle")][3, :3]
                    hip = wo[b(f"{s}-thigh")][3, :3]
                    add(f"{grp}|{s}-leg reach short", max(0.0, np.linalg.norm(at - hip) - leg[s]), tag)
                    add(f"{grp}|{s}-ankle FK miss", np.linalg.norm(wo[b(f"{s}-ankle")][3, :3] - at), tag)
            if inst == "drum":
                add(f"{grp}|seat (pelvis) height", wo[b("pelvis")][3, 2] - wr[b("pelvis")][3, 2], tag)
            if cid.split("/")[0] in STANDING:
                sole.append(planted_sole(wo, soles))
        summ = {}
        for k, lst in acc.items():
            arr = np.array([x for x, _ in lst])
            i = int(np.argmax(np.abs(arr)))
            summ[k] = {"worst": round(float(arr[i]), 2), "median": round(float(np.median(arr)), 2),
                       "worst_clip": lst[i][1], "n": len(arr)}
        if sole:
            a_ = np.array(sole)
            summ["sole"] = {"median": round(float(np.median(a_)), 2), "p5": round(float(np.percentile(a_, 5)), 2),
                            "p95": round(float(np.percentile(a_, 95)), 2)}
        out["variants"][v] = {"stats": summ, "arm_reach": {s: round(r, 2) for s, r in reach.items()},
                              "leg": {s: round(x, 2) for s, x in leg.items()},
                              "ikscale": round(rig.ikscale(ch_gender, rig.with_lengths(rest_loc, L)), 3)}
    rr = {s: seglen(rig, {}, b(f"{s}-foreArm"), rest_loc) + seglen(rig, {}, b(f"{s}-hand"), rest_loc) for s in "LR"}
    out["rb3_arm_reach"] = {s: round(r, 2) for s, r in rr.items()}
    return out


def cmd_measure(a):
    roster = character.roster()
    if a.prefab:
        roster = [r for r in roster if any(r[1] == p or r[1].endswith("_" + p) for p in a.prefab)]
    os.makedirs(a.out, exist_ok=True)
    path = os.path.join(a.out, "measure.json")
    res = {}
    if os.path.exists(path) and a.prefab:
        with open(path, encoding="utf-8") as f:
            res = json.load(f)
    with cf.ProcessPoolExecutor(a.jobs) as ex:
        for r in ex.map(measure_one, roster):
            res[r["prefab"]] = r
            f = r["variants"].get("full", {}).get("stats", {})
            print(r["prefab"], {k: v["worst"] for k, v in f.items() if "reach short" in k or "height" in k},
                  flush=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(res, f, indent=1)
    print(path)


# ------------------------------------------------------------------ sheets
def cmd_sheets(a):
    import metrics
    import importlib.util
    from PIL import Image, ImageDraw
    spec = importlib.util.spec_from_file_location("ghcheck_render", os.path.join(HERE, "render.py"))
    render = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(render)
    rig = rig_mod.Rig()
    cache = poses_mod.ClipCache()
    roster = {r[1]: r for r in character.roster()}
    for prefab in a.prefab or SHEET_CHARS:
        game, _, milo, desc = roster[prefab]
        ch = character.Character(milo, game, prefab, desc)
        results = {}
        for v, d in (("rb3", a.base), ("full", os.path.join(a.out, "full")), ("partial", os.path.join(a.out, "partial"))):
            with open(os.path.join(d, prefab, "result.json"), encoding="utf-8") as f:
                results[v] = json.load(f)
        sets = own_sets(rig, milo, prefab, ch.gender)
        sets["rb3"] = None
        pl = poses_mod.all_poses(ch.gender, rig, cache)
        rests = [metrics.MeshRest(m) for m in ch.meshes]
        rig.lengths = None
        rest_w = rig.worlds(rig.game_rest(ch.gender))
        picks, seen = [], set()
        for reg in results["rb3"]["regions"]:
            if reg["category"] in seen:
                continue
            seen.add(reg["category"])
            picks.append(reg)
            if len(picks) == 4:
                break
        cams = []
        for reg in picks:
            pose = pl[reg["worst_pose"]["index"]]
            worlds, masks = render.flag_masks_for(ch, rig, pose, rests)
            mi = next(i for i, m in enumerate(ch.meshes) if m.name == reg["mesh"])
            p, _ = ch.meshes[mi].skin(worlds)
            sel = masks[mi]
            pts = p[rests[mi].f[sel]].reshape(-1, 3) if sel.any() else p
            cen = pts.mean(0)
            ext = float(np.percentile(np.linalg.norm(pts - cen, axis=1), 90))
            dist = max(10.0, 3.2 * ext)
            d = render.forward_axis(rest_w, "bone_spine3.mesh", (0.35, 1, 0.25)) @ worlds["bone_spine3.mesh"][:3, :3]
            # the camera follows the region's dominant bone in each variant (own lengths move it)
            dom = "bone_" + reg["bones"][0] + ".mesh"
            cams.append((pose, cen, d / np.linalg.norm(d) * dist, ext, dom, worlds.get(dom),
                         f"{reg['category']}: {reg['mesh'].replace('gltf_', '')} {'/'.join(reg['bones'][:2])}",
                         f"{pose[1]} f{pose[2]}"))
        size = 360
        rows = []
        for v in VARIANTS:
            rig.lengths = sets[v]
            s = results[v]["score"]
            cells = []
            worlds, masks = render.flag_masks_for(ch, rig, pl[0], rests)
            for name, eye in (("front", (0, 150, 38)), ("side", (150, 0, 38))):
                cam = render.look_at(np.array(eye, float), np.array([0, 0, 36.0]))
                cells.append(render.render(render.pose_items(ch, worlds, masks), cam, size,
                                           title=f"{LABEL[v]}: game rest, {name}"))
            for pose, cen, off, ext, dom, dw0, label, plabel in cams:
                worlds, masks = render.flag_masks_for(ch, rig, pose, rests)
                c = cen
                if dw0 is not None and dom in worlds:   # carry the target with the bone
                    c = (np.r_[cen, 1.0] @ np.linalg.inv(dw0) @ worlds[dom])[:3]
                cam = render.look_at(c + off, c)
                cells.append(render.render(render.pose_items(ch, worlds, masks, focus=(c, max(8.0, 2.2 * ext))),
                                           cam, size, title=label))
            row = np.concatenate([np.concatenate([c, np.full((size, 3, 3), 255, np.uint8)], 1) for c in cells], 1)
            bar = Image.new("RGB", (row.shape[1], 22), (30, 30, 30))
            bp = s.get("by_part", {})
            ImageDraw.Draw(bar).text(
                (6, 5), f"{LABEL[v]}   score {s['score']:.0f}   rest flagged {s['rest_flagged_area']:.0f} in2   "
                        + "   ".join(f"{k} {bp.get(k, 0):.0f}" for k in ("shoulders", "torso", "arms", "legs", "face", "hands")),
                fill=(255, 220, 0))
            rows.append(np.concatenate([np.asarray(bar), row], 0))
        rig.lengths = None
        head = Image.new("RGB", (rows[0].shape[1], 40), (0, 0, 0))
        dr = ImageDraw.Draw(head)
        dr.text((6, 4), f"{prefab}: close-ups in the baseline's worst poses (left to right): "
                        + "; ".join(f"{c[6]} ({c[7]})" for c in cams), fill=(255, 255, 255))
        dr.text((6, 22), "flagged triangles red; same pose per column, camera carried by the region's bone",
                fill=(200, 200, 200))
        img = np.concatenate([np.asarray(head)] + rows, 0)
        os.makedirs(os.path.join(a.out, "sheets"), exist_ok=True)
        path = os.path.join(a.out, "sheets", f"{prefab}.png")
        Image.fromarray(img).save(path)
        print(path, flush=True)


# ------------------------------------------------------------------ report
def cmd_report(a):
    with open(os.path.join(a.out, "measure.json"), encoding="utf-8") as f:
        meas = json.load(f)
    rows = []
    for prefab in sorted(meas):
        sc = {}
        for v, d in (("rb3", a.base), ("full", os.path.join(a.out, "full")), ("partial", os.path.join(a.out, "partial"))):
            p = os.path.join(d, prefab, "result.json")
            if os.path.exists(p):
                with open(p, encoding="utf-8") as f:
                    sc[v] = json.load(f)["score"]
        rows.append((prefab, sc, meas[prefab]))
    L = ["# Own bone lengths: offline trial", "",
         "Score = ghcheck's (mean + 0.25 x p95 per-pose severity; lower is better); rest = flagged area at the game's "
         "rest (in2); shoulders/torso/legs = that part's worst severity x area. Baseline = RB3's lengths (the current "
         "drop-ins), full = every body joint at the character's own offset, partial = only clavicles, shoulders and "
         "upper arms.", "",
         "| character | score base | full | partial | rest base | full | partial | shoulders base | full | partial | torso base | full | partial | legs base | full | partial |",
         "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|"]
    tot = {v: 0.0 for v in VARIANTS}
    for prefab, sc, _ in rows:
        if len(sc) < 3:
            continue
        for v in VARIANTS:
            tot[v] += sc[v]["score"]

        def g(v, k):
            return sc[v]["by_part"].get(k, 0)
        L.append(f"| {prefab} | " + " | ".join(f"{sc[v]['score']:.0f}" for v in VARIANTS) + " | "
                 + " | ".join(f"{sc[v]['rest_flagged_area']:.0f}" for v in VARIANTS) + " | "
                 + " | ".join(" | ".join(f"{g(v, k):.0f}" for v in VARIANTS) for k in ("shoulders", "torso", "legs"))
                 + " |")
    L.append("")
    L.append("Sum of scores: " + ", ".join(f"{LABEL[v]} {tot[v]:.0f}" for v in VARIANTS) + ".")
    L += ["", "## Hands and feet (inches, worst over the body clip frames; median in brackets)", "",
          "Hand targets: where RB3's FK hand is, in the guitar's frame (it hangs off spine1) or the world (drums, keys, "
          "mic). FK = the own-length FK hand's miss (no IK); short = beyond the own arm's reach from the own shoulder "
          "(the CharIKHand'd hand still misses by that). Feet standing = the planted (lower) foot's GH sole height "
          "over the standing clip frames, median [5th..95th percentile] (+ floats, - sinks; 0 = on the floor), the "
          "baseline's in brackets; drums = the leg's reach short to RB3's ankle (pedal IK), seat = pelvis height "
          "change.", ""]
    for v in ("full", "partial"):
        L += [f"### {LABEL[v]}", "",
              "| character | ikscale | arm reach L (RB3) | guitar fret L FK / short | strum R FK / short | drum hands FK / short | keys FK / short | mic R FK / short | mic L FK / short | feet standing | drum legs short | seat |",
              "|---|---:|---:|---|---|---|---|---|---|---|---:|---:|"]
        for prefab, _, m in rows:
            vv = m["variants"].get(v)
            if not vv:
                continue
            st = vv["stats"]

            def w(k, med=False):
                x = st.get(k)
                return "-" if not x else (f"{x['worst']:+.1f}" if "height" in k else f"{x['worst']:.1f}") + \
                    (f" ({x['median']:.1f})" if med else "")

            def hand(grp, s):
                return f"{w(f'{grp}|{s}-hand FK miss')} / {w(f'{grp}|{s}-hand reach short')}"

            def worst2(grp, s1, s2, kind):
                xs = [st.get(f"{grp}|{s}-{kind}") for s in (s1, s2)]
                xs = [x for x in xs if x]
                if not xs:
                    return "-"
                x = max(xs, key=lambda x: abs(x["worst"]))
                return f"{x['worst']:+.1f} ({x['median']:+.1f})" if "height" in kind else f"{x['worst']:.1f}"

            drum_h = max((st.get(f"drum|{s}-hand FK miss", {"worst": 0})["worst"] for s in "LR"), default=0)
            drum_s = max((st.get(f"drum|{s}-hand reach short", {"worst": 0})["worst"] for s in "LR"), default=0)
            keys_h = max((st.get(f"keyboard|{s}-hand FK miss", {"worst": 0})["worst"] for s in "LR"), default=0)
            keys_s = max((st.get(f"keyboard|{s}-hand reach short", {"worst": 0})["worst"] for s in "LR"), default=0)
            so, sb = st.get("sole"), m.get("rb3_sole")
            feet = (f"{so['median']:+.1f} [{so['p5']:+.1f}..{so['p95']:+.1f}]" if so else "-") + \
                (f" (base {sb['median']:+.1f} [{sb['p5']:+.1f}..{sb['p95']:+.1f}])" if sb else "")
            L.append(f"| {prefab} | {vv['ikscale']:.3f} | {vv['arm_reach']['L']:.1f} ({m['rb3_arm_reach']['L']:.1f}) | "
                     f"{hand('guitar', 'L')} | {hand('guitar', 'R')} | {drum_h:.1f} / {drum_s:.1f} | {keys_h:.1f} / {keys_s:.1f} | "
                     f"{hand('mic', 'R')} | {hand('mic', 'L')} | {feet} | "
                     f"{worst2('drum', 'L', 'R', 'leg reach short')} | {w('drum|seat (pelvis) height')} |")
        L.append("")
    path = os.path.join(a.out, "ownlen.md")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")
    print(path)


# ---- floor: the standing pelvis height a sidecar gives ---------------------------------------

FOOT_BONES = tuple(b(f"{s}-{j}") for s in "LR" for j in ("ankle", "toe"))
FLOOR_TOLERANCE = 1.0   # inches the standing soles may sit off the floor before floor() moves them
FLOOR_STEP = 3          # every nth standing body clip frame


def standing_floor(milo, prefab, gender, lengths, step=FLOOR_STEP, rig=None):
    """Where the character's lowest vertex lands in RB3's standing body clips (guitar, keyboard,
    mic) on `lengths` with CharIKScale's pelvis height: (median, 5th, 95th percentile) in inches
    (0 = on the floor, - = under it), and the clips' pelvis heights over the scale used (median).
    Only the meshes with a foot joint are skinned."""
    rig = rig or rig_mod.Rig()
    ch = character.Character(milo, prefab=prefab)
    feet = [m for m in ch.meshes if any(bn in FOOT_BONES for bn in m.bones)] or ch.meshes
    rest = rb3clip.apply_channels(rig.rest, rig._deform[gender].channel_values(0))
    s = rig.ikscale(gender, rig.with_lengths(rest, lengths))
    lows, clip_z = [], []
    for i, (kind, cid, fr, vals, _, _) in enumerate(poses_mod.body_poses(gender, poses_mod.ClipCache())):
        if cid.split("/")[0] not in STANDING or i % step:
            continue
        w = posed(rig, gender, vals, lengths)
        lows.append(min(float(np.min(m.skin(w)[0][:, 2])) for m in feet if len(m.pos)))
        clip_z.append(float(w[b("pelvis")][3, 2]) / s)
    a = np.array(lows)
    return (float(np.median(a)), float(np.percentile(a, 5)), float(np.percentile(a, 95)),
            float(np.median(clip_z)), s)


def floor(sidecar, milo, prefab, gender, tolerance=FLOOR_TOLERANCE, write=False, rig=None):
    """The sidecar's bone_pelvis z that stands the character on the floor. Its pelvis height
    scale (CharIKScale: z over RB3's) sets how high the clips carry the body; a character whose
    bind legs differ from RB3's (Lou's hooves: 6 in under the stage) stands off the floor. If
    the median lowest vertex over the standing clips is more than `tolerance` off, z moves by
    that over the clips' pelvis height (raising the scale by d lifts the pelvis, and everything
    under it, by d x that height). Seated drummers keep RB3's scale in band3 either way.
    Returns {"median", "p5", "p95", "z", "new_z" (None: left alone)}; `write` rewrites the
    sidecar's line, noting why."""
    lm = lengths_mod()
    L = lm.read(sidecar)
    pj = b("pelvis")
    if pj not in L:
        return None
    med, p5, p95, clip_z, s = standing_floor(milo, prefab, gender, L, rig=rig)
    z = float(L[pj][2])
    out = {"median": round(med, 2), "p5": round(p5, 2), "p95": round(p95, 2), "z": round(z, 4), "new_z": None}
    if abs(med) <= tolerance or clip_z <= 0:
        return out
    new_z = z * (s - med / clip_z) / s
    out["new_z"] = round(new_z, 4)
    if write:
        with open(sidecar, encoding="utf-8") as f:
            lines = f.read().splitlines()
        text = []
        for line in lines:
            parts = line.split()
            if parts and parts[0] == pj and len(parts) == 4:
                text.append(f"# {pj} z {z:.4f} -> {new_z:.4f}: its lowest vertex sat {med:+.2f} in off the floor "
                            "in RB3's standing clips (tools/ghcheck/ownlen.py floor)")
                text.append(f"{pj} {parts[1]} {parts[2]} {new_z:.4f}")
            else:
                text.append(line)
        with open(sidecar, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(text) + "\n")
    return out


# ---- pedals: where a seated drummer sits so its kick foot lands on the pedal -----------------
#
# band3 keeps RB3's pelvis height on drums (the throne doesn't move with leg length). Measured in
# game (2026-11-23, band3 with the sidecars, small_club_15, 20th Century Boy, the drummer's bones
# and the drum rigging's toe targets read through /execute 40 times a second for 20-25 s): the
# hi-hat foot sits on its target (left_foot.ikhand, 0.00 in); the kick toe sits over its target
# by the toe joint's height in the shoe on RB3-length legs (GH3 Casey 1.3 in), and also on GH3
# Judy 1 (1.32) and Axel 1 (-0.63), but GH3 Midori's hovered 3.35-3.45 in over the pedal with
# her leg at its full reach (hip to ankle 29.2 in throughout). The kick foot is the drum
# rigging's pedal_right clips over the body clips, and neither an FK model of those nor of the
# body clips reproduced the game's heights (Judy, Axel off by 2-5 in), so the move is gated on
# reach: KICK_TOE (the kick toe target in the character's root frame, x right, y forward, z up,
# as measured) less the toe's offset along KICK_TOE_DIR (how the game turned Midori's foot) is
# where the ankle has to go; the leg reaches 0.95 of thigh + shin (Midori's measured), from the
# hip as RB3's seated drum clip frames put it on the character's lengths. That over-estimates
# the game by REACH_BIAS (Midori: median 4.9 in short offline, 3.2 from her measured hip), so
# a character whose median shortfall less REACH_BIAS is over REACH_GATE gets the seat lowered by
# how much higher its FK kick toe sits than RB3's on the body clips (median), at most
# SEAT_DOWN_MAX. Offline shortfalls (less REACH_BIAS): Midori 1/2 3.04, GH2 Judy Nails 1/2 2.57,
# GH2 Pandora 1/2 -0.30, GH3 Judy -0.35, the rest less. In game: Midori lowered 2.09 in went from
# +3.40 to +1.35 over the pedal (RB3's own height); GH2 Judy Nails 2 lowered 2.54 in sat 0.72 in
# under it (so she had hovered only ~0.5 in: left alone); GH3 Judy 1 lowered 3.0 and Axel 1 2.48
# put their kick toes 1.7 and 3.1 in under it (they reach: left alone). Hence REACH_GATE between
# Judy Nails and Midori: only Midori 1/2 move. Only down, never up or forward (a forward move put
# GH3 Casey's toe 5.8 in past the pedal in game).
KICK_TOE = np.array([7.2, 26.4, 1.5])
KICK_TOE_DIR = np.array([0.13, 0.99, -0.07])
LEG_REACH = 0.95
REACH_BIAS = 1.6
REACH_GATE = 2.8
SEATED_Z = 33.0          # a drum clip frame with the pelvis higher than this stands (no pedals)
SEAT_DOWN_MAX = 3.0      # inches the seat may sink
SEAT_MIN = 0.5           # less than this isn't written


def kick_offset(gender, lengths, rig=None, cache=None):
    """Median over RB3's seated drum clip frames of RB3's FK kick toe less the character's on
    `lengths`, both at RB3's seat (character root frame: x right, y forward, z up); None without
    seated frames."""
    rig = rig or rig_mod.Rig()
    cache = cache or poses_mod.ClipCache()
    rest = rb3clip.apply_channels(rig.rest, rig._deform[gender].channel_values(0))
    own = rig.with_lengths(rest, lengths)
    leg = {j: (lengths[j] if j in lengths else rest[j][3, :3]) for j in (b("R-knee"), b("R-ankle"), b("R-toe"))}
    ankle = KICK_TOE - np.linalg.norm(leg[b("R-toe")]) * KICK_TOE_DIR / np.linalg.norm(KICK_TOE_DIR)
    reach = LEG_REACH * (np.linalg.norm(leg[b("R-knee")]) + np.linalg.norm(leg[b("R-ankle")]))
    d, short = [], []
    for _, _, _, vals, _, _ in poses_mod.body_poses(gender, cache, sets_per_inst=40, clips_per_set=4,
                                                     frames_per_clip=4, dircut_files=0, instruments=("drum",)):
        wr = rig.worlds(rb3clip.apply_channels(rest, vals))
        if wr[b("pelvis")][3, 2] > SEATED_Z:
            continue
        wo = rig.worlds(rb3clip.apply_channels(own, vals))
        d.append(wr[b("R-toe")][3, :3] - wo[b("R-toe")][3, :3])
        short.append(np.linalg.norm(ankle - wo[b("R-thigh")][3, :3]) - reach)
    if not d:
        return None
    return np.median(np.array(d), axis=0), float(np.median(short))


def seat_for(offset, short):
    """(forward, down) for a kick toe offset and reach shortfall (kick_offset): None if the leg
    reaches the kick pedal (shortfall less REACH_BIAS under REACH_GATE); else down by how much
    higher the character's toe is, at most SEAT_DOWN_MAX, None under SEAT_MIN."""
    if short - REACH_BIAS <= REACH_GATE:
        return None
    d = float(min(-offset[2], SEAT_DOWN_MAX))
    if d < SEAT_MIN:
        return None
    return 0.0, round(d, 2)


def pedals(sidecar, gender, write=False, rig=None):
    """The sidecar's drum_seat (band3 moves a seated drummer by it): {"offset" (kick_offset),
    "seat" ((forward, down) or None)}; `write` puts the line in (or takes an old one out)."""
    lm = lengths_mod()
    L = lm.read(sidecar)
    if b("pelvis") not in L:
        return None
    k = kick_offset(gender, L, rig)
    if k is None:
        return None
    off, short = k
    seat = seat_for(off, short)
    out = {"offset": [round(float(x), 2) for x in off], "short": round(short, 2), "seat": seat}
    if write:
        with open(sidecar, encoding="utf-8") as f:
            lines = [ln for ln in f.read().splitlines()
                     if not ln.startswith(("drum_seat ", "# drum_seat"))]
        if seat:
            k = next(i for i, ln in enumerate(lines) if ln.strip() == lm.MAGIC) + 1
            lines[k:k] = [f"# drum_seat: the kick pedal {short:.2f} in out of the leg's reach (offline); its FK kick toe {-off[2]:.2f} in over RB3's "
                          "(tools/ghcheck/ownlen.py pedals)",
                          f"drum_seat {seat[0]:.4f} {seat[1]:.4f}"]
        with open(sidecar, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines) + "\n")
    return out


def cmd_pedals(a):
    rig = rig_mod.Rig()
    for game, prefab, milo, desc in character.roster():
        if a.prefab and not any(prefab == p or prefab.endswith("_" + p) for p in a.prefab):
            continue
        sidecar = milo[:-len(".milo_xbox")] + ".lengths"
        if not os.path.isfile(sidecar):
            continue
        r = pedals(sidecar, character.gender_of(desc), write=a.write, rig=rig)
        if r is None:
            continue
        moved = (f"seat {r['seat'][0]:+.2f} in forward, {r['seat'][1]:+.2f} in down"
                 + (" (written)" if a.write else "") if r["seat"] else "left at RB3's seat")
        print(f"{prefab:24s} kick pedal {r['short']:+.2f} in out of reach, RB3's toe - its own {r['offset']}: {moved}", flush=True)


def cmd_floor(a):
    rig = rig_mod.Rig()
    for game, prefab, milo, desc in character.roster():
        if a.prefab and not any(prefab == p or prefab.endswith("_" + p) for p in a.prefab):
            continue
        sidecar = milo[:-len(".milo_xbox")] + ".lengths"
        if not os.path.isfile(sidecar):
            continue
        r = floor(sidecar, milo, prefab, character.gender_of(desc), write=a.write, rig=rig)
        moved = (f"pelvis z {r['z']:.3f} -> {r['new_z']:.3f}" + (" (written)" if a.write else "")
                 if r["new_z"] is not None else "left alone")
        print(f"{prefab:24s} lowest vertex {r['median']:+.2f} [{r['p5']:+.2f}..{r['p95']:+.2f}]: {moved}", flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("measure", "sheets", "report", "floor", "pedals"))
    ap.add_argument("prefab", nargs="*")
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--base", default=DEFAULT_BASE, help="check.py's results on RB3's lengths")
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--write", action="store_true", help="floor, pedals: rewrite the sidecars it would move")
    a = ap.parse_args()
    {"measure": cmd_measure, "sheets": cmd_sheets, "report": cmd_report, "floor": cmd_floor,
     "pedals": cmd_pedals}[a.cmd](a)


if __name__ == "__main__":
    main()

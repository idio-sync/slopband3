"""Blinks of the converted Guitar Hero characters, offline: how RB3's Blink viseme (and CharEyes'
lid tracking) moves each upper lid against its eyeball, on drop-in builds side by side.

usage: blink.py [prefab|suffix ...] [--dropin LABEL=DIR ...] [--out DIR] [--no-render]

Each character is posed as check.py does (rig.Rig.pose: deform, head shape, the drop-in's own
<prefab>.lengths sidecar as band3 applies it, viseme Base, CharEyes) on the first mic body
frame, looking straight, with the Blink viseme at 0, 0.5 and 1 (CharEyes gets the same
weight), and at the look-at's pitch limits. Per eye (GH2's eye-L/eye-R meshes, or the vertices
led by bone_X-eye):
- pivot: the game's upper-lid pivot (bone_X-lid) from the eyeball's centre (a sphere fitted to
  the posed eyeball), in;
- slide: how far the upper lid's vertices (half or more on bone_X-lid-blink) change their
  distance from the eyeball's centre between open and closed (mean of |change|, and the mean
  signed change: - = into the eyeball, + = off it), in; 0 when the lid turns about the eyeball;
- cover: the share of the eyeball seen from the front when open that the closed lid hides
  (1 = shut);
- poke: metrics.EyeCover's largest eyeball poke through the skin over the blink and look poses.
Writes <out>/blink_<label>.json, <out>/blink.md (the table) and, per character,
<out>/<prefab>.png: per drop-in a row of front close-ups (open, half, closed) and a cut-away
side view of the left eye (open, closed: only what lies within 1.8 in of the eyeball).
"""
import argparse
import json
import os
import re
import sys

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import character  # noqa: E402
import metrics  # noqa: E402
import poses as poses_mod  # noqa: E402
import rig as rig_mod  # noqa: E402


def _own(name):
    """This folder's module by path (tools/gh2, on the path through rb3clip, has a render.py too)."""
    import importlib.util
    spec = importlib.util.spec_from_file_location("ghcheck_" + name, os.path.join(HERE, name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


render = _own("render")

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_OUT = rb_imports.path(r"gh2-work\blink_ab\offline")
BLINKS = (0.0, 0.5, 1.0)
SIZE = 300
EYE_COLOR = np.array([[[255, 0, 255, 255]]], np.uint8)


def load_lengths(milo_path):
    import importlib.util
    spec = importlib.util.spec_from_file_location(
        "gh2_lengths", os.path.join(os.path.dirname(HERE), "gh2", "lengths.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    p = milo_path[:-len(".milo_xbox")] + ".lengths"
    return mod.read(p) if os.path.isfile(p) else None


def load_blink_scale(milo_path):
    """The sidecar's blink_scale (1 without one)."""
    import importlib.util
    spec = importlib.util.spec_from_file_location(
        "gh2_lengths", os.path.join(os.path.dirname(HERE), "gh2", "lengths.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    p = milo_path[:-len(".milo_xbox")] + ".lengths"
    return mod.read_blink_scale(p) if os.path.isfile(p) else 1.0


def sphere_fit(p):
    A = np.c_[2 * p, np.ones(len(p))]
    x, *_ = np.linalg.lstsq(A, (p ** 2).sum(1), rcond=None)
    c = x[:3]
    return c, float(np.sqrt(max(x[3] + c @ c, 0.0)))


def eye_parts(ch):
    """{side: [(mesh index, vertex idx)]} for the eyeballs, and {side: [(mesh index, vertex
    idx)]} for the upper lids (half or more of the weight on bone_X-lid-blink)."""
    eyes, lids = {"L": [], "R": []}, {"L": [], "R": []}
    for i, m in enumerate(ch.meshes):
        nm = m.name.lower()
        if not len(m.pos):
            continue
        for s in "LR":
            if re.search(rf"eye[-_]{s.lower()}\b|{s.lower()}[-_]eye\b", nm) and "lash" not in nm:
                eyes[s].append((i, np.arange(len(m.pos))))
        if not len(m.bones):
            continue
        for s in "LR":
            for bone, store in ((f"bone_{s}-eye.mesh", eyes), (f"bone_{s}-lid-blink.mesh", lids)):
                if bone not in m.bones:
                    continue
                k = m.bones.index(bone)
                w = (m.weights * (m.slots == k)).sum(1)
                # 0.49: the GH3/GHWT eyeballs carry exactly half their weight on the eye joint
                # (--eye-weight 0.5), which the milo's quantised weights put either side of 0.5
                idx = np.nonzero(w >= 0.49)[0]
                if len(idx) and not any(j == i for j, _ in store[s]):
                    store[s].append((i, idx))
    return eyes, lids


def gather(posed, parts):
    return np.concatenate([posed[i][0][idx] for i, idx in parts]) if parts else np.zeros((0, 3))


def poses_for(rig, gender):
    cache = poses_mod.ClipCache()
    base = poses_mod.base_body(gender, cache, "mic")
    cfg = rig.eye_settings(gender)
    out = [(f"blink{b:g}", base, (("Blink", 0, b),) if b else (), {"look": [0.0, 0.0]}) for b in BLINKS]
    for p in (cfg["min_pitch"], cfg["max_pitch"]):
        for b in (0.0, 1.0):
            out.append((f"pitch{p:+.0f}_blink{b:g}", base, (("Blink", 0, b),) if b else (), {"look": [p, 0.0]}))
    return out


def items_with_eyes(ch, worlds, eye_meshes, focus=None, no_hair=False):
    """pose_items with the eyeballs flat magenta (no_hair: hair meshes left out, for the cut-away)."""
    items = render.pose_items(ch, worlds, focus=focus)
    out = []
    for mi, it in zip([i for i, m in enumerate(ch.meshes) if m.showing], items):
        if no_hair:
            tex = (ch.mats.get(ch.meshes[mi].mat) or {}).get("diffuse") or ""
            if re.search(r"hair|bang|fringe", ch.meshes[mi].name + " " + tex, re.I):
                continue
        if mi in eye_meshes:
            p, n, uv, f, tex, red, cut = it
            out.append((p, n, uv, f, EYE_COLOR, red, -1))
        else:
            out.append(it)
    return out


def eye_pixels(img):
    r, g, b = (img[..., k].astype(int) for k in range(3))
    return (g < 6) & (r > 40) & (b > 40) & (np.abs(r - b) < 4)


def moved_back(ch, rig, lengths, eyes, back, down=0.0, stop=None):
    """(lengths, {side: head-local offset}) for a lid pivot `back` eyeball radii further back
    (along the head's local Y) and `down` radii further down (its local -X) than the drop-in's,
    as gh2gltf's EYE_BACK / EYE_DOWN would bind it: the sidecar's eye-base moves by the offset,
    the lid joints are bound that much moved. stop: (a, b) puts bone_X-eyelid-low-blink (no
    vertices on it; CharEyes stops the upper lid where their -blink joints cross) at the
    eyeball's centre + r * (-a up + b forward) at rest, as gh2gltf's LID_STOP would."""
    if not lengths or (not back and not down and stop is None):
        return lengths, {}
    rig.lengths = lengths
    bs, rig.blink_scale = getattr(rig, "blink_scale", 1.0), 1.0
    w = rig.pose(ch.gender)
    posed = {i: (m.skin(w)[0], None) for i, m in enumerate(ch.meshes)}
    lengths, off = dict(lengths), {}
    H = w["bone_head.mesh"][:3, :3]
    for s in "LR":
        eb = f"bone_{s}-eye-base.mesh"
        if eyes[s] and eb in lengths:
            C, r = sphere_fit(gather(posed, eyes[s]))
            off[s] = np.array([-down * r, -back * r, 0.0])
            lengths[eb] = np.asarray(lengths[eb], float) + off[s]
            low = f"bone_{s}-eyelid-low-blink.mesh"
            if stop is not None and low in w:
                T = C + (np.array([-stop[0], stop[1], 0.0]) * r) @ H
                P = w[rig.parent[low]]
                lengths[low] = (T - P[3, :3]) @ np.linalg.inv(P[:3, :3])
    rig.blink_scale = bs
    return lengths, off


def skin_worlds(worlds, off, rest):
    """The joints the lids are bound at moved with the pivot (see moved_back), skinning a milo
    bound without the move: each such joint's world with the offset taken out in its own frame
    (the milo's bind B, the moved bind B + d: B inv(B + d) J = the joint moved by -d in its
    local frame). rest: the game rest's worlds, for each joint's turn against the head."""
    if not off:
        return worlds
    w = dict(worlds)
    Hr = rest["bone_head.mesh"][:3, :3]
    for s, d in off.items():
        for j in (f"bone_{s}-eye-base.mesh", f"bone_{s}-eye.mesh", f"bone_{s}-lid.mesh", f"bone_{s}-lid-blink.mesh"):
            if j in w:
                local = (d @ Hr) @ np.linalg.inv(rest[j][:3, :3])
                m = w[j].copy()
                m[3, :3] -= local @ w[j][:3, :3]
                w[j] = m
    return w


def measure(ch, rig, lengths, back=0.0, blink_scale=1.0, down=0.0, stop=None):
    eyes, lids = eye_parts(ch)
    rig.blink_scale = 1.0
    lengths, off = moved_back(ch, rig, lengths, eyes, back, down, stop)
    rig.lengths = lengths
    rig.blink_scale = blink_scale
    rests = [metrics.MeshRest(m) for m in ch.meshes]
    cover = metrics.EyeCover(ch.meshes, rests)
    res = {"gender": ch.gender, "eyes": {}, "poke": 0.0, "images": {}, "blink_scale": blink_scale}
    eye_meshes = {i for s in "LR" for i, _ in eyes[s]}
    if not eyes["L"] or not eyes["R"]:
        res["note"] = "no eyeballs"
    plist = poses_for(rig, ch.gender)
    posed_by = {}
    rest = rig.pose(ch.gender) if off else None
    for name, body, face, eye in plist:
        worlds = skin_worlds(rig.pose(ch.gender, body=body, face=face, eye=eye), off, rest)
        out = metrics.measure_character(ch.meshes, rests, worlds, cover)
        posed = {i: (p, None) for i, (_, p, _) in enumerate(out)}
        pk = max((float(r.get("poke", np.zeros(1)).max()) for r, _, _ in out if "poke" in r), default=0.0)
        res["poke"] = max(res["poke"], pk)
        posed_by[name] = (worlds, posed, pk)
    res["poke_by_pose"] = {k: round(v[2], 3) for k, v in posed_by.items()}
    for s in "LR":
        if not eyes[s]:
            continue
        w_open, p_open, _ = posed_by["blink0"]
        w_shut, p_shut, _ = posed_by["blink1"]
        E = gather(p_open, eyes[s])
        C, r = sphere_fit(E)
        piv = w_open[f"bone_{s}-lid.mesh"][3, :3]
        d = {"radius": round(r, 3), "pivot": round(float(np.linalg.norm(piv - C)), 3)}
        if lids[s]:
            L0, L1 = gather(p_open, lids[s]), gather(p_shut, lids[s])
            C1, _ = sphere_fit(gather(p_shut, eyes[s]))
            ch_d = np.linalg.norm(L1 - C1, axis=1) - np.linalg.norm(L0 - C, axis=1)
            d.update(lid_verts=int(len(L0)), slide=round(float(np.abs(ch_d).mean()), 3),
                     slide_signed=round(float(ch_d.mean()), 3), slide_max=round(float(np.abs(ch_d).max()), 3),
                     lid_travel=round(float(np.linalg.norm(L1 - L0, axis=1).mean()), 3),
                     lid_gap_open=round(float((np.linalg.norm(L0 - C, axis=1) - r).min()), 3))
        res["eyes"][s] = d
    # front close-ups (and the eyeball's visible pixels: cover)
    if eyes["L"] and eyes["R"]:
        w0 = posed_by["blink0"][0]
        cen = 0.5 * (sphere_fit(gather(posed_by["blink0"][1], eyes["L"]))[0] +
                     sphere_fit(gather(posed_by["blink0"][1], eyes["R"]))[0])
        fwd = render.forward_axis(rig.worlds(rig.game_rest(ch.gender)), "bone_head.mesh") @ w0["bone_head.mesh"][:3, :3]
        fwd /= np.linalg.norm(fwd)
        cam = render.look_at(cen + fwd * 16.0, cen)
        side = np.cross(fwd, [0, 0, 1.0])
        side /= np.linalg.norm(side)
        cl = sphere_fit(gather(posed_by["blink0"][1], eyes["L"]))[0]
        # the character's left is the camera's right; look from outside the left eye, a little forward
        lat = -side if np.dot(cl - cen, -side) > 0 else side
        scam = render.look_at(cl + (lat * 0.85 + fwd * 0.5) / np.linalg.norm(lat * 0.85 + fwd * 0.5) * 7.0, cl)
        vis, front, cut = {}, [], []
        for b in BLINKS:
            worlds = posed_by[f"blink{b:g}"][0]
            img = render.render(render.pose_items(ch, worlds, focus=(cen, 6.0)), cam, SIZE, fov=26.0,
                                title=f"blink {b:g}")
            front.append(img)
            ids = render.render(items_with_eyes(ch, worlds, eye_meshes, focus=(cen, 6.0)), cam, SIZE, fov=26.0)
            vis[b] = int(eye_pixels(ids).sum())
            if b in (0.0, 1.0):
                cut.append(render.render(items_with_eyes(ch, worlds, eye_meshes, focus=(cl, 1.8), no_hair=True),
                                         scam, SIZE,
                                         fov=26.0, title=f"L eye cut-away, blink {b:g}"))
        # CharEyes' lid tracking turns the same lid when the eyes look down or up (GH2's eyeballs
        # don't turn): how much of the eyeball the open lid hides at the pitch limits
        cfg = rig.eye_settings(ch.gender)
        for key, p in (("track_down", cfg["min_pitch"]), ("track_up", cfg["max_pitch"])):
            ids = render.render(items_with_eyes(ch, posed_by[f"pitch{p:+.0f}_blink0"][0], eye_meshes,
                                                focus=(cen, 6.0)), cam, SIZE, fov=26.0)
            res[key] = round(1.0 - int(eye_pixels(ids).sum()) / vis[0.0], 3) if vis[0.0] else None
        res["cover"] = round(1.0 - vis[1.0] / vis[0.0], 3) if vis[0.0] else None
        res["cover_half"] = round(1.0 - vis[0.5] / vis[0.0], 3) if vis[0.0] else None
        res["visible_px"] = vis
        res["_row"] = np.concatenate([np.concatenate([x, np.full((SIZE, 3, 3), 255, np.uint8)], 1)
                                      for x in front + cut], 1)
    return res


COVER_ENOUGH = 0.95   # a blink that hides this much of the eyeball is shut
POKE_MAX = 0.10       # in: the largest eyeball poke through the skin a pivot may cost
TRACK_MAX = 0.30      # the share of the eyeball lid tracking may hide (or bare, looking up) with the
                      # eyes open: the longer lever turns the tracking up too, and GH2's eyeballs
                      # don't look down with the lid, so more reads as sleepy (the old drop-in's
                      # worst was 0.32)


def pick_back(rows):
    """rows: [(back, cover, poke, track_down, track_up)]. The smallest offset that shuts the eye
    without poking more than POKE_MAX or tracking more than TRACK_MAX, else the one that hides
    the most within them."""
    ok = [r for r in rows if r[1] is not None and r[2] <= POKE_MAX
          and (len(r) < 4 or r[3] is None or (r[3] <= TRACK_MAX and -r[4] <= TRACK_MAX))]
    ok = [r[:3] for r in ok]
    if not ok:
        return 0.0
    shut = [r for r in ok if r[1] >= COVER_ENOUGH]
    return min(shut)[0] if shut else max(ok, key=lambda r: (r[1], -r[0]))[0]


SLIDE_MAX = 0.15     # in: the mean change of the upper lid's distance from the eyeball's centre a
                     # blink may cost (more and the lid lifts off the eyeball or sinks into it)


def pick_scale(rows):
    """rows: [(back, scale, cover, poke, track_down, track_up, slide)]. The smallest blink scale
    (then pivot offset) that shuts the eye within POKE_MAX, TRACK_MAX and SLIDE_MAX, else the
    one that hides the most within them; None if none fits."""
    ok = [r for r in rows if r[2] is not None and r[3] <= POKE_MAX and (r[6] is None or r[6] <= SLIDE_MAX)
          and (r[4] is None or (r[4] <= TRACK_MAX and -r[5] <= TRACK_MAX))]
    if not ok:
        return None
    shut = [r for r in ok if r[2] >= COVER_ENOUGH]
    best = min(shut, key=lambda r: (r[1], r[0])) if shut else max(ok, key=lambda r: (r[2], -r[1], -r[0]))
    return best[0], best[1]


def sweep(a):
    rig = rig_mod.Rig()
    backs = [float(x) for x in a.sweep.split(",")]
    scales = [float(x) for x in a.scales.split(",")]
    down = a.down
    stop = tuple(float(x) for x in a.stop.split(",")) if a.stop else None
    label, root = (a.dropin[0].split("=", 1) if a.dropin else ["current", character.DROPINS["gh2"]])
    out = {}
    for game, prefab, path, desc in character.roster({"gh2": root}):
        if a.prefab and not any(prefab == p or prefab.endswith(p) for p in a.prefab):
            continue
        ch = character.Character(path, game, prefab, desc)
        lengths = load_lengths(path)
        rows = []
        for k in backs:
            for s in scales:
                r = measure(ch, rig, lengths, back=k, blink_scale=s, down=down, stop=stop)
                sl = [v["slide"] for v in r["eyes"].values() if "slide" in v]
                rows.append((k, s, r.get("cover"), round(r["poke"], 3), r.get("track_down"), r.get("track_up"),
                             round(max(sl), 3) if sl else None))
        if len(scales) == 1 and scales[0] == 1.0:
            best = pick_back([(k, c, p, d, u) for k, _, c, p, d, u, _ in rows])
        else:
            best = pick_scale(rows)
        out[prefab] = {"down": down, "stop": stop, "rows": rows, "pick": best}
        print(f"{prefab:24s} down {down:g} stop {stop} pick {best} " + "  ".join(
            f"{k:g}x{s:g}:{c}/{p:.2f}/{d}/{u}/{sl}" for k, s, c, p, d, u, sl in rows), flush=True)
    os.makedirs(a.out, exist_ok=True)
    if a.down or stop:
        label += f"_d{a.down:g}" + (f"_stop{stop[0]:g}-{stop[1]:g}" if stop else "")
    with open(os.path.join(a.out, f"sweep_{label}.json"), "w", encoding="utf-8") as f:
        json.dump(out, f, indent=1)


def label_row(row, text):
    pad = np.full((22, row.shape[1], 3), 255, np.uint8)
    im = Image.fromarray(np.concatenate([pad, row], 0))
    ImageDraw.Draw(im).text((6, 4), text, fill=(0, 0, 0))
    return np.asarray(im)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("prefab", nargs="*")
    ap.add_argument("--dropin", action="append", default=[],
                    help="LABEL=DIR, a drop-in folder (its game/... milos and sidecars); repeat for A/B "
                         "(default: current=gh2-work/dropin)")
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--no-render", action="store_true")
    ap.add_argument("--sweep", help="comma list of lid pivot offsets (eyeball radii back, as gh2gltf's "
                                    "--eye-back would bind them) tried on each drop-in milo; prints cover and "
                                    "poke per offset and the one picked (sweep.json)")
    ap.add_argument("--scales", default="1",
                    help="with --sweep: comma list of blink scales (the sidecar's blink_scale: band3 adds "
                         "the Blink clip at that many times the blink weight) tried at each offset; the "
                         "pick is then the smallest scale (then offset) that shuts the eye")
    ap.add_argument("--down", type=float, default=0.0,
                    help="with --sweep: the lid pivot this many eyeball radii further down too (gh2gltf's "
                         "EYE_DOWN)")
    ap.add_argument("--stop", help="with --sweep: A,B puts the lower lid's -blink joint, where CharEyes stops "
                                   "the closing upper lid, at the eyeball's centre + radius * (-A up + B "
                                   "forward) (gh2gltf's LID_STOP)")
    a = ap.parse_args()
    if a.sweep:
        return sweep(a)
    drops = [d.split("=", 1) for d in a.dropin] or [["current", character.DROPINS["gh2"]]]
    os.makedirs(a.out, exist_ok=True)
    rig = rig_mod.Rig()
    results = {}
    for label, root in drops:
        ros = character.roster({"gh2": root} if "gh3" not in os.path.basename(root.rstrip("\\/")) else {"gh3": root})
        for game, prefab, path, desc in ros:
            if a.prefab and not any(prefab == p or prefab.endswith(p) for p in a.prefab):
                continue
            ch = character.Character(path, game, prefab, desc)
            r = measure(ch, rig, load_lengths(path), blink_scale=load_blink_scale(path))
            results.setdefault(prefab, {})[label] = r
            e = r["eyes"]
            print(f"{label:10s} {prefab:24s} " + "  ".join(
                f"{s}: pivot {v['pivot']:.2f} slide {v.get('slide', float('nan')):.2f} ({v.get('slide_signed', float('nan')):+.2f})"
                for s, v in e.items()) + f"  cover {r.get('cover')}  poke {r['poke']:.2f}", flush=True)
    labels = [l for l, _ in drops]
    for label in labels:
        with open(os.path.join(a.out, f"blink_{label}.json"), "w", encoding="utf-8") as f:
            json.dump({p: {k: v for k, v in rr[label].items() if not k.startswith("_")}
                       for p, rr in results.items() if label in rr}, f, indent=1)
    L = ["# Blinks offline (tools/ghcheck/blink.py)", "",
         "Per eye: pivot = the game's lid pivot from the eyeball's centre; slide = mean |change| of the upper "
         "lid's distance from the eyeball centre, open to closed (signed: - into the eyeball); cover = share of "
         "the eyeball's front pixels hidden when closed (half blink in brackets); poke = largest eyeball poke "
         "through the skin over blink and look poses; track = share of the eyeball the open lids hide "
         "looking down / up at the look-at's pitch limits (CharEyes' lid tracking; - = bared). Inches.", "",
         "| character | " + " | ".join(f"{l} pivot L/R | {l} slide L/R (signed) | {l} cover (half) | {l} poke | "
                                       f"{l} track down/up" for l in labels) + " |",
         "|---|" + "---:|---:|---:|---:|---:|" * len(labels)]
    for prefab in sorted(results):
        cells = []
        for l in labels:
            r = results[prefab].get(l)
            if not r:
                cells += ["", "", "", "", ""]
                continue
            e = r["eyes"]
            piv = "/".join(f"{e[s]['pivot']:.2f}" for s in "LR" if s in e)
            sl = "/".join(f"{e[s]['slide']:.2f} ({e[s]['slide_signed']:+.2f})" for s in "LR" if s in e and "slide" in e[s])
            cv = f"{r['cover']:.2f} ({r['cover_half']:.2f})" if r.get("cover") is not None else "-"
            tr = f"{r['track_down']:.2f}/{r['track_up']:.2f}" if r.get("track_down") is not None else "-"
            cells += [piv or "-", sl or "-", cv, f"{r['poke']:.2f}", tr]
        L.append(f"| {prefab} | " + " | ".join(cells) + " |")
    with open(os.path.join(a.out, "blink.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")
    if not a.no_render:
        for prefab, rr in results.items():
            rows = [label_row(rr[l]["_row"], f"{prefab} [{l}]: front open | half | closed, left eye cut-away open | closed")
                    for l in labels if l in rr and "_row" in rr[l]]
            if rows:
                w = max(x.shape[1] for x in rows)
                rows = [np.pad(x, ((0, 4), (0, w - x.shape[1]), (0, 0)), constant_values=255) for x in rows]
                Image.fromarray(np.concatenate(rows, 0)).save(os.path.join(a.out, f"{prefab}.png"))
    print("table:", os.path.join(a.out, "blink.md"))


if __name__ == "__main__":
    main()

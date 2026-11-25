"""Close-ups of the Guitar Hero characters in native view captures, in the venue's own light,
with their skinning checked for glitches.

    python tools/ghvenue/venue_closeups.py <out_dir> <capture.cap>... [--label venue] [--jobs 3]
        [--gen <dir with prefab_gh*.milo_xbox>] [--replay out/native_view_replay.exe]
        [--size 900] [--prefab-prefix prefab_gh] [--white-vc]

For each capture: native_view_replay --dump-draws lists its skinned draws; each band member's
draws (the capture's mesh owners) are matched to the converted characters' milo meshes by vertex
and face counts and their rest positions, which names their bones. For every GH character found
(prefab_gh2_* / prefab_gh3_*) it draws, with --look, a close-up of the face, each hand and the
upper body, aimed from the bones the game posed this frame, and writes:

    <out_dir>/<label>/<capture>_<prefab>_{face,hand_L,hand_R,upper}.png
    <out_dir>/<label>/<capture>_<prefab>_{...}.marked.png   the worst stretched edges circled
    <out_dir>/report.json, report.txt                        the skinning checks per mesh
    <out_dir>/sheet_<label>.png                              a contact sheet per label

The checks are char_inspect.h's: an edge stretched past 3x its rest length (against the mesh's
median) is a tear or a spike; weights that don't sum to 1 pull vertices toward the origin.
"""

import argparse
import concurrent.futures as cf
import json
import math
import os
import re
import subprocess
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "tools", "gh2"))
import milo  # noqa: E402  (tools/gh2/milo.py: reads the converted characters' milos)

DEFAULT_GEN = os.path.join(ROOT, "out", "gh3_batch_user_data", "game", "char", "main", "custom",
                           "characters", "gen")
DEFAULT_REPLAY = os.path.join(ROOT, "out", "native_view_replay.exe")

FACE = re.compile(r"(nose|brow|cheek|lid|lip|jaw|eye)", re.I)
SHOTS = ("face", "hand_L", "hand_R", "upper")
CLOTH = "hair_cloth_"   # bone_hair_cloth_* (tools/gh2/gh2gltf.py's cloth strands) as bone_name() leaves them


def bone_name(n):
    n = n[:-5] if n.endswith(".mesh") else n
    return n[5:] if n.startswith("bone_") else n


# --- the characters' meshes ---

def milo_index(gen, cache, prefab_prefix="prefab_gh"):
    """Every mesh of every prefab_gh*.milo_xbox: vertex and face counts, its first vertices,
    its bones' names and bind offsets. Cached by the milos' sizes and times."""
    milos = sorted(f for f in os.listdir(gen) if f.startswith(prefab_prefix) and f.endswith(".milo_xbox"))
    stamp = [[f, os.path.getsize(os.path.join(gen, f)), int(os.path.getmtime(os.path.join(gen, f)))]
             for f in milos]
    if os.path.exists(cache):
        with open(cache, encoding="utf-8") as f:
            c = json.load(f)
        if c.get("stamp") == stamp:
            return c["meshes"]
    meshes = []
    for f in milos:
        d = milo.MiloDir(os.path.join(gen, f))
        prefab = f[:-len(".milo_xbox")]
        for nm in d.names("Mesh"):
            try:
                m = d.get(nm)
            except Exception:
                continue
            if m.get("pos") is None or not len(m["pos"]):
                continue
            meshes.append({
                "prefab": prefab, "mesh": nm, "verts": int(len(m["pos"])), "tris": int(len(m["faces"])),
                "first": m["pos"][:3].tolist(), "bones": [b[0] for b in m["bones"]],
                "offsets": [np.asarray(b[1]).reshape(-1).tolist() for b in m["bones"]],
            })
    with open(cache, "w", encoding="utf-8") as f:
        json.dump({"stamp": stamp, "meshes": meshes}, f)
    return meshes


def identify(dump, meshes):
    """{owner: {"prefab", "draws": [(draw, mesh entry)]}} for the back buffer's colour draws."""
    by_count = {}
    for m in meshes:
        by_count.setdefault((m["verts"], m["tris"]), []).append(m)
    owners = {}
    for d in dump["draws"]:
        if not d["back_buffer"] or d["draw_mode"] != 0 or "owner" not in d or "rest" not in d:
            continue
        found = None
        for m in by_count.get((d["verts"], d["tris"]), []):
            if np.allclose(np.asarray(d["rest"][:3]), np.asarray(m["first"]), atol=1e-3):
                found = m
                break
        o = owners.setdefault(d["owner"], {"draws": [], "other": 0})
        if found:
            o["draws"].append((d, found))
        else:
            o["other"] += 1
    out = {}
    for owner, o in owners.items():
        if not o["draws"]:
            continue
        votes = {}
        for _, m in o["draws"]:
            votes[m["prefab"]] = votes.get(m["prefab"], 0) + 1
        prefab = max(votes, key=votes.get)
        out[owner] = {"prefab": prefab, "draws": [(d, m) for d, m in o["draws"] if m["prefab"] == prefab],
                      "unmatched": o["other"]}
    return out


def joints(char):
    """Each bone's joint in the world this frame: World = Offset^-1 * M (row vectors)."""
    out = {}
    for d, m in char["draws"]:
        for k, name in enumerate(m["bones"]):
            if k >= len(d["bone_matrices"]):
                break
            M = np.asarray(d["bone_matrices"][k], float).reshape(4, 4)
            off = np.asarray(m["offsets"][k], float).reshape(4, 4)
            try:
                W = np.linalg.inv(off) @ M
            except np.linalg.LinAlgError:
                continue
            out.setdefault(bone_name(name), W[3, :3])
    return out


def points(char, pick):
    """World positions of the vertices whose largest weight is on a bone `pick(name, mesh)` takes."""
    pts = []
    for d, m in char["draws"]:
        world = np.asarray(d["world"], float)
        inf = np.asarray(d["influences"], float)
        if not len(world):
            continue
        dom = inf[np.arange(len(inf)), 4 + np.argmax(inf[:, 4:8], axis=1)]
        dom_bone = inf[np.arange(len(inf)), np.argmax(inf[:, 4:8], axis=1)].astype(int)
        names = [bone_name(b) for b in m["bones"]]
        ok = np.array([pick(names[b] if b < len(names) else "", m["mesh"]) for b in range(max(len(names), 1))])
        sel = ok[np.clip(dom_bone, 0, len(ok) - 1)] & (dom > 0)
        pts.append(world[sel])
    return np.concatenate(pts) if pts else np.zeros((0, 3))


def unit(v):
    n = np.linalg.norm(v)
    return v / n if n > 0 else v


def turn(v, deg, up=0.0):
    """v (horizontal) turned deg about +z, then tilted up by `up` degrees."""
    a = math.radians(deg)
    h = np.array([v[0] * math.cos(a) - v[1] * math.sin(a), v[0] * math.sin(a) + v[1] * math.cos(a), 0.0])
    h = unit(h)
    e = math.radians(up)
    return unit(np.array([h[0] * math.cos(e), h[1] * math.cos(e), math.sin(e)]))


def targets(char, cam_eye):
    """Each shot's (centre, radius, direction from the centre to the eye), or None."""
    J = joints(char)
    face = points(char, lambda b, m: bool(FACE.search(b)) or ("eye" in m.lower() and b == "head"))
    head = J.get("head")
    shots = {}
    if len(face) >= 20:
        c = np.median(face, axis=0)
        r = float(np.percentile(np.linalg.norm(face - c, axis=1), 95))
        fwd = c - head if head is not None else np.asarray(cam_eye) - c
        fwd = unit(np.array([fwd[0], fwd[1], 0.0]))
        shots["face"] = (c, max(r, 1.0) * 1.15, turn(fwd, 20, 8), fwd)
    else:
        fwd = unit(np.array([cam_eye[0] - J.get("head", np.zeros(3))[0], cam_eye[1] - J.get("head", np.zeros(3))[1], 0]))
    for side, sgn in (("L", 1), ("R", -1)):
        hand = points(char, lambda b, m, s=side: bool(re.match(rf"{s}-(hand|thumb|index|middle|ring|pinky)", b)))
        if len(hand) >= 20:
            c = np.median(hand, axis=0)
            r = float(np.percentile(np.linalg.norm(hand - c, axis=1), 95))
            # from in front, toward the hand's own side (the character's left is +turn), above
            shots[f"hand_{side}"] = (c, max(r, 1.0) * 1.25, turn(fwd, sgn * 35, 25), fwd)
    upper = points(char, lambda b, m: b in ("spine2", "spine3", "neck", "head", "L-clavicle", "R-clavicle",
                                            "L-upperArm", "R-upperArm"))
    if len(upper) >= 50:
        c = np.median(upper, axis=0)
        r = float(np.percentile(np.linalg.norm(upper - c, axis=1), 95))
        shots["upper"] = (c, r * 1.1, turn(fwd, 15, 5), fwd)
    # the feet on the stage (from in front, just above the floor) and the whole body: is the
    # character standing on the floor, not floating or sunk
    feet = points(char, lambda b, m: bool(re.match(r"[LR]-(ankle|toe)", b)))
    if len(feet) >= 20:
        c = np.median(feet, axis=0)
        r = max(float(np.percentile(np.linalg.norm(feet - c, axis=1), 95)) * 1.6, 10.0)
        shots["feet"] = (c, r, turn(fwd, 25, 6), fwd)
    body = points(char, lambda b, m: True)
    if len(body) >= 50:
        lo, hi = body.min(0), body.max(0)
        c = (lo + hi) / 2
        shots["full"] = (c, float(np.linalg.norm(hi - lo)) * 0.55, turn(fwd, 20, 4), fwd)
    # the hips, thighs and knees (coat tails, kilts, skirts, the trousers' crotch) from the front
    # and from the side: the leg-hung cloth tears there when the legs part (a kick, a seated
    # drummer's spread knees)
    legs = points(char, lambda b, m: b in ("pelvis", "L-thigh", "R-thigh", "L-knee", "R-knee", "L-butt", "R-butt")
                  or b.startswith(CLOTH))
    if len(legs) >= 50:
        lo, hi = np.percentile(legs, 3, axis=0), np.percentile(legs, 97, axis=0)
        c = (lo + hi) / 2
        r = max(float(np.linalg.norm(hi - lo)) * 0.5, 8.0)
        shots["legs"] = (c, r, turn(fwd, 15, 6), fwd)
        shots["legs_side"] = (c, r, turn(fwd, 90, 6), fwd)
    # the hair (its meshes, named *_hair, or what bone_hair_* strands lead) with the head, from
    # behind and from the side: aimed at the head joint, so rigid and simulated hair compare
    hair = points(char, lambda b, m: (b.startswith("hair_") and not b.startswith(CLOTH)) or "_hair" in m.lower())
    if len(hair) >= 20 and head is not None:
        r = float(np.percentile(np.linalg.norm(hair - head, axis=1), 90))
        c = head + np.array([0.0, 0.0, -0.25 * r])
        shots["hair_back"] = (c, r * 1.25, turn(fwd, 160, 12), fwd)
        shots["hair_side"] = (c, r * 1.25, turn(fwd, 90, 5), fwd)
        shots["hair_front"] = (c, r * 1.25, turn(fwd, 20, 5), fwd)
    # the simulated cloth (GH2's skirts, coat tails, chains: bone_hair_cloth_* strands), from the
    # front and from behind, wide enough to take in the legs it swings against
    cloth = points(char, lambda b, m: b.startswith(CLOTH))
    if len(cloth) >= 20:
        c = np.median(cloth, axis=0)
        r = max(float(np.percentile(np.linalg.norm(cloth - c, axis=1), 90)) * 1.6, 8.0)
        shots["cloth_front"] = (c, r, turn(fwd, 25, 8), fwd)
        shots["cloth_back"] = (c, r, turn(fwd, 155, 8), fwd)
    return shots


# --- drawing ---

def look_camera(center, radius, direction, fov, aspect):
    half = math.tan(math.radians(fov) / 2) * (aspect if aspect < 1 else 1)
    dist = radius / half
    eye = np.asarray(center) + np.asarray(direction) * dist
    return eye


def project(p, eye, at, fov, w, h):
    """Pixel of world point p in --look's picture (ApplyLook's camera), or None behind it."""
    f = unit(np.asarray(at) - eye)
    r = unit(np.cross(f, [0, 0, 1]))
    u = np.cross(r, f)
    q = np.asarray(p) - eye
    z = q @ f
    if z <= 0:
        return None
    sx = 1 / math.tan(math.radians(fov) / 2)
    sy = sx * w / h
    x, y = (q @ r) * sx / z, (q @ u) * sy / z
    return ((x + 1) / 2 * w, (1 - y) / 2 * h)


def run(cmd):
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode:
        raise RuntimeError(f"{' '.join(cmd)}\n{p.stdout[-800:]}\n{p.stderr[-800:]}")
    return p.stdout


def mark(png, out, spots):
    from PIL import Image, ImageDraw
    im = Image.open(png).convert("RGB")
    d = ImageDraw.Draw(im)
    for (x, y), s in spots:
        rad = 14 if s > 6 else 10
        d.ellipse([x - rad, y - rad, x + rad, y + rad], outline=(255, 40, 40), width=3)
        d.text((x + rad + 2, y - 6), f"{s:.0f}x", fill=(255, 60, 60))
    im.save(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("captures", nargs="+")
    ap.add_argument("--label", default="venue")
    ap.add_argument("--gen", default=DEFAULT_GEN)
    ap.add_argument("--prefab-prefix", default="prefab_gh", help="index Milo files whose names start with this prefix")
    ap.add_argument("--replay", default=DEFAULT_REPLAY)
    ap.add_argument("--size", type=int, default=900)
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--stretch", type=float, default=3.0, help="mark edges stretched past this")
    ap.add_argument("--shots", default=",".join(SHOTS),
                    help="which close-ups: face, hand_L, hand_R, upper, hair_back, hair_side, hair_front, "
                         "cloth_front, cloth_back, legs, legs_side, feet, full")
    ap.add_argument("--white-vc", action="store_true",
                    help="draw the GH characters' meshes with white vertex colours (replay's --white-vc): "
                         "the same frame without tools/gh2/ao.py's occlusion, for an A/B")
    a = ap.parse_args()
    shots_wanted = a.shots.split(",")

    os.makedirs(os.path.join(a.out, a.label), exist_ok=True)
    meshes = milo_index(a.gen, os.path.join(a.out, "milo_index.json"), a.prefab_prefix)
    report_path = os.path.join(a.out, "report.json")
    report = json.load(open(report_path, encoding="utf-8")) if os.path.exists(report_path) else {}
    jobs = []
    for cap in a.captures:
        name = os.path.splitext(os.path.basename(cap))[0]
        dump_path = os.path.join(a.out, a.label, name + ".draws.json")
        run([a.replay, cap, os.path.join(a.out, a.label, name + ".game.png"), "--dump-draws", dump_path])
        dump = json.load(open(dump_path, encoding="utf-8"))
        cam_eye = dump.get("camera", {}).get("eye", [0, -500, 60])
        chars = identify(dump, meshes)
        # --white-vc: the GH characters' draws as glTFMilo wrote them (white vertex colours),
        # the same frame without tools/gh2/ao.py's occlusion
        white = sorted({d["mesh"] for ch in chars.values() for d, _ in ch["draws"]})
        for owner, ch in chars.items():
            prefab = ch["prefab"]
            meshes_report = []
            for d, m in ch["draws"]:
                c = d["checks"]
                names = [bone_name(b) for b in m["bones"]]
                worst = [{"stretch": round(e["stretch"], 2), "at": e["at"],
                          "bones": [names[b] if 0 <= b < len(names) else b for b in e["bones"]]}
                         for e in c["worst"]]
                meshes_report.append({"mesh": m["mesh"], "draw": d["index"], "stretch_max": round(c["stretch_max"], 2),
                                      "stretch_p99": round(c["stretch_p99"], 2), "edges_over_3x": c["edges_over_3x"],
                                      "edges_over_2x": c["edges_over_2x"], "weights_off": c["weights_off"],
                                      "worst": worst})
            meshes_report.sort(key=lambda r: -r["stretch_max"])
            key = f"{a.label}/{name}/{prefab}"
            report[key] = {"capture": cap, "owner": owner, "meshes": meshes_report, "shots": {}}
            spots_all = [(e["at"], e["stretch"]) for mr in meshes_report for e in mr["worst"]
                         if e["stretch"] > a.stretch]
            for shot, (center, radius, direction, _) in targets(ch, cam_eye).items():
                if shot not in shots_wanted:
                    continue
                fov = 30 if shot != "upper" else 40
                eye = look_camera(center, radius, direction, fov, 1.0)
                base = os.path.join(a.out, a.label, f"{name}_{prefab}_{shot}")
                spots = []
                for at, s in spots_all:
                    if np.linalg.norm(np.asarray(at) - center) > radius * 1.3:
                        continue
                    px = project(at, eye, center, fov, a.size, a.size)
                    if px and 0 <= px[0] < a.size and 0 <= px[1] < a.size:
                        spots.append((px, s))
                report[key]["shots"][shot] = {"png": base + ".png", "eye": eye.round(3).tolist(),
                                              "at": np.asarray(center).round(3).tolist(), "fov": fov,
                                              "marked": len(spots)}
                cmd = [a.replay, cap, base + ".png", "--size", f"{a.size}x{a.size}", "--look",
                       ",".join(f"{v:.4f}" for v in eye), ",".join(f"{v:.4f}" for v in center),
                       "--fov", str(fov)]
                if a.white_vc and white:
                    cmd += ["--white-vc", ",".join(white)]
                jobs.append((cmd, base, spots))
            print(f"{name}: {prefab} (owner {owner}, {len(ch['draws'])} meshes, "
                  f"{ch['unmatched']} other draws); worst stretch "
                  f"{meshes_report[0]['stretch_max'] if meshes_report else 0}x in "
                  f"{meshes_report[0]['mesh'] if meshes_report else '-'}", flush=True)

    def work(job):
        cmd, base, spots = job
        run(cmd)
        if spots:
            mark(base + ".png", base + ".marked.png", spots)
        return base

    with cf.ThreadPoolExecutor(a.jobs) as ex:
        for base in ex.map(work, jobs):
            print("  ", os.path.basename(base), flush=True)

    with open(report_path, "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1)
    write_text_report(report, os.path.join(a.out, "report.txt"))
    sheet(report, a.label, os.path.join(a.out, f"sheet_{a.label}.png"), a.stretch, shots=shots_wanted)
    for prefab in sorted({k.split("/")[2] for k in report}):
        sheet(report, None, os.path.join(a.out, f"sheet_{prefab}.png"), a.stretch, prefab=prefab,
              shots=shots_wanted)


def write_text_report(report, path):
    with open(path, "w", encoding="utf-8") as f:
        for key in sorted(report):
            r = report[key]
            f.write(f"{key}\n")
            for m in r["meshes"]:
                # !! a spike (an edge 6x its rest length), ! edges past 3x (a tear, or a mouth
                # opening wide), . past 2x
                flag = ("!!" if m["stretch_max"] >= 6 else "! " if m["edges_over_3x"]
                        else ". " if m["stretch_max"] >= 2 else "  ")
                f.write(f"  {flag} {m['mesh']:36s} max {m['stretch_max']:6.2f}x p99 {m['stretch_p99']:5.2f} "
                        f">3x {m['edges_over_3x']:4d} >2x {m['edges_over_2x']:4d} weights_off {m['weights_off']}")
                if m["edges_over_3x"]:
                    w = m["worst"][0]
                    f.write(f"  worst at {['%.1f' % v for v in w['at']]} bones {w['bones']}")
                f.write("\n")


def sheet(report, label, out, stretch, prefab=None, shots=SHOTS):
    """Rows of the shots (default the four): every character of one label (venue), or one character
    (`prefab`) in every venue."""
    from PIL import Image, ImageDraw
    rows = [(k, r) for k, r in sorted(report.items())
            if (prefab and k.endswith("/" + prefab)) or (not prefab and k.startswith(label + "/"))]
    if not rows:
        return
    tw = 300 if not prefab else 260
    sh = Image.new("RGB", (tw * len(shots), (tw + 18) * len(rows)), (16, 16, 16))
    d = ImageDraw.Draw(sh)
    for i, (k, r) in enumerate(rows):
        y = i * (tw + 18)
        tears = sum(m["edges_over_3x"] for m in r["meshes"])
        d.text((4, y + 2), f"{k}   edges >{stretch:g}x: {tears}", fill=(255, 220, 0))
        for j, shot in enumerate(shots):
            s = r["shots"].get(shot)
            if not s:
                continue
            p = s["png"][:-4] + ".marked.png" if s["marked"] else s["png"]
            if not os.path.exists(p):
                continue
            im = Image.open(p).convert("RGB").resize((tw, tw))
            sh.paste(im, (j * tw, y + 18))
            d.text((j * tw + 4, y + 20), shot, fill=(255, 255, 255))
    sh.save(out)
    print(out, sh.size)


if __name__ == "__main__":
    main()

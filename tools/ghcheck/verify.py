"""Checks that the clip reader and the rig match the game's data.

usage: verify.py [--png OUT.png]

1. Every CharClip under x_rb3/char parses to the exact end of its object, and every decoded
   quaternion is unit length (the 16-byte sample padding and the 16-byte uncompressed Vector3
   are both needed for that).
2. rotx/roty/rotz channels: the skeleton's rest angle (read back with the game's GetXAngle /
   GetZAngle) and the clips' values bend the same way (knees, elbows, fingers), which fixes
   the sign of RotateAboutZ.
3. The gender rest: RB3's own female hair and glasses resources are bound where rig.py's
   female rest (deform clip + viseme Base) puts their bones, not at skeleton.milo's.
4. --png: RB3's skeleton posed by a drum, a guitar and a mic clip, drawn as sticks (front and
   side), to eyeball that they look like a drummer, a guitarist and a singer.
"""
import argparse
import glob
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import rb3clip  # noqa: E402
import rig as rig_mod  # noqa: E402
from rb3clip import milo  # noqa: E402

CHAR = os.path.join(rb3clip.X_RB3, "char")


def check_parse():
    n = bad = 0
    qmin, qmax = 9.0, 0.0
    for f in glob.glob(os.path.join(CHAR, "**", "*.milo_xbox"), recursive=True):
        try:
            d = milo.MiloDir(f)
        except Exception:  # noqa: BLE001 - not every milo here is a clip set
            continue
        for nm in d.names("CharClip"):
            n += 1
            try:
                o = d.get(nm)
            except Exception as ex:  # noqa: BLE001
                print("  FAIL", os.path.relpath(f, CHAR), nm, ex)
                bad += 1
                continue
            if o.get("_left"):
                print("  LEFTOVER", os.path.relpath(f, CHAR), nm, o["_left"])
                bad += 1
            for s in (o["full"], o["one"]):
                if s.quat.size:
                    q = np.linalg.norm(s.quat, axis=-1)
                    qmin, qmax = min(qmin, q.min()), max(qmax, q.max())
    print(f"1. {n} clips, {bad} bad; |quat| {qmin:.5f}..{qmax:.5f}")
    return bad == 0 and qmin > 0.999 and qmax < 1.001


def check_rot_sign(rig):
    vals = {}
    for f in glob.glob(os.path.join(CHAR, "main", "anim", "*", "body", "female", "gen", "*.milo_xbox")):
        for c in rb3clip.load_clipset(f).values():
            for s in (c.full, c.one):
                for k, ch in enumerate(s.channels[s.counts[3]:s.counts[6]]):
                    vals.setdefault(ch, []).extend(s.rot[:, k].tolist())
    agree = total = 0
    for ch, v in vals.items():
        b = rb3clip.bone_of(ch)
        if b not in rig.rest:
            continue
        ax = rb3clip.channel_type(ch) - 3
        rest = rb3clip.get_angle(ax, rig.rest[b][:3, :3])
        if abs(rest) < 0.05:
            continue
        total += 1
        agree += np.sign(np.median(v)) == np.sign(rest)
    print(f"2. rot channels whose clip median bends the same way as the rest angle: {agree}/{total}")
    return agree == total


def check_gender_rest(rig):
    ok = True
    for pat in ("hair/female/gen/*resource*.milo_xbox", "glasses/female/gen/*resource*.milo_xbox"):
        f = sorted(glob.glob(os.path.join(CHAR, "main", pat)))[0]
        d = milo.MiloDir(f)
        gr = rig.worlds(rig.game_rest("female"))
        ds, dg = [], []
        for nm in d.names("Mesh"):
            m = d.get(nm)
            for b, off in m["bones"]:
                if b in rig.rest_world:
                    bw = np.linalg.inv(off) @ m["world"]
                    ds.append(np.linalg.norm(bw[3, :3] - rig.rest_world[b][3, :3]))
                    dg.append(np.linalg.norm(bw[3, :3] - gr[b][3, :3]))
        print(f"3. {os.path.basename(f)}: bones off skeleton.milo's rest by up to {max(ds):.2f} in, "
              f"off the female rest by up to {max(dg):.3f} in")
        ok &= max(dg) < 0.1
    return ok


STICKS = ["pelvis", "spine1", "spine2", "spine3", "neck", "head", "L-clavicle", "L-upperArm", "L-foreArm",
          "L-hand", "L-middlefinger01", "R-clavicle", "R-upperArm", "R-foreArm", "R-hand",
          "R-middlefinger01", "L-thigh", "L-knee", "L-ankle", "L-toe", "R-thigh", "R-knee", "R-ankle", "R-toe"]


def stick_png(rig, path):
    from PIL import Image, ImageDraw
    cases = [("drum", "drum/body/female/gen/medium_rocker.milo_xbox"),
             ("guitar", "guitar/body/female/gen/medium_rocker.milo_xbox"),
             ("mic", "mic/body/female/gen/medium_rocker.milo_xbox")]
    panels = []
    for label, rp in cases:
        cs = rb3clip.load_clipset(os.path.join(CHAR, "main", "anim", rp))
        nm = sorted(n for n in cs if "idle" not in n)[0]
        c = cs[nm]
        w = rig.pose("female", body=c.channel_values(c.nframes // 2))
        for view in ("front", "side"):
            im = Image.new("RGB", (260, 320), (255, 255, 255))
            dr = ImageDraw.Draw(im)

            def pt(n):
                p = w[f"bone_{n}.mesh"][3, :3]
                x = -p[0] if view == "front" else p[1]
                return 130 + 3.2 * x, 300 - 3.6 * (p[2] - 0)

            for n in STICKS:
                b = f"bone_{n}.mesh"
                par = rig.parent.get(b)
                while par is not None and par.replace("bone_", "").replace(".mesh", "") not in STICKS:
                    par = rig.parent.get(par)
                if par is None:
                    continue
                col = (200, 0, 0) if n.startswith("L-") else (0, 0, 200) if n.startswith("R-") else (0, 0, 0)
                dr.line([pt(n), pt(par.replace("bone_", "").replace(".mesh", ""))], fill=col, width=3)
            dr.text((4, 4), f"{label} {nm} f{c.nframes // 2} {view}", fill=(0, 0, 0))
            panels.append(np.asarray(im))
    Image.fromarray(np.concatenate(panels, 1)).save(path)
    print("4. stick figures:", path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--png")
    a = ap.parse_args()
    rig = rig_mod.Rig()
    ok = check_parse()
    ok &= check_rot_sign(rig)
    ok &= check_gender_rest(rig)
    if a.png:
        stick_png(rig, a.png)
    print("all checks passed" if ok else "SOME CHECKS FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())

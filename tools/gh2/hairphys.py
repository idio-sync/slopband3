"""Hair physics for the converted Guitar Hero characters: simulated CharHair strands with
Rock Band 3's collision volumes, for glTFMilo's milos (the converters' `--hair physics`).

glTFMilo turns joints named `bone_hair_*` that weight a mesh into one CharHair (`hair.hair`)
but leaves every strand's hookup flags at 0, so the hair collides with nothing, tapers the
points' radii to 0, and writes only empty sphere CharCollides. This module does the rest:

1. Strand frames for the exporter (`chain_frames`): each hair joint bound with its Y axis
   along its segment (the next joint, or the tip's mesh for the last), as CharHair::Simulate
   sets the bones (Y along the strand, Z = previous X x Y, X = Y x Z), so the simulated bones
   start where the mesh was bound.
2. A spec (`build_spec`, written beside the glb as `<prefab>.hair.json`): the physics (RB3's
   male long hair, `male_hair_long_resource.milo`), each strand's points, radii and hookup
   flags (which collides it may touch, RB3's flag bits), and CharCollides fitted to the
   character from RB3's own (`fit_collides`).
3. `patch` (CLI `patch <milo> <spec>`): rewrites glTFMilo's `hair.hair` from the spec and adds
   the CharCollides to the milo.

How the game uses them (the public decompilation github.com/DarkRTA/rb3 as a reference, and
band3's recompiled CharHair::Hookup at 0x823A6B00): BandCharacter::AddObject gathers every
CharCollide of the character's outfit dirs and hands them, sorted by radius, to each CharHair
(`Hookup(list)`). A strand keeps a collide when `collide.flags & strand.hookup_flags` and,
per point, when the collide's surface is within that point's reach (its distance down the
strand plus max(radius, outer radius)). RB3's own collides live in the head milo
(`head/<gender>/gen/head.milo`: face 0x40 and nose 0x40 cigars, forehead 0x04 and head 0x08
spheres on bone_head, neck 0x80 cigar on bone_neck) and in each torso (back 0x01, chest 0x02
spheres on spine3, shoulder cigars on the clavicles and arm cigars on the upper arms: left
0x10, right 0x20; jackets add a collar sphere 0x81). A headless prefab has neither, so the
character's milo must carry its own: the same set, fitted to its body (`fit_collides`).

Hair strands (RB3's long hair): back strands hook 0xB9 (back, head, both shoulders, neck),
side strands neck, face, their shoulder and head, front strands also the forehead and chest.
Point radius 1.0 (outer 2.0) on back and side strands, 0.5 (1.5) at the front.

Shapes (CharCollide): 1 sphere (radius r0), 3 cigar: along the collide's X axis from l0 to l1,
radius r0 at l0 to r1 at l1. RB3's templates are read from the RB3 extract at run time (the
head and the naked torso of the character's gender, plus a jacket's collar), as the other
tools read skeleton.milo; nothing of the game is kept here.
"""
import argparse
import json
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import milo  # noqa: E402

RB3_CHAR = r"C:\Users\Virtual\Desktop\rb-imports\extract\x_rb3\char\main"

# CharCollide flag bits as RB3's head and torso collides use them
F_BACK, F_CHEST, F_FOREHEAD, F_HEAD, F_LEFT, F_RIGHT, F_FACE, F_NECK = 1, 2, 4, 8, 0x10, 0x20, 0x40, 0x80
# strand hookup flags by where the strand hangs (RB3's long hair: back 0xB9, side and front
# strands neck + face + their shoulder, the fronts also forehead + chest)
HOOKUP = {
    "back": F_BACK | F_HEAD | F_LEFT | F_RIGHT | F_NECK,
    "side_L": F_NECK | F_FACE | F_LEFT | F_HEAD | F_CHEST,
    "side_R": F_NECK | F_FACE | F_RIGHT | F_HEAD | F_CHEST,
    "front_L": F_NECK | F_FACE | F_LEFT | F_HEAD | F_FOREHEAD | F_CHEST,
    "front_R": F_NECK | F_FACE | F_RIGHT | F_HEAD | F_FOREHEAD | F_CHEST,
}
POINT_RADIUS = {"back": (1.0, 2.0), "side": (1.0, 2.0), "front": (0.5, 1.5)}
# RB3's male long hair (char/main/hair/male/gen/male_hair_long_resource.milo, hair_long.hair)
PHYSICS = {"stiffness": 0.1, "torsion": 0.8, "inertia": 0.5, "gravity": 1.0, "weight": 0.7,
           "friction": 0.0, "min_slack": 0.0, "max_slack": 0.0}
WIND = "world.wind"

# RB3's collide sources per gender, files under char/main: (collides' file, which of them (None:
# all), the file and mesh they're fitted against). The torso's are the naked torso's; a
# jacket adds the collar (on spine3, the back and neck strands' 0x81). The female naked torso
# has no collides and her jackets' inlined ones don't read yet: female characters get the
# head's alone for now.
SOURCES = {
    "male": [("head/male/gen/head.milo_xbox", None, "head/male/gen/head.milo_xbox", "head.mesh"),
             ("torso/male/gen/male_torso_naked.milo_xbox", None,
              "torso/male/gen/male_torso_naked.milo_xbox", "torso_naked.1.mesh"),
             ("torso/male/gen/alexjacket_leather.milo_xbox", ("collar.coll",),
              "torso/male/gen/male_torso_naked.milo_xbox", "torso_naked.1.mesh")],
    "female": [("head/female/gen/head.milo_xbox", None, "head/female/gen/head.milo_xbox", "head.mesh")],
}


# ---------------------------------------------------------------- RB3's objects

def read_collide(r, dir_ver=28):
    """CharCollide rev 7: Object, RndTransformable, shape, radii and lengths, flags, the
    deform mesh and its sphere vertices (CharCollide::Load)."""
    rev, alt = milo.revision(r)
    c = {"rev": rev, "alt": alt}
    c.update(milo.object_fields(r, dir_ver))
    t = milo.read_trans(r, dir_ver, standalone=False)
    c.update({"trans_rev": t["trans_rev"], "local": t["local"], "world": t["world"],
              "parent": t.get("parent", ""), "constraint": t.get("constraint", 0),
              "target": t.get("target", ""), "preserve_scale": t.get("preserve_scale", False)})
    c["shape"] = r.i32()
    c["r0"] = r.f32()
    c["l0"], c["l1"] = r.f32(), r.f32()
    c["flags"] = r.u32()
    c["cur_r0"], c["r1"], c["cur_r1"] = r.f32(), r.f32(), r.f32()
    c["cur_l0"], c["cur_l1"] = r.f32(), r.f32()
    c["xfm"] = r.floats(12)
    c["mesh"] = r.sym()
    c["spheres"] = [(r.i32(), r.floats(3)) for _ in range(8)]
    c["digest"] = r.raw(20)
    c["ybias"] = r.boolean()
    return c


def read_hair(r, dir_ver=28):
    """CharHair rev 11 (CharHair::Load): physics, strands of points, simulate, wind."""
    rev, alt = milo.revision(r)
    start = r.p
    milo.object_fields(r, dir_ver)
    h = {"rev": rev, "alt": alt, "object_bytes": bytes(r.b[start:r.p])}
    for k in ("stiffness", "torsion", "inertia", "gravity", "weight", "friction", "min_slack", "max_slack"):
        h[k] = r.f32()
    h["strands"] = []
    for _ in range(r.u32()):
        s = {"root": r.sym(), "angle": r.f32(), "points": []}
        for _ in range(r.u32()):
            s["points"].append({"pos": r.floats(3), "bone": r.sym(), "length": r.f32(),
                                "radius": r.f32(), "outer": r.f32(), "side": r.f32(),
                                "reset": r.floats(3)})
        s["base"], s["root_mat"] = r.floats(9), r.floats(9)
        s["hookup"] = r.u32()
        h["strands"].append(s)
    h["simulate"] = r.boolean()
    h["wind"] = r.sym()
    return h


def _old_gen_points(chunk, e=">"):
    """Positions and dominant bone names of an RB3 stock mesh (Mesh rev 37/38 with the
    old-gen 88-byte vertices: f32 position, normal, colour[4], uv[2], weights[4], u16 bone
    indices[4], tangent[4]; then faces, groups and the bone list)."""
    r = milo.Reader(chunk, e)
    milo.revision(r)
    milo.object_fields(r, 28)
    milo.read_trans(r, 28, standalone=False)
    milo.read_drawable(r, 28)
    r.sym(), r.sym(), r.u32(), r.u32()
    stack = 1
    while stack:
        stack -= 1
        if r.u8():
            r.floats(4)
            stack += 2
    n = r.u32()
    if r.boolean():
        raise ValueError("next-gen vertices: use milo.read_mesh")
    raw = r.raw(n * 88)
    f = np.frombuffer(raw, dtype=e + "f4").reshape(n, 22)
    idx = np.frombuffer(raw, dtype=e + "u2").reshape(n, 44)[:, 32:36]
    nf = r.u32()
    r.raw(nf * 6)
    r.raw(r.u32())
    nb = r.u32()
    names = []
    for _ in range(nb):
        names.append(r.sym())
        r.matrix()
    w = f[:, 12:16]
    dom = idx[np.arange(n), np.argmax(w, axis=1)]
    return f[:, :3].astype(np.float64), [names[i] if i < len(names) else "" for i in dom]


def _object_tables(b, e=">"):
    """Every object table in a decompressed milo, the top level's and inlined subdirs': a list
    of (offset after the table, [(type, name)])."""
    import re
    name_ok = re.compile(rb"^[A-Za-z][A-Za-z0-9_]*$")
    out, seen_end = [], 0
    for m in re.finditer(rb"\x00\x00\x00\x0bCharCollide", b):
        i = m.start()
        if i < seen_end:
            continue
        for p in range(i - 4, max(0, i - 400000), -1):
            n = struct.unpack_from(e + "I", b, p)[0]
            if not 0 < n < 4000:
                continue
            q, ents, ok = p + 4, [], True
            for _ in range(n):
                if q + 4 > len(b):
                    ok = False
                    break
                ln = struct.unpack_from(e + "I", b, q)[0]
                t = b[q + 4:q + 4 + ln]
                if not 0 < ln < 40 or not name_ok.match(t):
                    ok = False
                    break
                q += 4 + ln
                ln2 = struct.unpack_from(e + "I", b, q)[0]
                if ln2 >= 200:
                    ok = False
                    break
                ents.append((t.decode(), b[q + 4:q + 4 + ln2].decode("latin-1")))
                q += 4 + ln2
            if ok and q > i:
                out.append((q, ents))
                seen_end = q
                break
    return out


def rb3_collides(path, names=None):
    """{name: collide} of an RB3 milo, from its top-level table and any inlined subdir's."""
    with open(path, "rb") as f:
        _, b = milo.decompress(f.read())
    out = {}
    for q, ents in _object_tables(b):
        chunks = b[q:].split(milo.MARKER)
        for (t, nm), c in zip(ents, chunks[1:]):
            if t == "CharCollide" and (names is None or nm in names) and nm not in out:
                out[nm] = read_collide(milo.Reader(c, ">"))
    return out


def rb3_templates(gender, rb3_char=RB3_CHAR):
    """RB3's collides for a character of this gender with the reference points they were made
    for: [(collide name, collide, points, dominant bones)] (points in the gender's rest, as the
    collides' world matrices are)."""
    out, meshes = [], {}
    for rel, names, mrel, mesh in SOURCES[gender]:
        cs = rb3_collides(os.path.join(rb3_char, *rel.split("/")), names)
        if (mrel, mesh) not in meshes:
            d = milo.MiloDir(os.path.join(rb3_char, *mrel.split("/")))
            meshes[mrel, mesh] = _old_gen_points(d.data[mesh])
        pts, dom = meshes[mrel, mesh]
        for nm, c in sorted(cs.items()):
            out.append((nm, c, pts, dom))
    return out


# ---------------------------------------------------------------- fitting

def region(parent, joint, ancestors):
    """Whether a vertex led by `joint` belongs to the body part a collide on `parent` covers."""
    if parent == "bone_head.mesh":
        return joint == parent or parent in ancestors(joint)
    for side in ("L", "R"):
        if parent == f"bone_{side}-upperArm.mesh":
            return joint in (parent, f"bone_{side}-upperTwist1.mesh", f"bone_{side}-upperTwist2.mesh")
    return joint == parent


def _seg_dist(p, a, b):
    d = b - a
    t = ((p - a) @ d) / max(float(d @ d), 1e-9)
    return np.linalg.norm(p - (a + np.clip(t, 0, 1)[:, None] * d), axis=1), t


def clavicle_region(parent, worlds, points, dominant):
    """The shoulder top a clavicle's cigar covers: RB3's meshes lead no vertex with the
    clavicle, so take the vertices nearer the clavicle's segment (clavicle -> upper arm joint)
    than the spine's (spine3 -> neck) and the upper arm's (-> forearm), within 8 in."""
    side = parent[5]
    p = lambda j: worlds[j][3, :3]
    dc, t = _seg_dist(points, p(parent), p(f"bone_{side}-upperArm.mesh"))
    ds, _ = _seg_dist(points, p("bone_spine3.mesh"), p("bone_neck.mesh"))
    da, _ = _seg_dist(points, p(f"bone_{side}-upperArm.mesh"), p(f"bone_{side}-foreArm.mesh"))
    skip = np.array(["head" in j or "hand" in j or "finger" in j or "thumb" in j for j in dominant])
    return (dc < 8.0) & (dc <= ds) & (dc <= da) & (t > -0.2) & (t < 1.0) & ~skip


def _local(points, world):
    return (np.c_[points, np.ones(len(points))] @ np.linalg.inv(world))[:, :3]


def surface_distance(c, world, pts):
    """Signed distance of points to a collide (negative inside); world = its world matrix."""
    cen = world[3, :3]
    ax = world[0, :3] / np.linalg.norm(world[0, :3])
    v = pts - cen
    if c["shape"] in (3, 4):
        lo, hi = c["l0"], c["l1"]
        s = np.clip(v @ ax, lo, hi)
        rr = c["r0"] + (c["r1"] - c["r0"]) * (s - lo) / max(hi - lo, 1e-6)
        return np.linalg.norm(v - s[:, None] * ax, axis=1) - rr
    return np.linalg.norm(v, axis=1) - c["r0"]


def fit_collides(templates, rb3_world, ancestors_rb3, char_world, points, dominant, ancestors_char,
                 note=print):
    """RB3's collides moved onto the character: per collide, in its parent bone's frame, the
    body part's extents (the 5th-95th percentile of the vertices that bone leads, RB3's
    reference mesh against the character's mesh) give a per-axis scale and centre; the
    collide's centre is mapped through them, its length along its axis scaled by the axis
    scale and its radii by the mean scale across it. Orientation and flags are RB3's."""
    out = []
    for nm, c, rpts, rdom in templates:
        par = c["parent"]
        if par not in char_world or par not in rb3_world:
            note(f"collide {nm}: parent {par} not bound; skipped")
            continue
        if "clavicle" in par:
            rsel = clavicle_region(par, rb3_world, rpts, rdom)
            csel = clavicle_region(par, char_world, points, dominant)
        else:
            rsel = np.array([region(par, j, ancestors_rb3) for j in rdom])
            csel = np.array([region(par, j, ancestors_char) for j in dominant])
        if rsel.sum() < 20 or csel.sum() < 20:
            note(f"collide {nm}: too few vertices on {par} (RB3 {rsel.sum()}, character {csel.sum()}); skipped")
            continue
        rq = _local(rpts[rsel], rb3_world[par])
        cq = _local(points[csel], char_world[par])
        rlo, rhi = np.percentile(rq, 5, axis=0), np.percentile(rq, 95, axis=0)
        clo, chi = np.percentile(cq, 5, axis=0), np.percentile(cq, 95, axis=0)
        s = np.clip((chi - clo) / np.maximum(rhi - rlo, 0.5), 0.5, 3.0)
        loc = np.array(c["local"], float)
        pos = (clo + chi) / 2 + (loc[3, :3] - (rlo + rhi) / 2) * s
        axes = loc[:3, :3] / np.linalg.norm(loc[:3, :3], axis=1, keepdims=True)
        along = float(np.linalg.norm(axes[0] * s))
        across = float(np.sqrt((np.linalg.norm(axes[1] * s) ** 2 + np.linalg.norm(axes[2] * s) ** 2) / 2))
        rad = across if c["shape"] in (3, 4) else float(np.mean(s))
        new = dict(name=nm, parent=par, shape=c["shape"], flags=c["flags"],
                   r0=c["r0"] * rad, r1=c["r1"] * rad, l0=c["l0"] * along, l1=c["l1"] * along)
        nl = loc.copy()
        nl[3, :3] = pos
        new["local"] = nl
        new["world"] = nl @ char_world[par]
        # how much of the body part each one holds inside: RB3's on its mesh, ours on ours
        rin = float(np.mean(surface_distance(c, np.asarray(c["world"], float), rpts[rsel]) < 0))
        cin = float(np.mean(surface_distance(new, new["world"], points[csel]) < 0))
        new["fit"] = {"scale": [round(float(x), 3) for x in s], "rb3_inside": round(rin, 3),
                      "inside": round(cin, 3), "rb3": {k: round(float(c[k]), 3) for k in ("r0", "r1", "l0", "l1")}}
        note(f"collide {nm} on {par[5:-5]}: shape {c['shape']} flags {c['flags']:#04x} r {new['r0']:.2f}/{new['r1']:.2f} "
             f"l {new['l0']:.2f}/{new['l1']:.2f} (RB3 r {c['r0']:.2f}/{c['r1']:.2f} l {c['l0']:.2f}/{c['l1']:.2f}; "
             f"part scale {np.round(s, 2).tolist()}); body part inside: RB3 {rin:.0%}, ours {cin:.0%}")
        out.append(new)
    return out


# ---------------------------------------------------------------- strands

def chain_frames(positions, tip_dir, x_ref=(1.0, 0.0, 0.0)):
    """World matrices for a hair chain bound as CharHair simulates it: joint k at positions[k]
    with Y towards joint k+1 (the last along tip_dir), X from x_ref for the root (made
    perpendicular to Y), then Z_k = X_(k-1) x Y_k normalised and X_k = Y_k x Z_k (as
    CharHair::DoReset carries the frame down the strand)."""
    pos = [np.asarray(p, float) for p in positions]
    out, x_prev = [], np.asarray(x_ref, float)
    for k, p in enumerate(pos):
        y = (pos[k + 1] - p) if k + 1 < len(pos) else np.asarray(tip_dir, float)
        y = y / np.linalg.norm(y)
        z = np.cross(x_prev, y)
        if np.linalg.norm(z) < 1e-4:   # x_ref along the strand: take any perpendicular
            z = np.cross(np.array([0.0, 1.0, 0.0]), y)
        z /= np.linalg.norm(z)
        x = np.cross(y, z)
        m = np.eye(4)
        m[0, :3], m[1, :3], m[2, :3], m[3, :3] = x, y, z, p
        out.append(m)
        x_prev = x
    return out


def tip_extent(joint_pos, prev_dir, pts, wts, min_len=1.0):
    """Direction and length past a chain's last joint, from the vertices it leads (weight >=
    0.3): their weighted mean direction (or the last segment's), and the 90th percentile of
    their distance along it."""
    sel = wts >= 0.3
    d = None
    if sel.sum() >= 3:
        v = pts[sel] - joint_pos
        mean = (v * wts[sel, None]).sum(0)
        if np.linalg.norm(mean) > 1e-3:
            d = mean / np.linalg.norm(mean)
    if d is None:
        d = np.asarray(prev_dir, float) / np.linalg.norm(prev_dir)
    if prev_dir is not None:
        pd = np.asarray(prev_dir, float) / np.linalg.norm(prev_dir)
        if d @ pd < 0.5:    # don't fold back on the strand: lean on the last segment
            d = (d + pd) / np.linalg.norm(d + pd)
    ln = float(np.percentile((pts[sel] - joint_pos) @ d, 90)) if sel.sum() >= 3 else min_len
    return d, max(ln, min_len)


def strand_kind(points, head_world):
    """back, side_L/R or front_L/R from where the strand's points sit around the head joint
    (character facing +Y, its left at -X)."""
    hp = head_world[3, :3]
    rel = np.mean(np.asarray(points) - hp, axis=0)
    side = "L" if rel[0] < 0 else "R"
    if rel[1] > 2.5:
        return f"front_{side}"
    if rel[1] < -1.0 and abs(rel[0]) < 3.0:
        return "back"
    return f"side_{side}"


def build_spec(chains, worlds, root_parent, tips, head_world, collides, physics=None, note=print):
    """The spec patch() applies: chains = [[joint, ...]] root first; worlds = bind world of
    every hair joint and of root_parent; tips = {last joint: length past it}."""
    phys = dict(PHYSICS, **(physics or {}))
    rp_inv = np.linalg.inv(worlds[root_parent])
    strands = []
    for ch in chains:
        pts = []
        for k, j in enumerate(ch):
            w = worlds[j]
            if k + 1 < len(ch):
                p = worlds[ch[k + 1]][3, :3]
                ln = float(np.linalg.norm(p - w[3, :3]))
            else:
                ln = tips[j]
                p = w[3, :3] + w[1, :3] * ln
            pts.append({"bone": j, "pos": p, "length": ln})
        kind = strand_kind([q["pos"] for q in pts], head_world)
        r, o = POINT_RADIUS[kind.split("_")[0]]
        root_local = worlds[ch[0]] @ rp_inv
        strands.append({
            "kind": kind, "root": ch[0], "hookup": HOOKUP[kind],
            "root_mat": [float(x) for x in root_local[:3, :3].reshape(-1)],
            "points": [{"bone": q["bone"], "pos": [float(x) for x in q["pos"]], "length": q["length"],
                        "radius": r, "outer": o,
                        "reset": [float(x) for x in (np.r_[q["pos"], 1.0] @ rp_inv)[:3]]} for q in pts]})
        note(f"hair strand {ch[0]} ({kind}, hookup {HOOKUP[kind]:#04x}): {len(ch)} points, lengths "
             + ", ".join(f"{q['length']:.2f}" for q in pts))
    spec = {"format": "band3-hair-1", "physics": phys, "wind": WIND, "strands": strands,
            "collides": [{k: (np.asarray(v).reshape(-1).tolist() if k in ("local", "world") else v)
                          for k, v in c.items()} for c in collides]}
    fit_to_rest(spec, note)
    clearance(spec, note)
    return spec


def fit_to_rest(spec, note=print, floor=0.6, margin=0.05):
    """The hair rests where its mesh was modelled: a collide that holds a hair point of a
    strand hooked to it (its radius included) at the bind is bigger there than the body the
    hair lay on. Shrink its radii (both ends of a cigar alike) until the point clears it, to
    no less than `floor` of the fitted size, so the first simulated frames don't push the
    hair off the body."""
    for c in spec["collides"]:
        w = np.asarray(c["world"], float).reshape(4, 4)
        f = 1.0
        for s in spec["strands"]:
            if not c["flags"] & s["hookup"]:
                continue
            for p in s["points"]:
                pos = np.asarray([p["pos"]], float)
                d = float(surface_distance(c, w, pos)[0]) - p["radius"]
                if d >= 0:
                    continue
                # the radius at the point (a cigar's tapers along its axis)
                r_here = float(surface_distance(dict(c, r0=0.0, r1=0.0), w, pos)[0]) - \
                    float(surface_distance(c, w, pos)[0])
                f = min(f, max(floor, (r_here + d - margin) / max(r_here, 1e-6)))
        if f < 1.0:
            note(f"collide {c['name']}: radii x{f:.2f} to let the hair rest where it was modelled "
                 f"(r {c['r0']:.2f}/{c['r1']:.2f} -> {c['r0'] * f:.2f}/{c['r1'] * f:.2f})")
            c["r0"] *= f
            c["r1"] *= f
            c.setdefault("fit", {})["rest_shrink"] = round(f, 3)


def clearance(spec, note=print):
    """Each hair point's distance from the surface of every collide its strand hooks, at the
    bind, less the point's radius: negative = the first simulated frame pushes it out."""
    worst = []
    for s in spec["strands"]:
        for k, p in enumerate(s["points"]):
            for c in spec["collides"]:
                if not c["flags"] & s["hookup"]:
                    continue
                w = np.asarray(c["world"], float).reshape(4, 4)
                d = float(surface_distance(c, w, np.asarray([p["pos"]]))[0]) - p["radius"]
                if d < 0:
                    worst.append((d, p["bone"], c["name"]))
    worst.sort()
    spec["rest_overlaps"] = [{"point": b, "collide": c, "depth": round(-d, 2)} for d, b, c in worst]
    if worst:
        note("hair points inside a collide at the bind (in, radius included): " +
             ", ".join(f"{b} in {c} {-d:.2f}" for d, b, c in worst[:12]))
    else:
        note("hair points clear of every collide they hook at the bind")


# ---------------------------------------------------------------- writing the milo

class Writer:
    def __init__(self, e=">"):
        self.e, self.b = e, bytearray()

    def u32(self, v):
        self.b += struct.pack(self.e + "I", v)

    def i32(self, v):
        self.b += struct.pack(self.e + "i", v)

    def f32(self, *v):
        self.b += struct.pack(f"{self.e}{len(v)}f", *v)

    def u8(self, v):
        self.b += struct.pack("B", v)

    def sym(self, s):
        raw = s.encode("latin-1")
        self.u32(len(raw))
        self.b += raw

    def matrix(self, m):
        m = np.asarray(m, float).reshape(4, 4)
        self.f32(*m[0, :3], *m[1, :3], *m[2, :3], *m[3, :3])


def write_hair(h, e=">"):
    w = Writer(e)
    w.u32(h["rev"] | (h["alt"] << 16))
    w.b += h["object_bytes"]
    for k in ("stiffness", "torsion", "inertia", "gravity", "weight", "friction", "min_slack", "max_slack"):
        w.f32(h[k])
    w.u32(len(h["strands"]))
    for s in h["strands"]:
        w.sym(s["root"])
        w.f32(s["angle"])
        w.u32(len(s["points"]))
        for p in s["points"]:
            w.f32(*p["pos"])
            w.sym(p["bone"])
            w.f32(p["length"], p["radius"], p["outer"], p["side"])
            w.f32(*p["reset"])
        w.f32(*s["base"])
        w.f32(*s["root_mat"])
        w.u32(s["hookup"])
    w.u8(1 if h["simulate"] else 0)
    w.sym(h["wind"])
    return bytes(w.b)


def write_collide(c, obj_bytes, trans, e=">"):
    """CharCollide rev 7; obj_bytes = the Object fields as another object of the milo has
    them, trans = (rev, constraint, target, preserve_scale) of the milo's Trans objects."""
    w = Writer(e)
    w.u32(7)
    w.b += obj_bytes
    rev, constraint, target, keep = trans
    w.u32(rev)
    w.matrix(c["local"])
    w.matrix(c["world"])
    w.u32(constraint)
    w.sym(target)
    w.u8(1 if keep else 0)
    w.sym(c["parent"])
    w.i32(c["shape"])
    w.f32(c["r0"], c["l0"], c["l1"])
    w.u32(c["flags"])
    w.f32(c["r0"], c["r1"], c["r1"], c["l0"], c["l1"])    # current radii and lengths = the originals
    w.matrix(np.eye(4))
    w.sym("")                                              # no deform mesh: the shape is fixed
    for _ in range(8):
        w.i32(0)
        w.f32(0.0, 0.0, 0.0)
    w.b += bytes(20)
    w.u8(0)
    return bytes(w.b)


def _split(path):
    with open(path, "rb") as f:
        raw = f.read()
    magic, start, nblk, _ = struct.unpack_from("<IIII", raw, 0)
    if magic != 0xCABEDEAF:
        raise ValueError(f"{path}: not an uncompressed milo (glTFMilo's output)")
    sizes = list(struct.unpack_from(f"<{nblk}I", raw, 16))
    if any(s & 0xFF000000 for s in sizes):
        raise ValueError("block flags not expected in an uncompressed milo")
    return raw[:start], start, sizes, raw[start:start + sum(sizes)]


def patch(milo_path, spec, out_path=None, note=print):
    """Rewrite the milo's CharHair from the spec and add its CharCollides (in place unless
    out_path). The block table keeps its boundaries; the new collides go in a block of their
    own at the end."""
    out_path = out_path or milo_path
    head, start, sizes, b = _split(milo_path)
    e = ">"
    r = milo.Reader(b, e)
    if r.u32() != 28:
        raise ValueError("milo v28 expected")
    r.sym(), r.sym()
    count_at = r.p
    r.u32(), r.u32()
    n = r.u32()
    ents = [(r.sym(), r.sym()) for _ in range(n)]
    table_end = r.p
    # object ranges: the dir's own data, then each object, each ending in the marker
    ranges, p = [], table_end
    for _ in range(n + 1):
        q = b.find(milo.MARKER, p)
        if q < 0:
            raise ValueError("fewer objects than the table lists")
        ranges.append((p, q + 4))
        p = q + 4
    if p != len(b):
        raise ValueError(f"{len(b) - p} bytes after the last object")
    names = [nm for _, nm in ents]
    hairs = [i for i, (t, _) in enumerate(ents) if t == "CharHair"]
    if len(hairs) != 1:
        raise ValueError(f"{len(hairs)} CharHair objects (glTFMilo writes one when bone_hair_* joints weight a mesh)")
    hi = hairs[0]
    ha, hb = ranges[hi + 1]
    h = read_hair(milo.Reader(b[ha:hb - 4], e))
    # glTFMilo's strands must be the spec's (same roots, same bones in order)
    have = {s["root"]: [p["bone"] for p in s["points"]] for s in h["strands"]}
    want = {s["root"]: [p["bone"] for p in s["points"]] for s in spec["strands"]}
    if have != want:
        raise ValueError(f"glTFMilo's strands {have} are not the spec's {want}")
    for k, v in spec["physics"].items():
        h[k] = float(v)
    h["wind"] = spec.get("wind", h["wind"])
    h["simulate"] = True
    h["strands"] = []
    for s in spec["strands"]:
        h["strands"].append({
            "root": s["root"], "angle": 0.0, "base": s["root_mat"], "root_mat": s["root_mat"],
            "hookup": s["hookup"],
            "points": [{"pos": p["pos"], "bone": p["bone"], "length": p["length"], "radius": p["radius"],
                        "outer": p["outer"], "side": -1.0, "reset": p["reset"]} for p in s["points"]]})
    hair_bytes = write_hair(h, e) + milo.MARKER
    check = read_hair(milo.Reader(hair_bytes[:-4], e))
    assert [len(s["points"]) for s in check["strands"]] == [len(s["points"]) for s in spec["strands"]]

    # Object fields and Trans layout as the milo's own (glTFMilo's) Trans objects have them
    tname = next(nm for t, nm in ents if t == "Trans")
    ti = names.index(tname)
    tchunk = b[ranges[ti + 1][0]:ranges[ti + 1][1] - 4]
    tr = milo.Reader(tchunk, e)
    milo.revision(tr)
    o0 = tr.p
    milo.object_fields(tr, 28)
    obj_bytes = bytes(tchunk[o0:tr.p])
    t = milo.read_trans(milo.Reader(tchunk, e), 28, standalone=True)
    trans = (t["trans_rev"], t.get("constraint", 0), t.get("target", ""), t.get("preserve_scale", False))
    new_ents, new_objs = [], bytearray()
    for c in spec["collides"]:
        nm = c["name"]
        if nm in names:
            raise ValueError(f"{nm} already in the milo")
        cb = write_collide(c, obj_bytes, trans, e)
        back = read_collide(milo.Reader(cb, e))
        if back["parent"] != c["parent"] or abs(back["r0"] - c["r0"]) > 1e-4:
            raise AssertionError(f"{nm} doesn't read back")
        new_ents.append(("CharCollide", nm))
        new_objs += cb + milo.MARKER

    w = Writer(e)
    for t_, nm in new_ents:
        w.sym(t_)
        w.sym(nm)
    table_add = bytes(w.b)
    total = n + len(new_ents)
    counts = struct.pack(e + "III", 2 * total + 4, struct.unpack_from(e + "I", b, count_at + 4)[0], total)
    body = (b[:count_at] + counts + b[count_at + 12:table_end] + table_add + b[table_end:ha] + hair_bytes
            + b[hb:] + bytes(new_objs))
    d_table, d_hair = len(table_add), len(hair_bytes) - (hb - ha)

    def moved(x):
        if x >= hb:
            return x + d_table + d_hair
        if x > ha:          # a block boundary inside the CharHair: move it to its end
            return hb + d_table + d_hair
        return x + (d_table if x >= table_end else 0)

    ends, acc = [], 0
    for s in sizes:
        acc += s
        ends.append(acc)
    new_sizes, prev = [], 0
    for x in ends:
        y = moved(x) if x < len(b) else len(b) + d_table + d_hair
        new_sizes.append(y - prev)
        prev = y
    if new_objs:
        new_sizes.append(len(new_objs))
    if sum(new_sizes) != len(body) or min(new_sizes) <= 0:
        raise AssertionError("block table doesn't add up")
    if 16 + 4 * len(new_sizes) > start:
        raise ValueError("no room for another block in the header")
    hdr = bytearray(head)
    struct.pack_into("<III", hdr, 4, start, len(new_sizes), max(new_sizes))
    struct.pack_into(f"<{len(new_sizes)}I", hdr, 16, *new_sizes)
    with open(out_path, "wb") as f:
        f.write(bytes(hdr) + body)
    # read it back as the tools read milos
    d = milo.MiloDir(out_path)
    got = d.names("CharCollide")
    hb2 = read_hair(milo.Reader(d.data["hair.hair"], e))
    note(f"patched {os.path.basename(out_path)}: hair.hair {len(hb2['strands'])} strands "
         f"(hookups {', '.join(hex(s['hookup']) for s in hb2['strands'])}; stiffness {hb2['stiffness']}, "
         f"torsion {hb2['torsion']}, inertia {hb2['inertia']}), {len(got)} CharCollides")
    return out_path


# ---------------------------------------------------------------- preview

COLOURS = {F_HEAD: (230, 60, 60), F_FOREHEAD: (240, 150, 40), F_FACE: (240, 210, 40), F_NECK: (60, 180, 80),
           F_BACK: (60, 120, 230), F_CHEST: (150, 80, 220), F_LEFT: (40, 200, 200), F_RIGHT: (220, 70, 200)}


def collide_mesh(c, world, n=18):
    """A collide's surface as triangles (sphere or cigar), in world space."""
    world = np.asarray(world, float).reshape(4, 4)
    ax = world[:3, :3] / np.linalg.norm(world[:3, :3], axis=1, keepdims=True)
    th = np.linspace(0, 2 * np.pi, n + 1)[:-1]
    rings = []
    if c["shape"] in (3, 4):
        caps = []
        for k in range(n // 2 + 1):          # hemisphere at l0 (toward -X)
            a = np.pi / 2 * (1 - k / (n // 2))
            caps.append((c["l0"] - c["r0"] * np.sin(a), c["r0"] * np.cos(a)))
        for k in range(n // 2 + 1):          # and at l1 (toward +X)
            a = np.pi / 2 * k / (n // 2)
            caps.append((c["l1"] + c["r1"] * np.sin(a), c["r1"] * np.cos(a)))
        prof = caps
    else:
        prof = [(-c["r0"] * np.cos(a), c["r0"] * np.sin(a)) for a in np.linspace(0, np.pi, n + 1)]
    for x, r in prof:
        rings.append([x * ax[0] + r * (np.cos(t) * ax[1] + np.sin(t) * ax[2]) for t in th])
    pts = np.array(rings).reshape(-1, 3) + world[3, :3]
    tris = []
    for i in range(len(prof) - 1):
        for j in range(n):
            a, b = i * n + j, i * n + (j + 1) % n
            c2, d = a + n, b + n
            tris += [(a, b, d), (a, d, c2)]
    return pts, np.array(tris)


def collide_wire(c, world, n=36):
    """A collide's outline as polylines: three great circles of a sphere; a cigar's end rings,
    four lines along it and its caps' arcs."""
    world = np.asarray(world, float).reshape(4, 4)
    ax = world[:3, :3] / np.linalg.norm(world[:3, :3], axis=1, keepdims=True)
    o = world[3, :3]
    t = np.linspace(0, 2 * np.pi, n + 1)
    lines = []
    if c["shape"] in (3, 4):
        for x, r in ((c["l0"], c["r0"]), (c["l1"], c["r1"])):
            lines.append(o + x * ax[0] + r * (np.cos(t)[:, None] * ax[1] + np.sin(t)[:, None] * ax[2]))
        for a, b in ((ax[1], ax[2]), (ax[2], ax[1])):
            h = np.linspace(-np.pi / 2, np.pi / 2, n // 2 + 1)
            cap0 = [o + (c["l0"] - c["r0"] * np.cos(k)) * ax[0] + c["r0"] * np.sin(k) * a for k in h]
            cap1 = [o + (c["l1"] + c["r1"] * np.cos(k)) * ax[0] + c["r1"] * np.sin(k) * a for k in h[::-1]]
            lines.append(np.array(cap0 + cap1 + [cap0[0]]))
    else:
        r = c["r0"]
        for a, b in ((ax[0], ax[1]), (ax[1], ax[2]), (ax[2], ax[0])):
            lines.append(o + r * (np.cos(t)[:, None] * a + np.sin(t)[:, None] * b))
    return lines


def _tubes(lines, rad=0.07):
    """Polylines as thin three-sided tubes (triangles the software renderer draws)."""
    pts, idx = [], []
    for ln in lines:
        for p, q in zip(ln[:-1], ln[1:]):
            d = q - p
            if np.linalg.norm(d) < 1e-6:
                continue
            u = np.cross(d, [0.0, 0.0, 1.0] if abs(d[2]) < 0.9 * np.linalg.norm(d) else [1.0, 0.0, 0.0])
            u /= np.linalg.norm(u)
            v = np.cross(d / np.linalg.norm(d), u)
            ring = [rad * (np.cos(a) * u + np.sin(a) * v) for a in (0, 2.1, 4.2)]
            base = len(pts)
            pts += [p + r for r in ring] + [q + r for r in ring]
            for k in range(3):
                a, b = base + k, base + (k + 1) % 3
                idx += [(a, b, b + 3), (a, b + 3, a + 3)]
    return np.array(pts), np.array(idx)


def preview(glb, spec, png, size=560, focus=None):
    """The bind with the spec's collides drawn as outlines in their flag's colour and the hair
    points as white dots (their radius), from the front, the side and the back."""
    import render
    from PIL import Image
    js, binc = render.load_glb(glb)
    tris = render.gather(js, binc)
    for c in spec["collides"]:
        col = next((v for k, v in COLOURS.items() if c["flags"] & k), (128, 128, 128))
        img = np.full((1, 1, 4), 255, np.uint8)
        img[..., :3] = col
        pts, idx = _tubes(collide_wire(c, c["world"]))
        tris.append((pts, np.tile([0.0, 0.0, 1.0], (len(pts), 1)), np.zeros((len(pts), 2)), idx, img, -1))
    for s in spec["strands"]:
        for p in s["points"]:
            c = {"shape": 1, "r0": max(p["radius"], 0.25)}
            w = np.eye(4)
            w[3, :3] = p["pos"]
            pts, idx = collide_mesh(c, w, 8)
            img = np.full((1, 1, 4), 255, np.uint8)
            img[..., :3] = (255, 255, 255)
            nrm = (pts - w[3, :3]) / c["r0"]
            tris.append((pts, nrm, np.zeros((len(pts), 2)), idx, img, -1))
    allp = np.concatenate([t[0] for t in tris])
    if focus is not None:
        lo, hi = np.asarray(focus[0]), np.asarray(focus[1])
    else:
        lo, hi = allp.min(0), allp.max(0)
    panels = []
    for view in ("front", "side", "back"):
        q = render.project(np.array([lo, hi]), view)
        bx = (min(q[:, 0]), max(q[:, 0]))
        by = (min(q[:, 1]), max(q[:, 1]))
        panels.append(render.label(render.render(tris, view, size, (bx, by)), view))
    h = max(p.shape[0] for p in panels)
    panels = [np.pad(p, ((0, h - p.shape[0]), (0, 0), (0, 0)), constant_values=255) for p in panels]
    Image.fromarray(np.concatenate(panels, axis=1)).save(png)
    return png


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    v = sub.add_parser("preview", help="draw the glb's bind with the spec's collides and hair points")
    v.add_argument("glb")
    v.add_argument("spec")
    v.add_argument("png")
    v.add_argument("--size", type=int, default=560)
    v.add_argument("--box", help="x0,y0,z0,x1,y1,z1: the part of the scene to draw")
    p = sub.add_parser("patch", help="apply a <prefab>.hair.json to glTFMilo's milo")
    p.add_argument("milo")
    p.add_argument("spec")
    p.add_argument("--out")
    d = sub.add_parser("dump", help="a milo's CharHair and CharCollides (RB3's or ours)")
    d.add_argument("milo")
    a = ap.parse_args()
    if a.cmd == "patch":
        with open(a.spec, encoding="utf-8") as f:
            patch(a.milo, json.load(f), a.out)
    elif a.cmd == "preview":
        with open(a.spec, encoding="utf-8") as f:
            spec = json.load(f)
        box = None
        if a.box:
            v = [float(x) for x in a.box.split(",")]
            box = (v[:3], v[3:])
        print(preview(a.glb, spec, a.png, a.size, box))
    else:
        dd = milo.MiloDir(a.milo)
        for t, nm in dd.entries:
            if t == "CharHair":
                h = read_hair(milo.Reader(dd.data[nm], dd.e))
                print(f"{nm}: " + ", ".join(f"{k} {h[k]:.3g}" for k in PHYSICS) + f", wind {h['wind']!r}")
                for s in h["strands"]:
                    print(f"  {s['root']} hookup {s['hookup']:#04x}: " + "; ".join(
                        f"{p['bone']} L{p['length']:.2f} r{p['radius']:.2f}/{p['outer']:.2f}" for p in s["points"]))
        for nm, c in rb3_collides(a.milo).items():
            print(f"{nm}: on {c['parent']} shape {c['shape']} flags {c['flags']:#04x} r {c['r0']:.2f}/{c['r1']:.2f} "
                  f"l {c['l0']:.2f}/{c['l1']:.2f} at {np.round(c['local'][3, :3], 2).tolist()}")


if __name__ == "__main__":
    main()

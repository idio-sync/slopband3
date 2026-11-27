"""Guitar Hero World Tour Create-A-Rocker (CAR) presets: the story characters' appearances.

usage: car.py survey [--out <presets.md>]     (every preset: body, sliders, parts, layers, swaps)
       car.py show <preset name>              (one preset's resolved appearance)

GHWT_FORMAT_NOTES.md, "Create-A-Rocker / story characters". A preset (guitar_band_preset_profiles.qb,
Preset_Musician_Profiles_Modifiable / _Locked) holds an `appearance`: one struct per CAS slot
(cas_body, cas_physique, CAS_Eyes, CAS_Male_Hair, CAS_Male_Torso, ...), each with a `desc_id`
naming an option in that slot's global array (car_male_rocker_*.qb, car_rocker_body.qb), and
optionally `bones` (slider values), `additional_bone_transforms`, `chosen_materials` (colour
swaps) and `cap` (texture layers painted over a material's base texture). Options can pull in
other structs by name (a bare key in the struct: `CAS_Male_Hair_Common_Settings`).
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import names as wtnames  # noqa: E402
import wtpak  # noqa: E402
import wtqb  # noqa: E402

DEFAULT_EXTRACT = ""
WORK = ""
QB_FILES = [
    r"scripts\guitar\guitar_band_preset_profiles.qb",
    r"scripts\create_a_rocker\car_rocker_body.qb",
    r"scripts\create_a_rocker\car_rocker_bones.qb",
    r"scripts\create_a_rocker\car_layers.qb",
    r"scripts\create_a_rocker\car_shaders.qb",
    r"scripts\game\cas\cas_globals.qb",
    r"scripts\game\cas\cas_parts.qb",
    r"scripts\engine\menu\colorwheel_lookup.qb",
] + [rf"scripts\create_a_rocker\car_{g}_rocker_{p}.qb" for g in ("male", "female")
     for p in ("acc", "head", "legs", "shoes", "torso")]
# slots that are animations, instruments or highways: not part of the body
NON_BODY = ("Anim", "Guitar", "Bass", "Drums", "Mic", "Highway")
BODY_SLOTS_ORDER = ["cas_body", "cas_physique", "CAS_Eyes", "CAS_Full_Body"]

k = wtqb.qbkey


class Db:
    """Every root of the CAR QB files by name key."""

    def __init__(self, extract=DEFAULT_EXTRACT, names=None):
        qb_pak = os.path.join(extract, "DATA", "COMPRESSED", "PAK", "qb.pak.xen")
        if names is not None:
            self.names = names
        else:
            dbg_pak = os.path.join(extract, "DATA", "COMPRESSED", "PAK", "dbg.pak.xen")
            self.names = wtnames.from_dbg(dbg_pak) if os.path.isfile(dbg_pak) else wtnames.load()
        wtqb.use_names(self.names)
        self.roots = {}
        for f in QB_FILES:
            self.roots.update(wtqb.load(f, qb_pak))
        self.extract = extract

    def color(self, name):
        """A colour of color_lookup_table (colorwheel_lookup.qb) -> its `diffuse` as 0..1 RGB."""
        t = self.roots[wtqb.qbkey("color_lookup_table")]
        e = t.get(int(name)) if isinstance(name, wtqb.Key) else t.get(str(name))
        if e is None:
            return None
        d = e.get("diffuse")
        return [float(x) / 255.0 for x in d] if d else None

    def name(self, key):
        return self.names.get(int(key), f"0x{int(key):08x}")

    def expand(self, st):
        """A struct with its bare struct references (flags naming a global struct) inlined;
        explicit items win over included ones."""
        out = wtqb.Struct()
        own = {kk for kk, _ in st if kk}
        for kk, v in st:
            if kk == 0 and int(v) in self.roots and isinstance(self.roots[int(v)], wtqb.Struct):
                for k2, v2 in self.expand(self.roots[int(v)]):
                    if k2 not in own:
                        out.append((k2, v2))
            else:
                out.append((kk, v))
        return out

    def option(self, slot, desc_id):
        """The option struct of a CAS slot (e.g. CAS_Male_Hair) by desc_id, expanded."""
        arr = self.roots.get(k(slot) if isinstance(slot, str) else int(slot))
        if not isinstance(arr, list):
            return None
        want = int(desc_id) if isinstance(desc_id, wtqb.Key) else None
        for o in arr:
            if not isinstance(o, wtqb.Struct):
                continue
            d = o.get("desc_id")
            if d is None:
                continue
            if (want is not None and int(d) == want) or (isinstance(desc_id, str) and isinstance(d, str)
                                                         and d.lower() == desc_id.lower()):
                return self.expand(o)
            if isinstance(d, str) and want is not None and wtqb.qbkey(d) == want:
                return self.expand(o)
            if isinstance(d, wtqb.Key) and isinstance(desc_id, str) and int(d) == wtqb.qbkey(desc_id):
                return self.expand(o)
        return None

    def presets(self, which=("Preset_Musician_Profiles_Modifiable", "Preset_Musician_Profiles_Locked")):
        out = []
        for w in which:
            for p in self.roots[k(w)]:
                out.append((w.split("_")[-1], p))
        return out

    def preset(self, name):
        for _, p in self.presets():
            if str(p.get("name")).lower() == name.lower():
                return p
        raise KeyError(name)


def mesh_file(db, path):
    """'models/CAR/Male/M_Metl_Hair_Axel.skin' -> the extracted .skin.xen (case-insensitive), or None."""
    rel = path.replace("\\", "/").split("/")
    d = os.path.join(db.extract, "DATA", "COMPRESSED")
    for part in rel[:-1]:
        hit = next((n for n in os.listdir(d) if n.lower() == part.lower()), None)
        if hit is None:
            return None
        d = os.path.join(d, hit)
    want = rel[-1].lower() + ".xen"
    hit = next((n for n in os.listdir(d) if n.lower() == want), None)
    return os.path.join(d, hit) if hit else None


def tex_file(db, path):
    """'tex/models/Characters/CAR/Male/foo.dds' (or .img) -> the extracted .img.xen, or None."""
    p = path.replace("\\", "/")
    for ext in (".dds", ".img", ".tga", ".png"):
        if p.lower().endswith(ext):
            p = p[:-len(ext)]
    return mesh_file(db, p + ".img")


def appearance_rows(db, preset):
    """[(slot name, desc_id, option struct or None, preset item struct)] for the body slots."""
    app = preset.get("appearance")
    rows = []
    for kk, v in app:
        if not isinstance(v, wtqb.Struct):
            continue
        slot = db.name(kk)
        if any(s in slot for s in NON_BODY):
            continue
        d = v.get("desc_id")
        opt = None
        if slot in ("cas_body", "cas_physique", "CAS_Eyes", "CAS_Full_Body") or slot.startswith("CAS_"):
            opt = db.option(slot, d) if d is not None else None
        rows.append((slot, d, opt, v))
    return rows


def fmt_val(v):
    if isinstance(v, float):
        return f"{v:.3g}"
    if isinstance(v, tuple):
        return "(" + ", ".join(f"{x:.3g}" for x in v) + ")"
    return repr(v)


def survey(db, out_path):
    lines = ["# GHWT Create-A-Rocker presets (story characters)", "",
             "Generated by `tools/ghwt/car.py survey` from guitar_band_preset_profiles.qb. Body slots only "
             "(instruments, highways and animations left out). `file` = the part's mesh found in the "
             "extract (MODELS/CAR); `def` = it has a _def mesh (follows the face sliders).", ""]
    missing, skipped = [], []
    for group, p in db.presets():
        name = p.get("name")
        app = p.get("appearance")
        if app is None:
            skipped.append(str(name))
            continue
        body = app.get("cas_body")
        full = app.get("CAS_Full_Body")
        if full is not None or body is None or str(body.get("desc_id")) == "NoBody":
            skipped.append(str(name))
            continue
        lines.append(f"## {name} ({group})")
        lines.append("")
        if body is not None:
            bopt = db.option("cas_body", body.get("desc_id"))
            swaps = []
            if bopt is not None:
                for i, kk in enumerate(("replace", "replace2", "replace3", "replace4", "replace5")):
                    r = bopt.get(kk)
                    if r:
                        w = bopt.get("with" + kk[7:])
                        swaps.append(f"{os.path.basename(str(r))} -> {os.path.basename(str(w))}"
                                     + ("" if tex_file(db, str(w)) else " **(missing)**"))
            lines.append(f"- body: {body.get('desc_id')!r}" + (f"; texture swaps: {'; '.join(swaps)}" if swaps else ""))
            bones = body.get("bones")
            if bones:
                lines.append("- face sliders: " + ", ".join(f"{db.name(kk)} {fmt_val(v)}" for kk, v in bones))
            cap = body.get("cap")
            if cap:
                lines.append(f"- body cap layers: {sum(len(c.get('layers') or []) + len(c.get('pre_layer') or []) for c in cap)} "
                             f"on {', '.join(sorted({db.name(c.get('material')) if isinstance(c.get('material'), wtqb.Key) else str(c.get('material')) for c in cap}))}")
                for c in cap:
                    for lay in (c.get("pre_layer") or []) + (c.get("layers") or []):
                        t = lay.get("texture")
                        lines.append(f"  - {db.name(c.get('material')) if isinstance(c.get('material'), wtqb.Key) else c.get('material')}: "
                                     f"{os.path.basename(str(t)) if t else lay.get('font', '?')} "
                                     + " ".join(f"{db.name(k2)}={fmt_val(v2)}" for k2, v2 in lay if k2 and db.name(k2) != "texture"))
            cm = body.get("chosen_materials")
            if cm:
                lines.append("- body colours: " + ", ".join(f"{db.name(kk)}={v!r}" for kk, v in cm))
        phys = app.get("cas_physique")
        if phys is not None:
            abt = phys.get("additional_bone_transforms") or []
            pb = phys.get("bones")
            desc = [f"{phys.get('desc_id')!r}"]
            if pb:
                desc.append("sliders " + ", ".join(f"{db.name(kk)} {fmt_val(v)}" for kk, v in pb))
            if abt:
                desc.append(f"{len(abt)} bone transforms")
            lines.append("- physique: " + "; ".join(desc))
            for t in abt:
                bits = []
                for kind in ("scaling", "translation", "rotation"):
                    s = t.get(kind)
                    if s is not None:
                        bits.append(f"{kind[:5]} {fmt_val(s.get('value'))}{' np' if 'no_propagate' in [db.name(f) for f in s.flags()] else ''}")
                lines.append(f"  - {t.get('bone')!r}: " + ", ".join(bits))
        for slot, d, opt, item in appearance_rows(db, p):
            if slot in ("cas_body", "cas_physique"):
                continue
            if d is None or (isinstance(d, wtqb.Key) and db.name(d) == "None") or d == "None":
                continue
            s = f"- {slot}: {d!r}"
            if opt is None:
                s += " **(option not found)**"
                missing.append((name, slot, d))
            else:
                mesh = opt.get("mesh")
                if mesh:
                    f = mesh_file(db, str(mesh))
                    s += f" -> `{mesh}`" + ("" if f else " **(file missing)**")
                    if not f:
                        missing.append((name, slot, mesh))
                    dm = opt.get("deform_mesh")
                    if dm:
                        s += " +def" if mesh_file(db, str(dm)) else " +def **(missing)**"
                for kk in ("replace", "replace2", "replace3"):
                    r = opt.get(kk)
                    if r:
                        w = opt.get("with" + kk[7:])
                        s += f"; swap {os.path.basename(str(r))} -> {os.path.basename(str(w))}" + \
                             ("" if tex_file(db, str(w)) else " **(missing)**")
            cm = item.get("chosen_materials")
            if cm:
                s += "; colours " + ", ".join(f"{db.name(kk)}={v!r}" for kk, v in cm)
            cap = item.get("cap")
            if cap:
                nl = sum(len(c.get("layers") or []) + len(c.get("pre_layer") or []) for c in cap)
                s += f"; cap {nl} layers"
            lines.append(s)
        lines.append("")
    lines += ["## Not CAR bodies", "", "Talent models (CAS_Full_Body: done by tools/ghwt), random/worst-case "
              "placeholders and the empty body: " + ", ".join(skipped), ""]
    if missing:
        lines += ["## Missing", ""] + [f"- {a}: {b} {c!r}" for a, b, c in missing] + [""]
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    return lines, missing


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("survey", "show"))
    ap.add_argument("name", nargs="?")
    ap.add_argument("--out", default=os.path.join(WORK, "presets.md"))
    ap.add_argument("--extract", default=DEFAULT_EXTRACT)
    a = ap.parse_args()
    db = Db(a.extract)
    if a.cmd == "survey":
        lines, missing = survey(db, a.out)
        print(f"{a.out}: {len(lines)} lines, {len(missing)} missing")
        for m in missing:
            print("  missing", m)
    else:
        p = db.preset(a.name)
        for slot, d, opt, item in appearance_rows(db, p):
            print(f"{slot}: {d!r}")
            if opt is not None:
                print(wtqb.fmt(opt, 1))


if __name__ == "__main__":
    main()

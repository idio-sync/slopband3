"""Export a Guitar Hero World Tour (Xbox 360) talent model as a skinned .glb for glTFMilo.

usage: ghwtgltf.py <talent, e.g. ozzy | path to ozzy.skin.xen> <out.glb>
                   [--bind gh|rb3|retarget] [--alpha mask|blend] [--skeleton-name NAME]
                   [--extract <x_ghwt dir>] [--rb3-skeleton <RB3 skeleton.milo_xbox>]
                   [--gender male|female|skeleton] [--names <QB key name list>]
                   [--face-fit eyes|rb3] [--eye-weight W] [--lip-damp W] [--no-hand-fit]

The glb has the shape tools/gh3/gh3gltf.py's takes (this is its Exporter, subclassed): Milo space,
joints named and parented as RB3's bones, one skin, one material per GHWT material (normal,
diffuse and specular maps), <out>.light.json for matlight.py and <out>.report.txt. Talent models
are whole-body skins (DATA/COMPRESSED/MODELS/TALENT/<name>.skin.xen + .tex.xen); the textures
every character shares (mouth, lashes' normal/specular, eyes' normal/specular) come from
PAK/global_model_tex.pak.xen. The skeleton is the talent's own (wtskel.TALENT_SKELETON, as GHWT's
car_rocker_full_body.qb assigns it) from ZONES/global.pak.

GHWT bones map to RB3's through tools/ghwt/bone_map.json (GHWT_FORMAT_NOTES.md, "Bone map"):
face rules from the user (2026-11-23): eyes, lids, jaw, head, neck directly; lips 7+5 onto RB3's
5+3; brows 5 onto 5 of RB3's 7; tongue into the jaw; cheeks and nose into the head.

Binds (gh3gltf's, renamed): `gh` (default; gh3gltf's "gh3": RB3 joints at their GHWT twins'
positions, RB3's rest orientation swung onto GHWT's bone directions, face joints at RB3's offsets
from a head joint fitted so RB3's eye joints land on GHWT's eye bones, hands fitted to RB3's
finger layout), `rb3` (RB3's rest, mesh unchanged), `retarget` (mesh posed onto RB3's rest).
Hair and cloth stay rigid in this milestone (accessory bones fold into their mapped ancestors).
"""
import argparse
import json
import os
import sys
from collections import Counter

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "gh3"))
sys.path.insert(0, os.path.join(HERE, "..", "gh2"))
import gh3gltf  # noqa: E402
import matlight  # noqa: E402
import names as wtnames  # noqa: E402
import wtskel  # noqa: E402
import wtskin  # noqa: E402
import wttex  # noqa: E402
from gh2gltf import DEFAULT_SKELETON, Skeleton  # noqa: E402

DEFAULT_EXTRACT = r"C:\Users\Virtual\Desktop\rb-imports\extract\x_ghwt"
BONE_MAP = os.path.join(HERE, "bone_map.json")

# GHWT's character templates (QB keys of the names, as GH3's): SkinShader 852105c8,
# SkinShader_VertexColor acd09a98, SkinShaderEnvMap 96a8d9b5 (+ _VertexColor 9c2d3c81), hair
# 6f3f03f3; and 4ec03414 (the hands of Ozzy and Jimi, unnamed: a fourth 64x64 DXT5 map after the
# usual normal, diffuse, specular). All list normal, diffuse, specular first (checked on Ozzy's
# decoded maps).
TEMPLATE_HANDS = 0x4EC03414
gh3gltf.TEMPLATE_NDS = gh3gltf.TEMPLATE_NDS | {TEMPLATE_HANDS}
# Pixel-shader constants: the hair template keeps GH3's registers; the skin templates' list
# starts one register later than GH3's (ps[0] = GH3's c1 m_psPass0MaterialColor, ps[6] the
# specular power, ps[7] the specular colour; inferred from the values: 11 entries against GH3's
# 12, the power at [6] = 5..100, edge colour/power/amount at [8]..[10] as GH3's [9]..[11]).
PS_SHIFT_TEMPLATES = {0x852105C8, 0xACD09A98, 0x96A8D9B5, 0x9C2D3C81, TEMPLATE_HANDS}
SKIN_TEMPLATES = {0x852105C8, 0xACD09A98, TEMPLATE_HANDS}

TALENT_GENDER = {"hayleywilliams": "female"}

# --brows: where GHWT's outer and inner brow bones go (bone_map.json's `what` -> RB3 joint).
# outer3: by nearest position (bone_map.json as written); outer2: as Deluxe's Ozzy (brow2 outer,
# brow1 inner; brow3 unweighted).
BROWS = {
    "outer3": {},
    "outer2": {"left brow, outer": "bone_L-brow2.mesh", "right brow, outer": "bone_R-brow2.mesh"},
}
DEFAULT_BROWS = "outer3"
DEFAULT_COAT_PELVIS = 0.0


def find_skin(arg, extract):
    if os.path.isfile(arg):
        return arg
    d = os.path.join(extract, "DATA", "COMPRESSED", "MODELS", "TALENT")
    want = arg.lower() + ".skin.xen"
    for n in os.listdir(d):
        if n.lower() == want:
            return os.path.join(d, n)
    raise FileNotFoundError(f"{want} not in {d}")


class _PsShifted:
    """A material seen through GH3's register numbering (ps[0] -> ps[1], ...)."""

    def __init__(self, m):
        self.__dict__.update(m.__dict__)
        if m.ps is not None:
            self.ps = np.vstack([np.zeros((1, 4)), m.ps])


class Exporter(gh3gltf.Exporter):
    PREFIX = "ghwt"

    def __init__(self, skin_path, rb3, ghwt_global, bind="gh3", alpha="mask", skel_name=None,
                 names=None, log=None, face_fit="eyes", eye_weight=0.5, hand_fit=True, lip_damp=0.5,
                 reweight=None, global_tex=wttex.DEFAULT_GLOBAL_TEX, brows=DEFAULT_BROWS,
                 coat_pelvis=DEFAULT_COAT_PELVIS):
        self.path = skin_path
        self.coat_pelvis = coat_pelvis
        self.reweight = reweight
        self.hair = "rigid"
        self.cloth = "rigid"
        self.hair_spec = None
        self.light_spec = None
        self.rb3 = rb3
        self.bind = bind
        self.alpha = alpha
        self.face_fit = face_fit
        self.eye_weight = eye_weight
        self.lip_damp = lip_damp
        self.head_shift = None
        self.face_offsets = {}
        self.hand_fit = hand_fit
        self.log = log if log is not None else []
        self.names = names or {}
        self.outfit = os.path.basename(skin_path).split(".")[0].lower()
        self.skin = wtskin.load(skin_path)
        tex_path = skin_path[:-len(".skin.xen")] + ".tex.xen"
        self.texdicts = [wttex.load(tex_path)] if os.path.isfile(tex_path) else []
        if global_tex and os.path.isfile(global_tex):
            self.texdicts += wttex.load_global(global_tex)
        skel_name = skel_name or wtskel.TALENT_SKELETON.get(self.outfit, "GH_Rocker_Male")
        self.gsk = wtskel.load(ghwt_global, skel_name)
        self.note(f"GHWT talent {os.path.basename(skin_path)}; skeleton {skel_name} ({self.gsk.n} bones); "
                  f"skin: {len(self.skin.materials)} materials, {len(self.skin.meshes)} meshes")
        with open(BONE_MAP, encoding="utf-8") as f:
            bm = json.load(f)
        self.map, self.folds = {}, set()
        for b in bm["bones"]:
            k = int(b["key"], 16)
            if b["rb3"]:
                if b["rb3"] not in self.rb3.world:
                    raise ValueError(f"bone map target {b['rb3']} not in RB3's skeleton")
                self.map[k] = b["rb3"]
                if b.get("fold"):
                    self.folds.add(k)
        self.what = {int(b["key"], 16): b["what"] for b in bm["bones"]}
        for what, target in BROWS[brows].items():
            k = next(k for k, w in self.what.items() if w == what)
            self.map[k] = target
            self.note(f"brows {brows}: {what} -> {target}")
        if list(self.gsk.keys) != [int(b["key"], 16) for b in bm["bones"]]:
            raise ValueError(f"{skel_name}: bone keys differ from bone_map.json's")
        self.hair_joint, self.hair_chains, self.hair_share, self.hair_lines = {}, [], {}, []
        self.cloth_joint, self.cloth_fold, self.cloth_chains, self.cloth_lines = {}, {}, [], []
        self.acc_vertices = set()

    def gh3_twin(self):
        """RB3 joint -> GHWT bone that places it: bone_map's `fold` entries (tongue, lip corners)
        put weight on a neighbour's joint but don't place it."""
        twin = {}
        for i, k in enumerate(self.gsk.keys):
            t = self.map.get(k)
            if t and t not in twin and k not in self.folds:
                twin[t] = i
        return twin

    def build(self):
        """gh3gltf's, with GHWT's own test for skin materials (the `_skin` Mat suffix matlight's
        pore detail keys on): GH3's (30% of the weight on face/finger joints) misses Ozzy's head,
        weighted mostly to the head joint, and takes his chain-and-rings mesh. Here: a skin-shader
        mesh of over 600 vertices with most of its weight on the head, face, hands or fingers."""
        prims = super().build()
        if self.coat_pelvis > 0:
            self._coat_to_pelvis(prims)
        rb3_part = {}
        for i, k in enumerate(self.gsk.keys):
            t = self.map.get(k)
            if t:
                rb3_part[i] = (t == gh3gltf.HEAD or self.rb3.under_head(t) or "hand" in t or "finger" in t
                               or "thumb" in t or "pinky" in t or "index0" in t)
        self.skin_like = Counter()
        for m in self.skin.meshes:
            mat = self.skin.mat_by_checksum.get(m.material)
            if mat is None or mat.template not in SKIN_TEMPLATES or m.vertex_count <= 600:
                continue
            tot = float(m.weights.sum()) or 1.0
            part = sum(float(w) for b, w in zip(m.bones.reshape(-1), m.weights.reshape(-1))
                       if w > 0 and self._skin_part(int(b), rb3_part))
            if part / tot > 0.5:
                self.skin_like[m.material] += 1
        return prims

    def _coat_to_pelvis(self, prims):
        """--coat-pelvis S: of the weight GHWT's torso accessory bones (ACC_Torso_*: Ozzy's coat
        tails, which hang off the thighs) fold into their thigh, a share S goes to the pelvis
        instead. Folded wholly into the thighs, a coat panel follows a raised knee and the cloth
        between it and the other panel tears (ghcheck: ozzy_m09 [L-butt, L-thigh] in the guitar
        clips; in game the jeans/coat crotch edges stretched 12-22x)."""
        acc = {i for i, k in enumerate(self.gsk.keys) if self.what.get(k, "").startswith("torso accessory")}
        moved = 0
        for p in prims.values():
            k0 = 0
            for mi in p["meshes"]:
                m = self.skin.meshes[mi]
                for v in range(m.vertex_count):
                    w = sum(float(m.weights[v, s]) for s in range(4)
                            if m.weights[v, s] > 0 and int(m.bones[v, s]) in acc)
                    if w <= 0:
                        continue
                    inf = p["inf"][k0 + v]
                    # each accessory folds into the thigh it hangs from (its mapped ancestor)
                    for s in range(4):
                        b = int(m.bones[v, s])
                        if m.weights[v, s] <= 0 or b not in acc:
                            continue
                        t = self.resolve(b, Counter())
                        share = float(m.weights[v, s]) * self.coat_pelvis
                        share = min(share, inf.get(t, 0.0))
                        if share > 0:
                            inf[t] -= share
                            inf["bone_pelvis.mesh"] += share
                            moved += 1
                k0 += m.vertex_count
        self.note(f"coat to pelvis: {self.coat_pelvis:.2f} of the torso accessories' thigh weight moved to "
                  f"the pelvis ({moved} influences)")

    def _skin_part(self, i, rb3_part):
        while i >= 0:
            if i in rb3_part:
                return rb3_part[i]
            i = self.gsk.parent[i]
        return False

    def light_entry(self, name, m, has_spec, gloss=1.0):
        if m is not None and m.template in PS_SHIFT_TEMPLATES:
            m = _PsShifted(m)
        return super().light_entry(name, m, has_spec, gloss)

    def coverage(self):
        """(mapped, folded-by-rule, folded-to-ancestor) GHWT bones that carry weight, by name."""
        used = Counter()
        for m in self.skin.meshes:
            for b, w in zip(m.bones.reshape(-1), m.weights.reshape(-1)):
                if w > 0:
                    used[int(b)] += 1
        out = {"mapped": [], "fold": [], "ancestor": []}
        for i, n in sorted(used.items()):
            k = self.gsk.keys[i]
            lab = f"{self.bone_label(i)} ({n})"
            if k in self.folds:
                out["fold"].append(lab)
            elif k in self.map:
                out["mapped"].append(lab)
            else:
                out["ancestor"].append(lab)
        return out


def export(source, out, extract=DEFAULT_EXTRACT, bind="gh3", rb3_skeleton=DEFAULT_SKELETON, gender=None,
           names_path=None, **kw):
    skin_path = find_skin(source, extract)
    talent = os.path.basename(skin_path).split(".")[0].lower()
    gender = gender or TALENT_GENDER.get(talent, "male")
    rb3 = Skeleton(rb3_skeleton, None if gender == "skeleton" else gender)
    gpak = os.path.join(extract, "DATA", "COMPRESSED", "ZONES", "global.pak.xen")
    gtex = os.path.join(extract, "DATA", "COMPRESSED", "PAK", "global_model_tex.pak.xen")
    nm = wtnames.load(names_path) if names_path else wtnames.load()
    ex = Exporter(skin_path, rb3, gpak, bind, global_tex=gtex, names=nm, **kw)
    ex.note(f"gender rest: {gender}")
    ex.export(out)
    cov = ex.coverage()
    ex.note(f"weighted GHWT bones: {len(cov['mapped'])} mapped, {len(cov['fold'])} folded onto a "
            f"neighbour's joint, {len(cov['ancestor'])} folded into their mapped ancestor")
    for k in ("fold", "ancestor"):
        ex.note(f"  {k}: " + ", ".join(cov[k]))
    rep = os.path.splitext(out)[0] + ".report.txt"
    with open(rep, "w", encoding="utf-8") as f:
        f.write("\n".join(ex.log) + "\n")
    return ex


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("source")
    ap.add_argument("out")
    ap.add_argument("--bind", choices=("gh", "rb3", "retarget"), default="gh")
    ap.add_argument("--alpha", choices=("mask", "blend"), default="mask")
    ap.add_argument("--skeleton-name")
    ap.add_argument("--extract", default=DEFAULT_EXTRACT)
    ap.add_argument("--rb3-skeleton", default=DEFAULT_SKELETON)
    ap.add_argument("--gender", choices=("male", "female", "skeleton"))
    ap.add_argument("--names", help="QB key -> name list (outside the repo; default: built from the dbg pak)")
    ap.add_argument("--face-fit", choices=("eyes", "rb3"), default="eyes")
    ap.add_argument("--eye-weight", type=float, default=0.5)
    ap.add_argument("--lip-damp", type=float, default=0.5)
    ap.add_argument("--no-hand-fit", action="store_true")
    ap.add_argument("--reweight")
    ap.add_argument("--brows", choices=sorted(BROWS), default=DEFAULT_BROWS)
    ap.add_argument("--coat-pelvis", type=float, default=DEFAULT_COAT_PELVIS,
                    help="share of the torso accessories' (coat tails') thigh weight moved to the pelvis")
    a = ap.parse_args()
    ex = export(a.source, a.out, a.extract, "gh3" if a.bind == "gh" else a.bind, a.rb3_skeleton, a.gender,
                a.names, alpha=a.alpha, skel_name=a.skeleton_name, face_fit=a.face_fit,
                eye_weight=a.eye_weight, hand_fit=not a.no_hand_fit, lip_damp=a.lip_damp, reweight=a.reweight,
                brows=a.brows, coat_pelvis=a.coat_pelvis)
    print("\n".join(ex.log))


if __name__ == "__main__":
    main()

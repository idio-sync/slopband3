"""Export the requested Brütal Legend roster from the local Steam archives."""
import argparse
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass
from io import BytesIO
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from build_dropin import fit
from dropin import convert, write_lengths
from gh2_meta import chardesc
from gh2gltf import DEFAULT_SKELETON, Skeleton
from lita_probe import REPO, WORK, dds_image, export, hair_diffuse, read_mesh, read_rig, resources, unpack_normal
from package_probe import STEAM_PACKS, index, unpack
from PIL import Image, ImageFilter
import matlight
import milo
import numpy as np
import roster_fill
import roster_hair
import roster_layers
import roster_physics
import roster_seams


@dataclass(frozen=True)
class Character:
    id: str
    name: str
    resource: str
    gender: str
    scale: float = 35.0

    @property
    def path(self):
        return f"characters/bipeds/{self.resource}/rig/{self.resource}"

    @property
    def prefab(self):
        return f"prefab_bl_{self.id}"


CAST = (
    Character("ophelia", "Ophelia", "b01_girl", "female"),
    Character("ophelia_robed", "Ophelia (Robed)", "b01_girlrobes", "female"),
    Character("lars", "Lars Halford", "a21_lars", "male"),
    Character("kill_master", "Kill Master", "a23_killmaster", "male"),
    Character("baron", "The Baron", "a24_halfordbaron", "male"),
    Character("mangus", "Mangus", "a15_driver", "male"),
    Character("kage", "Kage the Kannonier", "a25_kage", "male", 25.5),
    Character("ozzy", "Ozzy Osbourne", "n23_ozzyguardian", "male", 34),
    Character("lionwhyte", "General Lionwhyte", "l01_lionwhyte", "male", 34),
    Character("drowned_ophelia", "Drowned Ophelia", "b01_avatar", "female"),
    Character("doviculus", "Emperor Doviculus", "d01_avatar", "male", 31),
    # Eddie is the human avatar rig (build_eddie.py's), Lita the probe's (lita_probe.py's)
    Character("eddie", "Eddie Riggs", "a01_avatar", "male"),
    Character("lita", "Lita Halford", "a20_lita", "female"),
)
OUT = WORK / "roster"
CUSTOM = OUT / "dropin/game/char/main/custom/characters"


def get_mesh(path):
    for header in sorted(STEAM_PACKS.glob("*.~h")):
        record = next((r for r in index(header) if r.path == path and r.kind == "Mesh"), None)
        if record:
            with header.with_suffix(".~p").open("rb") as stream:
                return unpack(stream, record), record.content_size
    raise ValueError(f"Missing mesh {path}")


def source_fields(raw):
    return dict(re.findall(r"([A-Za-z0-9_]+)=([^;]*);", raw.decode("ascii", "replace")))


def ref(fields, name):
    return fields.get(name, "@").lstrip("@")


def rgb(fields, key, default=(1.0, 1.0, 1.0)):
    value = fields.get(key)
    return tuple(float(v) for v in value.strip("<>").split(",")) if value else default


# Skin stays on RB3's generic shader (variation 0): its skin shader (1) drew every Brütal
# Legend skin black under --renderer=emulated (the game's own shaders), whatever the Mat's
# specular, rim or blend, although the Guitar Hero skins draw (2026-11-24, cause not found).
# The generic shader's highlight and its ambient sheen both scale with the specular: at the
# old 0.12 / power 36 (peak 0.7) skin read as wet plastic in venue close-ups; this is a quarter.
SKIN_SPECULAR = [0.06, 0.06, 0.06, 16.0]


def material_kind(short, fields):
    """"skin", "eye" (eyes, corneas, teeth, lenses: they keep their sharp catchlights) or "".

    Every material stays on RB3's generic shader: its hair shader (2) drew Brütal Legend hair
    without a normal map black under --renderer=emulated, and its skin shader (1) all of their
    skin (see SKIN_SPECULAR). Hair takes the generic highlight cap below."""
    if fields.get("ShaderName") == "RenderHair":
        return ""
    if re.search(r"skin|face$", short) or short in {"body", "hands"}:
        return "skin"
    if re.search(r"eye|cornea|iris|pupil|teeth|lens|tear", short):
        return "eye"
    return ""


def lighting(kind, fields, color, alpha):
    """A material's matlight entry, set to sit beside Rock Band 3's own characters.

    RB3's generic shader (variation 0) adds the ambient box's reflection over a whole surface
    facing the camera, at a quarter fresnel times the specular's (power + 2) / 2pi; at the
    powers Brütal Legend's roughness gave (30-41) that read as wet plastic on skin and cloth.
    Skin gets a low broad sheen (SKIN_SPECULAR); everything else's highlight is held to its
    peak at power 10, as tools/gh2/matlight.entry does for the Guitar Hero characters, eyes
    excepted. No rim (a glTFMilo rim at power 0 lit whole untextured Mats white)."""
    roughness = float(fields.get("Roughness", "0.5"))
    specular = float(fields.get("SpecularIntensity", "0"))
    entry = {"color": [max(v, 0.0) for v in color] + [alpha], "specular2": [0, 0, 0, 20],
             "rim": [0, 0, 0, 4]}
    if kind == "skin":
        entry["specular"] = list(SKIN_SPECULAR)
        return entry
    power = max(10.0, min(55.0, 16 + 25 * (1 - roughness)))
    strength = min(.24, specular * .23)
    spec = [max(0.0, min(1.0, v * strength)) for v in rgb(fields, "SpecularColor")]
    if kind != "eye":
        k = min(1.0, matlight.normalisation(matlight.PEAK_POWER) / matlight.normalisation(power))
        spec = [v * k for v in spec]
    entry["specular"] = spec + [power]
    return entry


class Materials:
    def __init__(self, paths, parts):
        raw = resources("Material", paths)
        missing = set(paths) - raw.keys()
        if missing:
            raise ValueError(f"Missing materials: {sorted(missing)}")
        self.defs = [source_fields(raw[p]) for p in paths]
        self.names = []
        self.kinds = []
        counts = Counter()
        for path, fields in zip(paths, self.defs):
            short = path.rsplit("/", 1)[-1]
            counts[short] += 1
            name = short if counts[short] == 1 else f"{short}_{counts[short]}"
            kind = material_kind(short, fields)
            # glTFMilo picks RB3's skin (1) and hair (2) shaders from these name parts; a source
            # name with one by chance (Kage's a25_kage_skin, Mangus's avatar_hairsheet) would
            # get them, and every material stays generic (see material_kind)
            name = name.replace("_skin", "-skin").replace("_hair", "-hair")
            self.names.append(name)
            self.kinds.append(kind)
        self.parts = parts
        self.layers = [ref(f, "Layer1Texture") if float(f.get("Layer1Strength", "0")) > 0
                       else "" for f in self.defs]
        textures = ({ref(f, k) for f in self.defs
                    for k in ("DiffuseTexture", "Normal1Texture", "Ramp1Texture")} - {""}
                    ) | (set(self.layers) - {""})
        raw_images = resources("Texture", textures)
        if textures - raw_images.keys():
            raise ValueError(f"Missing textures: {sorted(textures - raw_images.keys())}")
        self.images = {path: dds_image(data, path) for path, data in raw_images.items()}
        self.lighting = {}
        self.baked = {}

    def __call__(self, doc, writer, paths):
        textures = {}

        def texture(key, image, opaque=False):
            # Skin's alpha goes: glTFMilo alpha-blends a Mat whose texture has alpha (blend 3),
            # which opaque skin doesn't need (and RB3's skin shader drew it black, emulated)
            if opaque:
                key = (*key, "rgb")
            if key in textures:
                return textures[key]
            png = BytesIO()
            (image.convert("RGB") if opaque else image).save(png, format="PNG")
            textures[key] = len(doc["textures"])
            doc["textures"].append({"source": len(doc["images"])})
            doc["images"].append({"name": key[0].rsplit("/", 1)[-1],
                                  "bufferView": writer.view(png.getvalue()), "mimeType": "image/png"})
            return textures[key]

        for i, (name, fields) in enumerate(zip(self.names, self.defs)):
            shader = fields.get("ShaderName")
            hair = shader == "RenderHair"
            blend = fields.get("BlendMode")
            image = ref(fields, "DiffuseTexture")
            ramp = ref(fields, "Ramp1Texture") if hair else ""
            color = rgb(fields, "DiffuseColor")
            specular = float(fields.get("SpecularIntensity", "0"))
            roughness = float(fields.get("Roughness", "0.5"))
            alpha = max(0.0, min(1.0, float(fields.get("Transparency", "1"))))
            # These flat-black source metals use a separate reflection pass.
            if max(color) <= .001 and specular > .05:
                color = (.21, .20, .19)
            props = {"baseColorFactor": [min(1.0, max(0.0, v)) for v in color] + [alpha],
                     "metallicFactor": 0, "roughnessFactor": min(1.0, max(0.0, roughness))}
            layer = self.layers[i]
            if shader == "RenderOpheliaWingInk":
                # The source uses this noise to drive an animated ink shader.
                # Bake a subdued ink surface with a translucent wing membrane.
                is_wing = name == "opheliawingink"
                if i not in self.baked:
                    noise = self.images[image].convert("L").filter(ImageFilter.GaussianBlur(6))
                    value = np.asarray(noise, np.float32) / 255
                    ink = np.empty((*value.shape, 4), np.uint8)
                    ink[..., :3] = np.clip(np.array([16, 17, 29]) + value[..., None] * (11, 14, 21), 0, 255)
                    ink[..., 3] = (161 + value * 50).astype(np.uint8) if is_wing else 255
                    self.baked[i] = Image.fromarray(ink)
                props["baseColorTexture"] = {"index": texture((name, "ink"), self.baked[i])}
                color = (1., 1., 1.)
                props["baseColorFactor"] = [*color, alpha]
                if not is_wing:
                    blend = "kBLEND_Opaque"
            elif layer and (layer != image or max(color) - min(color) > .01 or color[0] < .99):
                if i not in self.baked:
                    self.baked[i] = roster_layers.bake(
                        self.images.get(image), self.images[layer],
                        [p for p in self.parts if p.material == i], color,
                        float(fields.get("Layer1Strength", "0")), float(fields.get("Layer1Tiling", "1")),
                        fields.get("Layer1SecondUV") == "1", fields.get("Layer1Blend"))
                props["baseColorTexture"] = {"index": texture((name, "baked"), self.baked[i],
                                                              opaque=self.kinds[i] == "skin")}
                color = (1., 1., 1.)
                props["baseColorFactor"] = [*color, alpha]
            elif image:
                source_image = self.images[image]
                if ramp:
                    source_image = hair_diffuse(source_image, self.images[ramp])
                props["baseColorTexture"] = {"index": texture((image, ramp), source_image,
                                                              opaque=self.kinds[i] == "skin")}
            elif ramp:
                # An untextured RenderHair (Lionwhyte's scalp): the ramp's colour as the
                # character's textured hair shows it on average, under that hair's tint. Its own
                # darker tint (roots) read as a brown cap under the few strands left over it.
                swatch, tint = self.ramp_fill(ramp)
                props["baseColorTexture"] = {"index": texture((name, "ramp"), swatch)}
                color = tint or color
                props["baseColorFactor"] = [min(1.0, max(0.0, v)) for v in color] + [alpha]
            elif blend == "kBLEND_Alpha":
                solid = Image.new("RGBA", (4, 4), (255, 255, 255, round(min(alpha, .68) * 255)))
                props["baseColorTexture"] = {"index": texture((name, "translucent"), solid)}
            mat = {"name": name, "pbrMetallicRoughness": props}
            if fields.get("DoubleSided") == "1":
                mat["doubleSided"] = True
            if blend == "kBLEND_BinaryAlpha" or hair and blend == "kBLEND_Alpha":
                mat["alphaMode"], mat["alphaCutoff"] = "MASK", .4
            elif blend == "kBLEND_Alpha":
                mat["alphaMode"] = "BLEND"
            normal = ref(fields, "Normal1Texture")
            tile = float(fields.get("Normal1Tiling", "1"))
            if normal and abs(tile - 1) < .05 and float(fields.get("Normal1Scale", "1")) > 0:
                mat["normalTexture"] = {"index": texture((normal, "normal"), unpack_normal(self.images[normal]))}
            doc["materials"].append(mat)
            self.lighting[name + ".mat"] = lighting(self.kinds[i], fields, color, alpha)

    def ramp_fill(self, ramp):
        """(a small opaque swatch, tint): the mean colour the character's textured hair gets
        from this ramp (over its strands' coverage) and that hair's DiffuseColor; the ramp's
        own mean and None without such hair."""
        texels, tint = [], None
        for f in self.defs:
            image = ref(f, "DiffuseTexture")
            if f.get("ShaderName") == "RenderHair" and image and ref(f, "Ramp1Texture") == ramp:
                px = np.asarray(hair_diffuse(self.images[image], self.images[ramp]), np.float32)
                cover = px[..., 3] > 128
                if cover.any():
                    texels.append(px[cover][:, :3])
                    tint = tint or rgb(f, "DiffuseColor")
        if texels:
            mean = np.concatenate(texels).mean(0)
        else:
            mean = np.asarray(self.images[ramp].convert("RGB"), np.float32).reshape(-1, 3).mean(0)
        return Image.new("RGBA", (4, 4), tuple(int(round(v)) for v in mean) + (255,)), tint


# Where a continuous skirt's leg weights go: "pelvis" (the hem hangs straight whatever the legs
# do), or a share (0..1) to the thigh of the leg it was on, the rest to the pelvis, so the skirt
# opens with a wide stance but not with the knees.
SKIRT_MODE = {"doviculus": "pelvis", "drowned_ophelia": "pelvis"}
# Hips the source never modelled under a pinned skirt (roster_fill.hips), in that material.
# Following the legs instead tore the tabard (ghcheck 59.5 -> 549 at the thigh, 1063 half).
HIP_FILL = {"doviculus": "characters/bipeds/d01_avatar/materials/d01_avatar_leather"}


def skirt_to(part, names, leg_joints, pelvis, mode):
    """Move a part's weights on leg-chain joints to the pelvis, or `mode` of each to its side's
    thigh (Lf_Leg / Rt_Leg) and the rest to the pelvis; keep the top four, normalised."""
    if mode == "pelvis":
        part.joints[leg_joints[part.joints]] = pelvis
        return
    thigh = {side: names.index(f"{side}_Leg") for side in ("Lf", "Rt")}
    for v in range(len(part.joints)):
        row = {}
        for j, w in zip(part.joints[v], part.weights[v]):
            if w <= 0:
                continue
            if leg_joints[j]:
                side = names[j][:2] if names[j][:2] in thigh else None
                if side:
                    row[thigh[side]] = row.get(thigh[side], 0) + w * mode
                row[pelvis] = row.get(pelvis, 0) + w * (1 - mode if side else 1)
            else:
                row[j] = row.get(j, 0) + w
        top = sorted(row.items(), key=lambda kv: -kv[1])[:4]
        total = sum(w for _, w in top)
        part.joints[v] = 0
        part.weights[v] = 0
        for k, (j, w) in enumerate(top):
            part.joints[v, k] = j
            part.weights[v, k] = w / total


def configure_parts(character, names, parents, worlds, parts, materials, source):
    eyes = []
    seen = set()
    pelvis = names.index("Pelvis")
    leg_roots = {names.index("Lf_Leg"), names.index("Rt_Leg")}
    leg_joints = []
    for i, parent in enumerate(parents):
        leg_joints.append(i in leg_roots or parent >= 0 and leg_joints[parent])
    for i, part in enumerate(parts):
        short = materials[part.material].rsplit("/", 1)[-1].lower()
        if short in {"eyes", "eye", "irises", "pupils", "eyecolor"} or "eyecolor" in short or short.endswith("_eyes"):
            eyes.append(i)
        if short in {"corneas", "avatarcornea", "eyecornea", "chrome_stagerig", "nomaterial"}:
            part.faces = part.faces[:0]
        if character.id == "eddie" and short in {"wing_structure", "wingwebbing"}:
            # the avatar rig carries Eddie's demon wings, hidden as build_eddie.py did
            part.faces = part.faces[:0]
        if source:
            continue
        if character.id == "lionwhyte" and short == "hairwings":
            # Keep the style's compact head pieces. The extended flight pieces
            # are in the source GLB with the joints that actually drive them.
            if np.abs(part.positions[:, 0]).max() > .72:
                part.faces = part.faces[:0]
            key = part.positions.tobytes()
            if key in seen:
                part.faces = part.faces[:0]
            seen.add(key)
        if character.id == "drowned_ophelia" and short in {"opheliawingink", "wingbones"}:
            center = worlds[names.index("Wings_Main"), 3, :3]
            part.positions[:] = center + (part.positions - center) * [.36, .61, .72]
        if character.id == "drowned_ophelia" and short == "tentacleink":
            # The game's tentacle chains attach to a simulated hem. Binding
            # the chains to individual ankles pulls them across the stage.
            part.joints[:, 0] = pelvis
            part.joints[:, 1:] = 0
            part.weights[:, 0] = 1
            part.weights[:, 1:] = 0
        if character.id == "ozzy" and short in {"robebody", "robefringe"}:
            # Keep the continuous lower robe on one attachment; shoulder and
            # sleeve weights still follow their original arm bones.
            part.joints[np.asarray(leg_joints)[part.joints]] = pelvis
        if character.id in SKIRT_MODE and (
                short == "d01_avatar_cloth" or character.id == "drowned_ophelia" and i in {11, 20}):
            # The continuous skirt crosses both legs. Its hem must stay on a
            # common attachment while the legs bend independently inside it.
            skirt_to(part, names, np.asarray(leg_joints), pelvis, SKIRT_MODE[character.id])
        if character.id == "kage" and short in {"a25_kage_leather", "a09_girl_chrome"}:
            for side in ("Lf", "Rt"):
                links = [names.index(f"{side}_{link}") for link in ("Elbow", "Forearm", "Wrist")]
                part.joints[np.isin(part.joints, links)] = links[1]
        if character.id == "mangus" and short in {"pants", "fur", "leather"}:
            for side in ("Lf", "Rt"):
                clavicle = names.index(f"{side}_Clavicle")
                part.joints[part.joints == clavicle] = names.index("Spine3")
        if character.id == "doviculus" and short in {"d01_avatar_wing", "d01_avatar_wing_web"}:
            center = worlds[names.index("Wings"), 3, :3]
            part.positions[:] = center + (part.positions - center) * [.58, .70, .8]
    if character.id == "lionwhyte" and not source:
        # The kept top strands bind spread out like the wings they belong to; hang them.
        roster_hair.drape(names, parents, worlds, parts, r"((?:Lf|Rt)_Tp_(?:[A-Z][a-z]?_)*)Hair(\d)")
    return eyes


AXIS = np.array([[-1, 0, 0], [0, 0, 1], [0, 1, 0]], np.float64)  # build_dropin.fit's


def eye_map(names):
    """{source joint: RB3 joint} for the eyes and upper lids the rig has. Folded into the head,
    the eyes never followed RB3's look-at and the lids never blinked. Eyeballs go on bone_X-eye,
    upper lids on bone_X-lid-blink (the game blinks it about bone_X-lid, at the eye-base: the
    eyeball's centre once fit_eyes puts the eye-base there). Lower lids stay on the head: RB3's
    bone_X-eyelid-low sits at its own head's place and they hardly move in a blink."""
    out = {}
    for src, rb3 in (("Lf", "L"), ("Rt", "R")):
        for name, target in ((f"{src}_Eye", "eye"), (f"{src}_Tp_EyeLid", "lid-blink"),
                             (f"{src}_TopEyeLid", "lid-blink")):
            if name in names:
                out[name] = f"bone_{rb3}-{target}.mesh"
    return out


# RB3's blink turns the upper lid a fixed angle (male 27 deg, female 16), too little to shut most
# of these eyes; band3 multiplies it by the sidecar's blink_scale. Picked with tools/ghcheck/
# blink.py --sweep --scales --stop 1.0,0.3 (2026-11-24): the smallest scale hiding >= 95% of the
# eyeball (past it the lid swings on and the eye opens again: Kill Master 47% at 2). Ophelia
# tops out at 85%, Ophelia (Robed) at 92%; the Baron and Ozzy (sunglasses) couldn't be
# measured and take the men's 1.5. Doviculus's rig has no eyes or lids (a masked face).
BLINK_SCALE = {"eddie": 1.5, "lars": 1.5, "kage": 1.5, "lionwhyte": 1.5, "lita": 1.5, "mangus": 2.0,
               "drowned_ophelia": 2.0, "ophelia": 2.0, "ophelia_robed": 1.5, "baron": 1.5, "ozzy": 1.5}
# CharEyes stops a closing upper lid where its -blink joint passes the lower lid's, which sits
# at RB3's face (high on the women's eyes: Ophelia stalled at 64% at any scale). The lower
# lid's -blink joint (no vertices on it) goes to the eyeball's centre + radius * (-a up + b
# forward) through the sidecar, as gh2gltf.LID_STOP does for GH2's alternas.
LID_STOP = (1.0, 0.3)


def fit_eyes(names, worlds, joints, fitted, rig, scale, parts):
    """Put each bone_X-eye-base at the source eyeball's centre and its eye, lid and lid-blink at
    RB3's offsets from it (the bind); return the .lengths sidecar's extra lines: each
    eye-base's local translation in the head's frame, so band3 puts it there in game too (as
    tools/gh2 does for GH2's lid pivots), and each lower lid's -blink joint at LID_STOP."""
    from gh2gltf import orthonormal
    from lengths import orthonormal_rot
    index = {j: i for i, j in enumerate(joints)}
    head = fitted[index["bone_head.mesh"]]
    up, fwd = (orthonormal_rot(head)[k] for k in (0, 1))  # the head's local X is up, Y forward
    extra = {}
    for src, rb3 in (("Lf", "L"), ("Rt", "R")):
        base = f"bone_{rb3}-eye-base.mesh"
        if f"{src}_Eye" not in names or base not in index:
            continue
        centre = worlds[names.index(f"{src}_Eye"), 3, :3] @ AXIS * scale
        fitted[index[base]] = orthonormal(rig.world[base])
        fitted[index[base]][3, :3] = centre
        for child, parent in ((f"bone_{rb3}-eye.mesh", base), (f"bone_{rb3}-lid.mesh", base),
                              (f"bone_{rb3}-lid-blink.mesh", f"bone_{rb3}-lid.mesh")):
            if child in index:
                rel = orthonormal(rig.world[child]) @ np.linalg.inv(orthonormal(rig.world[parent]))
                fitted[index[child]] = rel @ fitted[index[parent]]
        extra[base] = (centre - head[3, :3]) @ np.linalg.inv(orthonormal_rot(head))
        eye = index.get(f"bone_{rb3}-eye.mesh")
        low = f"bone_{rb3}-eyelid-low.mesh"
        verts = [p.positions[p.joints[np.arange(len(p.joints)), p.weights.argmax(1)] == eye]
                 for p in parts if len(p.faces)] if eye is not None else []
        verts = np.concatenate(verts) if verts else np.zeros((0, 3))
        if len(verts) < 8 or low not in rig.world:
            continue
        radius = float(np.median(np.linalg.norm(verts - centre, axis=1)))
        # bone_X-eyelid-low stays at RB3's offset from the head; its -blink child moves
        lid = orthonormal(rig.world[low]) @ np.linalg.inv(orthonormal(rig.world["bone_head.mesh"])) @ head
        stop = centre + radius * (-LID_STOP[0] * up + LID_STOP[1] * fwd)
        extra[f"bone_{rb3}-eyelid-low-blink.mesh"] = (stop - lid[3, :3]) @ np.linalg.inv(orthonormal_rot(lid))
    return extra


def bake_and_patch(path, glb, material_writer, eye_parts, mesh_tag):
    from shade_lita import bake_character_ao
    d = milo.MiloDir(str(path))
    materials = {name: data for name, data in material_writer.lighting.items() if name in d.names("Mat")}
    # RB3's detail maps go only on its skin and hair shaders, which these Mats don't use
    matlight.patch(str(path), materials, detail=False)
    eyes = "|".join(f"{i:02d}" for i in eye_parts) or "never"
    bake_character_ao(path, glb, set(materials), rf"gltf_{mesh_tag}_({eyes})\.mesh$")


def build(character):
    work = OUT / "build" / character.id
    work.mkdir(parents=True, exist_ok=True)
    (OUT / "source_glb").mkdir(parents=True, exist_ok=True)
    names, parents, worlds = read_rig(resources("Rig", [character.path])[character.path])
    raw, size = get_mesh(character.path)
    source_parts, materials = read_mesh(raw, size, len(names))
    surfaces = Materials(materials, source_parts)
    configure_parts(character, names, parents, worlds, source_parts, materials, source=True)
    source = OUT / "source_glb" / f"{character.id}.glb"
    export(source, names, parents, worlds, source_parts, materials,
           mesh_tag=character.id, material_writer=surfaces)

    parts, _ = read_mesh(raw, size, len(names))
    eye_parts = configure_parts(character, names, parents, worlds, parts, materials, source=False)
    rig = Skeleton(DEFAULT_SKELETON, character.gender)
    joints, hierarchy, fitted = fit(names, parents, worlds, parts, rig,
                                    stable_torso=True, scale=character.scale, extra_map=eye_map(names))
    eye_bases = fit_eyes(names, worlds, joints, fitted, rig, character.scale, parts)
    if character.id in HIP_FILL:
        roster_fill.hips(parts, joints, fitted, materials, HIP_FILL[character.id])
    for subset, radius in roster_seams.TARGETS.get(character.id, {}).items():
        roster_seams.smooth(parts[subset], len(joints), radius)
    physics_log = []
    fitted, physics = roster_physics.add_physics(character, names, worlds, source_parts, parts,
                                                rig, joints, hierarchy, fitted, physics_log.append)
    glb = work / f"{character.prefab}.glb"
    export(glb, joints, hierarchy, fitted, parts, materials,
           mesh_tag=character.id, material_writer=surfaces)
    folder = CUSTOM / "gen"
    folder.mkdir(parents=True, exist_ok=True)
    target = folder / f"{character.prefab}.milo_xbox"
    exe = REPO / "out/thirdparty/gltfmilo/release/MiloGLTFUtils.exe"
    ok, log = convert(str(exe), str(glb), str(target), str(work))
    (work / "gltfmilo.log").write_text(log, encoding="utf-8")
    if not ok:
        raise ValueError(f"glTFMilo failed for {character.id}")
    write_lengths(str(glb), character.prefab, character.gender, DEFAULT_SKELETON, "full", str(OUT / "dropin"),
                  extra=eye_bases, blink_scale=BLINK_SCALE.get(character.id))
    (folder / character.prefab).write_bytes(chardesc(character.prefab, character.gender))
    bake_and_patch(target, glb, surfaces, eye_parts, character.id)
    if physics:
        (work / f"{character.prefab}.hair.json").write_text(json.dumps(physics, indent=2), encoding="utf-8")
        roster_physics.hairphys.patch(str(target), physics, note=physics_log.append)
        (work / "physics.log").write_text("\n".join(physics_log), encoding="utf-8")
    print(f"{character.id}: {len(names)} source joints, {sum(len(p.faces) for p in parts):,} Band3 triangles, "
          f"{target.stat().st_size:,} bytes", flush=True)
    return character


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("characters", nargs="*")
    parser.add_argument("--jobs", type=int, default=3)
    args = parser.parse_args()
    if set(args.characters) - {c.id for c in CAST}:
        parser.error("Unknown character")
    cast = [c for c in CAST if not args.characters or c.id in args.characters]
    others = []
    with ProcessPoolExecutor(max_workers=args.jobs) as pool:
        futures = {c: pool.submit(build, c) for c in cast}
        for character, future in futures.items():
            try:
                future.result()
            except Exception as error:
                print(f"{character.id}: {error!r}", flush=True)
                others.append(character)
    if others:
        raise SystemExit(f"{len(others)} build(s) failed")
    if not args.characters:
        (CUSTOM / "names_bl_roster.txt").write_text(
            "".join(f"{c.prefab}\t[BL] {c.name}\n" for c in CAST), encoding="ascii")


if __name__ == "__main__":
    main()

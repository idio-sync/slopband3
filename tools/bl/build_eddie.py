"""Build Eddie Riggs from the standard human rig in the local Steam install."""
import argparse
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from lita_probe import REPO, WORK, add_materials, export, read_mesh, read_rig, resources
from package_probe import STEAM_PACKS, index, unpack
from build_dropin import fit
from gh2gltf import DEFAULT_SKELETON, Skeleton
from gh2_meta import chardesc
from dropin import convert, write_lengths
import matlight

STAGE = WORK / "eddie"
BASE = "characters/bipeds/a01_avatar/rig/a01_avatar"
PREFAB = "prefab_bl_eddie"
DROPIN = STAGE / "dropin"
CUSTOM = DROPIN / "game/char/main/custom/characters"
GLB = STAGE / f"{PREFAB}.glb"
MILO = CUSTOM / "gen" / f"{PREFAB}.milo_xbox"
HIDDEN = {"wing_structure", "wingwebbing", "avatarcornea"}


def fetch_mesh():
    header = STEAM_PACKS / "RgS_Faction.~h"
    mesh = next(record for record in index(header)
                if record.path == BASE and record.kind == "Mesh")
    with header.with_suffix(".~p").open("rb") as payload:
        return unpack(payload, mesh), mesh.content_size


def eddie_materials(doc, writer, materials):
    add_materials(
        doc, writer, materials,
        normal_materials={"avatarshoes", "vest", "skin", "shirt", "jeans", "avatarzipper",
                          "avatar_backpatch", "avatar_hairsheet", "avatar_teeth"},
        color_overrides={"chrome": [.43, .43, .43], "hair": [1, 1, 1],
                         "avatar_hairsheet": [1, 1, 1], "jeans": [.82, .82, .82],
                         "shirt": [.65, .65, .65]},
    )


def build():
    STAGE.mkdir(parents=True, exist_ok=True)
    names, parents, worlds = read_rig(resources("Rig", [BASE])[BASE])
    mesh, content_size = fetch_mesh()
    parts, materials = read_mesh(mesh, content_size, len(names))
    keep = []
    for part in parts:
        if materials[part.material].rsplit("/", 1)[-1] in HIDDEN:
            part.faces = part.faces[:0]
        else:
            keep.append(part.material)
    material_ids = {old: new for new, old in enumerate(sorted(set(keep)))}
    for part in parts:
        part.material = material_ids.get(part.material, 0)
    materials = [materials[i] for i in material_ids]
    triangles = sum(len(part.faces) for part in parts if
                    not materials[part.material].endswith("/nomaterial"))
    print(f"Eddie human LOD0: {len(names)} source joints and {triangles:,} rendered triangles")

    skeleton = Skeleton(DEFAULT_SKELETON, "male")
    names, parents, worlds = fit(names, parents, worlds, parts, skeleton, stable_torso=True)
    print(f"Mapped to {len(names)} RB3 joints")
    export(GLB, names, parents, worlds, parts, materials,
           mesh_tag="eddie", material_writer=eddie_materials)
    MILO.parent.mkdir(parents=True, exist_ok=True)
    exe = REPO / "out/thirdparty/gltfmilo/release/MiloGLTFUtils.exe"
    ok, log = convert(str(exe), str(GLB), str(MILO), str(STAGE))
    (STAGE / "gltfmilo.log").write_text(log, encoding="utf-8")
    if not ok:
        raise RuntimeError("Eddie glTFMilo conversion failed")
    write_lengths(str(GLB), PREFAB, "male", DEFAULT_SKELETON, "full", str(DROPIN))
    (MILO.parent / PREFAB).write_bytes(chardesc(PREFAB, "male"))
    (CUSTOM / "names_bl_eddie.txt").write_text(f"{PREFAB}\t[BL] Eddie Riggs\n", encoding="ascii")


def patch_materials():
    # glTFMilo copies each base texture but leaves the diffuse multiplier white.
    # The source applies its brown tint to the separate iris mesh, not the sclera.
    vest_color = [0.1254902, 0.1254902, 0.1254902, 1]
    no_second_specular = [0, 0, 0, 20]
    matlight.patch(str(MILO), {
        "vest.mat": {"color": vest_color, "specular": [0.065, 0.06, 0.055, 24],
                     "specular2": no_second_specular},
        "avatar_backpatch.mat": {"color": vest_color, "specular": [0.045, 0.04, 0.035, 24],
                                 "specular2": no_second_specular},
        "avatar_eyecolor.mat": {"color": [0.55372, 0.37477612, 0.24695912, 1],
                                "specular": [0, 0, 0, 24], "specular2": no_second_specular},
        "eyes.mat": {"specular": [0.07, 0.07, 0.07, 35], "specular2": no_second_specular},
    }, detail=False)


def shade():
    from shade_lita import bake_character_ao
    matlight.patch(str(MILO), {
        "face.mat": {"specular": [0.09, 0.07, 0.06, 13],
                     "rim": [0.35, 0.09, 0.05, 3]},
        "skin.mat": {"specular": [0.11, 0.09, 0.08, 15],
                     "rim": [0.35, 0.09, 0.05, 3]},
        "avatar_hairsheet.mat": {"specular": [0.12, 0.11, 0.10, 23]},
        "hair.mat": {"specular": [0.09, 0.08, 0.07, 20]},
        "chrome.mat": {"specular": [0.57, 0.57, 0.57, 29]},
        "shirt.mat": {"specular": [0.035, 0.035, 0.035, 14]},
        "jeans.mat": {"specular": [0.07, 0.07, 0.07, 18]},
    })
    bake_character_ao(MILO, GLB, {"face.mat", "skin.mat", "hair.mat", "avatar_hairsheet.mat"},
                      r"gltf_eddie_(20|21)\.mesh$")
    patch_materials()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--shade-only", action="store_true")
    mode.add_argument("--colors-only", action="store_true")
    args = parser.parse_args()
    if args.colors_only:
        patch_materials()
    elif args.shade_only:
        shade()
    else:
        build()
    print(f"{MILO} ({MILO.stat().st_size:,} bytes)")

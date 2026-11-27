"""Apply the Guitar Hero import's lighting and AO to Lita's staged Milo."""
import re
import sys

import numpy as np

from bl_paths import REPO, WORK

sys.path.insert(0, str(REPO / "tools" / "gh2"))
import ao
import matlight


def bake_character_ao(milo, glb, soft_materials, eye_pattern):
    # The overlapping hair cards and bangs should shade the face without
    # treating this game's stylized hair as a solid light blocker.
    original_compute = ao.compute

    def softened(meshes, mats, alphas, note=print):
        result = original_compute(meshes, mats, alphas, note)
        for index, sh in result.items():
            mesh = meshes[index]
            strength = 0.42 if mesh["mat"] in soft_materials else 0.65
            normal = mesh["normal"]
            sh[:, 0] = sh[:, 0] * strength + (1 - strength) * ao.UNOCCLUDED
            sh[:, 1:] = (sh[:, 1:] * strength +
                         (1 - strength) * (2 * np.pi / 3) * ao.Y1 * normal)
        return result

    ao.compute = softened
    original_eye_name = ao.EYE_NAME
    ao.EYE_NAME = re.compile(eye_pattern)
    try:
        ao.bake(str(milo), str(glb))
    finally:
        ao.compute = original_compute
        ao.EYE_NAME = original_eye_name


if __name__ == "__main__":
    milo_path = (WORK / "dropin/game/char/main/custom/characters/gen/prefab_bl_lita.milo_xbox")
    matlight.patch(str(milo_path), {
        "litaskin.mat": {"specular": [0.19, 0.15, 0.13, 15],
                         "rim": matlight.RB3_SKIN_RIM},
        "litahair.mat": {"specular": [0.21, 0.19, 0.14, 20],
                         "specular2": [0.20, 0.17, 0.12, 10]},
        "litachrome.mat": {"specular": [0.57, 0.57, 0.57, 29]},
        "litaleather.mat": {"specular": [0.18, 0.16, 0.15, 22]},
        "litaleatherclothes.mat": {"specular": [0.25, 0.22, 0.21, 28]},
    })
    bake_character_ao(milo_path, WORK / "prefab_bl_lita.glb", {"litaskin.mat", "litahair.mat"},
                      r"gltf_lita_(38|39)\.mesh$")

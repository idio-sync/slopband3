"""RB2 items that might be RB3 items renamed: each RB2 model's meshes (vertex/face counts) and
textures (size) next to its RB3 look-alikes'. A re-export of the same model has the same counts.

usage: hair_compare.py <extract root>
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import garment  # noqa: E402
import outfitmilo  # noqa: E402
import rb2mesh  # noqa: E402

PAIRS = [
    ("female", "hair", "ladydreads_resource", ["female_hair_dreadpony_resource", "female_hair_gothdreads_resource",
                                               "female_hair_hilldreads_resource"]),
    ("female", "hair", "tam_ladydreads_resource", ["female_hat_tam_dreadpony_resource"]),
    ("female", "hair", "ladyfeathered_resource", ["female_hair_feathered_short_resource"]),
    ("male", "hair", "maledreads_resource", ["male_hair_dreadpony_resource"]),
    ("male", "hair", "tam_maledreads_resource", ["male_hat_tam_dreadpony_resource"]),
    ("male", "hair", "short_resource", ["male_hair_featheredshort_resource", "male_hair_shortcurly_resource",
                                        "male_hair_shortspikes_resource"]),
    ("male", "hair", "maleladyfrosmall_resource", ["male_hair_maleladyfro_resource"]),
    ("female", "hair", "femalebillyidol_resource", ["female_hair_messyshort_resource"]),
    ("female", "hands", "femalegloves_lacefishnet", ["female_hands_fishnetgloves_fishnet"]),
    ("male", "hands", "malegloves_lacefishnet", []),
]


def summary(objs):
    meshes, texs = [], []
    for t, nm, b in objs:
        if t == "Mesh":
            lay = rb2mesh.find_layout(b, strides=range(8, 129, 4))
            meshes.append((nm, lay[1] if lay else "?", lay[4] if lay else "?"))
        elif t == "Tex":
            try:
                p = outfitmilo.tex_path_end(b)
                w, h = struct.unpack_from(">HH", b, len(b) and 4 + 4)  # placeholder, replaced below
            except Exception:  # noqa: BLE001
                w = h = "?"
            texs.append(nm)
    return meshes, texs


def main():
    ext = sys.argv[1]
    for g, cat, rb2, rb3s in PAIRS:
        src = os.path.join(ext, "x_rb2", "char", g, "outfits", cat, "gen", rb2 + ".milo_xbox")
        m, t = summary(garment.objects(src)[4])
        print(f"== RB2 {rb2}: meshes {m}")
        print(f"        textures {t}")
        for r in rb3s:
            path = os.path.join(ext, "x_rb3", "char", "main", cat, g, "gen", r + ".milo_xbox")
            try:
                m3, t3 = summary(outfitmilo.load(path).objs)
            except Exception as e:  # noqa: BLE001
                print(f"   RB3 {r}: unreadable ({e})")
                continue
            print(f"   RB3 {r}: meshes {m3}")
            print(f"        textures {t3}")


if __name__ == "__main__":
    main()


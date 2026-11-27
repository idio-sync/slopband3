"""For each garment.ITEMS item: does it hold meshes, which resource milo it names, does that exist."""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import garment  # noqa: E402


def main():
    ext = sys.argv[1]
    for item, (g, cat, _, _) in garment.ITEMS.items():
        src = os.path.join(ext, "x_rb2", "char", g, "outfits", cat, "gen", item + ".milo_xbox")
        _, _, _, dir_data, objs = garment.objects(src)
        meshes = [nm for t, nm, _ in objs if t == "Mesh"]
        res = sorted({m.decode() for m in re.findall(rb"[A-Za-z0-9_]+_resource\.milo", dir_data)})
        base = item.split("_")[0]
        path = os.path.join(ext, "x_rb2", "char", g, "outfits", cat, base, "gen", f"{base}_resource.milo_xbox")
        print(f"{item:32s} meshes {len(meshes):2d} names {res} resource file {os.path.exists(path)}")


if __name__ == "__main__":
    main()

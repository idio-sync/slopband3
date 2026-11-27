"""List each Mesh's bone names in a garment milo built by garment.py (RB2 layout).

usage: meshbones.py <milo> [mesh name filter]
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import garment  # noqa: E402


def main():
    _, _, _, _, objs = garment.objects(sys.argv[1])
    want = sys.argv[2] if len(sys.argv) > 2 else ""
    trans = {nm for t, nm, _ in objs if t == "Trans"}
    for t, nm, b in objs:
        if t != "Mesh" or want not in nm:
            continue
        _, bones, _ = garment.mesh_bones(b)
        print(nm, [(n, "file" if n in trans else "-") for n, _ in bones])


if __name__ == "__main__":
    main()

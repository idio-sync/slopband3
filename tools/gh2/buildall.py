"""Build .glb files (both bind modes), previews and proportion tables for GH2 outfits.

usage: buildall.py [outfit dir ...] [--work <dir>] [--no-render] [--extract DIR]
                   [--skeleton PATH]

Writes <work>/<dir>/<dir>_gh2.glb, <dir>_rb3.glb, the PNG textures, <dir>_*.report.txt,
preview_<dir>.png (gh2 bind: bind pose front/side + the same mesh on RB3's rest skeleton)
and <work>/proportions.md. Default: all 19 outfits. Run extract.py first.
"""
import argparse
import os
import sys
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import extract  # noqa: E402
import gh2gltf  # noqa: E402
import proportions  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DEFAULT_WORK = rb_imports.path(r"gh2-work")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("outfits", nargs="*")
    ap.add_argument("--work", default=DEFAULT_WORK)
    ap.add_argument("--no-render", action="store_true")
    ap.add_argument("--extract", default=gh2gltf.DEFAULT_EXTRACT)
    ap.add_argument("--skeleton", default=gh2gltf.DEFAULT_SKELETON)
    a = ap.parse_args()
    skel = gh2gltf.Skeleton(a.skeleton)
    rb3 = proportions.positions(a.skeleton)
    tables, failed = [], []
    for dn in a.outfits or extract.OUTFITS:
        src = gh2gltf.find_milo(dn, a.extract)
        out = os.path.join(a.work, dn)
        try:
            for bind in ("gh2", "rb3"):
                ex = gh2gltf.Exporter(src, skel, bind)
                glb = ex.export(os.path.join(out, f"{dn}_{bind}.glb"))
                with open(os.path.splitext(glb)[0] + ".report.txt", "w", encoding="utf-8") as f:
                    f.write("\n".join(ex.log) + "\n")
                warn = [s for s in ex.log if "WARNING" in s or "missing" in s or "not found" in s]
                print(f"{dn} {bind}: ok" + ("; " + "; ".join(warn) if warn else ""))
            tables.append(proportions.table(dn, proportions.positions(src), rb3))
            if not a.no_render:
                import subprocess
                subprocess.run([sys.executable, "-I", os.path.join(os.path.dirname(__file__), "render.py"),
                                os.path.join(out, f"{dn}_gh2.glb"), os.path.join(out, f"preview_{dn}.png"),
                                "--size", "480", "--rb3-rest", a.skeleton], check=True)
        except Exception:
            traceback.print_exc()
            failed.append(dn)
    if not a.outfits:  # a partial run leaves the full table alone
        with open(os.path.join(a.work, "proportions.md"), "w", encoding="utf-8") as f:
            f.write("\n".join(tables))
    print("failed:", failed or "none")


if __name__ == "__main__":
    main()

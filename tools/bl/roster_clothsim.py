import sys

from scipy.spatial import cKDTree

from bl_paths import REPO

sys.path.insert(0, str(REPO / "tools/ghcheck"))
import clothsim


def nearest(a, b):
    distances, ids = cKDTree(b).query(a)
    return ids, distances


if __name__ == "__main__":
    clothsim.vcl.nearest = nearest
    clothsim.main()

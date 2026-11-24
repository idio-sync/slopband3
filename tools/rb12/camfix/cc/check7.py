"""build7 vs build6 for the changed host files: decompressed streams same length, only 'z' edits."""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
from miloedit import Milo  # noqa: E402

P = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
for line in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "build7.log")):
    rel = line.split("\t")[0]
    a = Milo(os.path.join(P, "venue_build6", "game", rel)).stream()
    b = Milo(os.path.join(P, "venue_build7", "game", rel)).stream()
    d = [i for i in range(min(len(a), len(b))) if a[i] != b[i]]
    print(os.path.basename(rel), "same-len" if len(a) == len(b) else "LEN DIFF", len(d), "edits",
          "all->z" if all(b[i] == ord("z") for i in d) else "NOT z", "from", sorted({chr(a[i]) for i in d}))

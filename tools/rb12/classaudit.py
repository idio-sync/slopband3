"""Classes used in old (RB1/RB2) milos, top-level and embedded, vs RB3's registered set.

usage: classaudit.py <decomp src dir> <old extract root>...
Registered = REGISTER_OBJ_FACTORY(X) / REGISTER_OBJ_FACTORY_FUNC(X) names in the decomp,
plus FixClassName's renames for v25 files.
"""
import collections
import glob
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import miloinfo  # noqa: E402

src = sys.argv[1]   # an RB3 extract root: classes found in its milos count as registered
reg = set()
HDR0 = re.compile(rb"\x00\x00\x00[\x0a-\x1c]\x00\x00\x00([\x03-\x18])")


def tables(d):
    for m in HDR0.finditer(d):
        r = miloinfo.R(d)
        r.p = m.start() + 4
        try:
            cls = r.s()
            if not re.fullmatch(r"[A-Z]\w+Dir|Character|WorldInstance|RndDir|ObjectDir", cls):
                continue
            r.s(); r.u32(); r.u32()
            n = r.u32()
            if not 0 < n < 5000:
                continue
            out = []
            for _ in range(n):
                t = r.s()
                r.s()
                if not re.fullmatch(r"[A-Z][A-Za-z0-9]+", t):
                    raise ValueError
                out.append(t)
            yield out
        except Exception:  # noqa: BLE001
            continue


for f in glob.glob(os.path.join(src, "**", "*.milo_xbox"), recursive=True):
    _, d = miloinfo.decompress(open(f, "rb").read())
    for t in tables(d):
        reg |= set(t)
RENAMED = {"CharClipSamples", "BandMeshLauncher", "P9TransDraw", "RenderedTex", "CompositeTexture",
           "BandFx", "TexMovie"}
HDR = re.compile(rb"\x00\x00\x00[\x0a-\x1c]\x00\x00\x00([\x03-\x18])")

uses = collections.defaultdict(set)
for root in sys.argv[2:]:
    for f in glob.glob(os.path.join(root, "world", "**", "*.milo_xbox"), recursive=True):
        rel = os.path.relpath(f, root)
        only = os.environ.get("CLASSAUDIT_ONLY")   # e.g. theater: just that class's files
        skip = ("video", "blank") if only else ("theater", "video", "blank")
        if (only and only not in rel) or any(k in rel for k in skip) or rel.endswith(
                ("small_club.milo_xbox", "big_club.milo_xbox", "arena.milo_xbox",
                 "theater.milo_xbox")) or "_char." in rel:
            continue
        _, d = miloinfo.decompress(open(f, "rb").read())
        # every plausible dir header: rev, class, name, u32, u32, count, entries
        for m in HDR.finditer(d):
            r = miloinfo.R(d)
            r.p = m.start() + 4
            try:
                cls = r.s()
                if not re.fullmatch(r"[A-Z]\w+Dir|Character|WorldInstance|RndDir|ObjectDir", cls):
                    continue
                r.s(); r.u32(); r.u32()
                n = r.u32()
                if not 0 < n < 5000:
                    continue
                for _ in range(n):
                    t = r.s()
                    r.s()
                    if not re.fullmatch(r"[A-Z][A-Za-z0-9]+", t):
                        raise ValueError
                    uses[t].add(os.path.basename(root) + ":" + rel)
            except Exception:  # noqa: BLE001
                continue
missing = sorted(t for t in uses if t not in reg and t not in RENAMED)
print(f"registered in decomp: {len(reg)}; classes used by old files: {len(uses)}")
for t in missing:
    files = sorted(uses[t])
    print(f"{t:22s} {len(files):3d} files: " + ", ".join(files[:6]))

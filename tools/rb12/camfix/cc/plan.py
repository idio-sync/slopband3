"""Clubs/arenas camera check: venue -> host, per-host shot lists.

Writes cc/list_<host>.txt (single-frame forced pass: gameplay shots the director can pick for the
test band) and cc/multi_<host>.txt (3-frame pass: shots that drift into walls), cc/venues.tsv.
Clubs: coop_* categories minus *_ps3 (never picked in clubs, bc12 natural runs).
Arenas: coop_* categories minus the other band layouts' copies (coop_[arena_](ps3|gk|kg|kb|bk)_*).
Multi: arenas coop_bs_* (as the theaters); clubs categories *_behind or coop_d_* (drummer).
"""
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
X3 = os.path.join(os.environ.get("RB12_EXTRACT", ""), "x_rb3", "world", "venue")
B6 = os.path.join(os.environ.get("RB12_PROBE", os.path.join(HERE, "..", "..", "..", "..", "out", "rb12_probe")), "venue_build6", "game", "world", "venue")
DONE = {"big_club_12_rb1"}


def host_of(venue):
    cls, num = re.match(r"(small_club|big_club|arena)_(\d+)_rb\d$", venue).groups()
    name = f"{cls}_{num}"
    return name if os.path.isdir(os.path.join(X3, cls, name)) else f"{cls}_01"


def shots(host):
    out = []
    for line in open(os.path.join(HERE, f"shots_{host}.txt")):
        p = line.split()
        if len(p) >= 2 and p[1] != "?":
            out.append((p[0], p[1]))
    return out


def gameplay(host):
    arena = host.startswith("arena")
    res = []
    for n, c in shots(host):
        if not c.startswith("coop_"):
            continue
        if arena and re.match(r"coop_(arena_)?(ps3|gk|kg|kb|bk)_", n):
            continue
        if not arena and "_ps3" in n:
            continue
        res.append((n, c))
    return res


def multi(host):
    if host.startswith("arena"):
        return [n for n, c in gameplay(host) if n.startswith("coop_bs_")]
    return [n for n, c in gameplay(host) if "behind" in c or c in ("coop_d_near", "coop_dv_near", "coop_bd_near", "coop_dg_near")]


def venues():
    out = []
    for cls in ("small_club", "big_club", "arena"):
        for v in sorted(os.listdir(os.path.join(B6, cls))):
            if re.fullmatch(rf"{cls}_\d+_rb[12]", v) and v not in DONE:
                out.append(v)
    return out


if __name__ == "__main__":
    vs = venues()
    hosts = sorted({host_of(v) for v in vs})
    for h in hosts:
        g = gameplay(h)
        open(os.path.join(HERE, f"list_{h}.txt"), "w").write("\n".join(n for n, _ in g) + "\n")
        open(os.path.join(HERE, f"multi_{h}.txt"), "w").write("\n".join(multi(h)) + "\n")
        print(h, len(g), len(multi(h)), [v for v in vs if host_of(v) == h])
    with open(os.path.join(HERE, "venues.tsv"), "w") as f:
        for v in vs:
            f.write(f"{v}\t{host_of(v)}\n")
    print(len(vs), "venues,", len(hosts), "hosts")

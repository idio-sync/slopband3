"""Sounds, shell music and videos in each game's ARK listing (arklist.py output).

usage: survey_media.py <dir with rb1_ark.txt, rb2_ark.txt, rb3_ark.txt>
Prints per category the names in each game, and which are new in RB1/RB2 (not in RB3 by path).
"""
import os
import re
import sys

CATS = [
    ("shell music", re.compile(r"^sfx/streams/shellmusic_.*\.mogg$|^.*/shell_?music.*\.mogg$")),
    ("other streams", re.compile(r"^sfx/streams/(?!shellmusic_).*\.mogg$")),
    ("videos", re.compile(r"\.(xbv|bik)$")),
    ("sfx banks", re.compile(r"^sfx/(?!streams/).*\.milo_xbox$")),
    ("crowd audio", re.compile(r"crowd.*\.(mogg|milo_xbox)$")),
]


def entries(path):
    out = []
    for line in open(path, encoding="utf-8", errors="replace"):
        if line.startswith("#") or not line.strip():
            continue
        parts = line.split()
        out.append((parts[-1], int(parts[1]) if len(parts) >= 4 and parts[1].isdigit() else 0))
    return out


def main():
    root = sys.argv[1]
    games = {g: entries(os.path.join(root, f"{g}_ark.txt")) for g in ("rb1", "rb2", "rb3")}
    paths = {g: {p for p, _ in e} for g, e in games.items()}
    for cat, rx in CATS:
        print(f"\n### {cat}")
        for g in ("rb1", "rb2", "rb3"):
            hits = [(p, n) for p, n in games[g] if rx.search(p)]
            total = sum(n for _, n in hits)
            print(f"{g}: {len(hits)} files, {total / 1e6:.1f} MB")
            for p, n in sorted(hits):
                tag = "" if g == "rb3" else ("  [same path in RB3]" if p in paths["rb3"] else "")
                print(f"    {p}  {n / 1e6:.2f} MB{tag}")


if __name__ == "__main__":
    main()

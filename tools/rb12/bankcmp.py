"""Compare sound banks' objects across games: which names RB3's bank has that the old one lacks.

usage: bankcmp.py <extract root> <bank name, e.g. common_bank> [--list]
Prints per game the object count by class, then for each old game the Sfx/cue names
RB3's bank has and it doesn't (RB3's code and scripts ask for those by name).
"""
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
import miloinfo  # noqa: E402


def objects(path):
    if not os.path.exists(path):
        return None
    d = miloinfo.decompress(open(path, "rb").read())[1]
    out = []
    for p, _, ents, _ in dropobjs.headers(d):
        out.extend((t, nm) for t, nm, _, _ in ents)
    return out


def main():
    root, bank = sys.argv[1], sys.argv[2]
    games = {}
    for g in ("rb1", "rb2", "rb3"):
        games[g] = objects(os.path.join(root, f"x_{g}", "sfx", "gen", f"{bank}.milo_xbox"))
        if games[g] is None:
            print(f"{g}: none")
            continue
        c = collections.Counter(t for t, _ in games[g])
        print(f"{g}: {len(games[g])} objects  " + ", ".join(f"{t}:{n}" for t, n in c.most_common()))
    rb3 = games["rb3"] or []
    sounds = {nm for t, nm in rb3 if t in ("Sfx", "BankSfx", "RandomGroupSeq", "SerialGroupSeq",
                                           "ParallelGroupSeq", "RandomIntervalGroupSeq", "SfxMap")}
    for g in ("rb1", "rb2"):
        if games[g] is None:
            continue
        names = {nm for _, nm in games[g]}
        missing = sorted(sounds - names)
        extra = sorted({nm for t, nm in games[g] if t != "SynthSample"} - {nm for _, nm in rb3})
        print(f"\n{g}: RB3 sound objects it lacks ({len(missing)}): " + " ".join(missing))
        print(f"{g}: its own, not in RB3 ({len(extra)}): " + " ".join(extra))
    if "--list" in sys.argv:
        for g, objs in games.items():
            if objs:
                print(f"\n== {g}")
                for t, nm in objs:
                    print(f"  {t:22s} {nm}")


if __name__ == "__main__":
    main()

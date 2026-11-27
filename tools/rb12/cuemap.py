"""Which samples each sound cue plays, per game, by the names its objects refer to.

usage: cuemap.py <bank .milo_xbox> [--json OUT]
Sfx objects name their SynthSamples (*.wav); group sequences (RandomGroupSeq etc.) name
child cues (*.cue). Resolves every cue to its samples (through groups) and prints
cue: class -> samples.
"""
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import samplecmp  # noqa: E402

NAME = re.compile(rb"[A-Za-z0-9_\-]+\.(?:wav|cue)")


def refs(blob):
    return [m.group().decode() for m in NAME.finditer(blob)]


def resolve(objs):
    direct = {nm: [r for r in refs(blob) if r != nm] for nm, (t, blob) in objs.items()
              if t != "SynthSample"}
    out = {}

    def samples(nm, seen):
        if nm in seen:
            return []
        seen.add(nm)
        got = []
        for r in direct.get(nm, []):
            if r.endswith(".wav"):
                got.append(r)
            elif r in direct:
                got.extend(samples(r, seen))
        return got

    for nm, (t, _) in objs.items():
        if t != "SynthSample":
            out[nm] = (t, sorted(set(samples(nm, set()))))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bank")
    ap.add_argument("--json")
    a = ap.parse_args()
    m = resolve(samplecmp.objects(a.bank))
    for nm, (t, s) in sorted(m.items()):
        print(f"{nm:34s} {t:18s} {' '.join(s)}")
    if a.json:
        json.dump({k: {"class": t, "samples": s} for k, (t, s) in m.items()}, open(a.json, "w"), indent=1)


if __name__ == "__main__":
    main()

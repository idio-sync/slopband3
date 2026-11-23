"""Search every .dtb in RB3's archive, with Deluxe's patch archive over it, as text.

usage: dtb_grep.py <regex> [--context N] [--dump DIR]
Prints file: matching lines (with N lines around them). --dump also writes every
decoded .dtb under DIR (patch versions win) for later greps.
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import read_game_config as rgc  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("regex")
    ap.add_argument("--context", type=int, default=0)
    ap.add_argument("--dump")
    a = ap.parse_args()
    rx = re.compile(a.regex, re.I)
    main_ark = rgc.Ark()
    patch = rgc.Ark(header="patch_xbox.hdr")
    names = sorted(set(n for n in main_ark.files if n.endswith(".dtb")) |
                   set(n for n in patch.files if n.endswith(".dtb")))
    for n in names:
        ark, src = (patch, "dx") if n in patch.files else (main_ark, "rb3")
        try:
            text = rgc.DtbPrinter(rgc.decrypt(ark.read(n))).print()
        except Exception as e:  # noqa: BLE001
            print(f"# {n}: {e}", file=sys.stderr)
            continue
        if a.dump:
            out = os.path.join(a.dump, n.lstrip("./").replace("../", ""))
            os.makedirs(os.path.dirname(out), exist_ok=True)
            open(out[:-4] + ".dta", "w", encoding="utf-8").write(text)
        lines = text.splitlines()
        for i, line in enumerate(lines):
            if rx.search(line):
                lo, hi = max(0, i - a.context), min(len(lines), i + a.context + 1)
                print(f"[{src}] {n}:{i + 1}: " + "\n    ".join(lines[lo:hi]))


if __name__ == "__main__":
    main()

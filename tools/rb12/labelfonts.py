"""The fonts RB1/RB2 band-name labels use, where Rock Band 3 looks for them.

usage: labelfonts.py <extract root> <game dir> <rb2 ui_objects.dta> [type ...]
A BandLabel names its font by type ("stoclet", "venue_font"); RB2's ui_objects.dta maps each
UILabel type to ui/resource/<file>.milo. RB3 upgrades such a label by loading
ui/resource/fonts/<type>.milo instead (UIComponent::PostLoad: resource name = old type), which
RB3 hasn't got, so the label's text object stays null and UILabel::PostLoad crashes. Each type
RB3 lacks gets RB2's font file at that path (new files only; RB3's own fonts, "default" among
them, are left as they are). Types default to every one the old venue files' labels use.
Needs x_rbN/ui/resource/gen (godark.py <RB2 GoD> x_rb2 "ui/resource/gen/*").
"""
import glob
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dropobjs  # noqa: E402
import fontconv  # noqa: E402
import miloinfo  # noqa: E402
from labelpass import PARENTS  # noqa: E402

def TEMPLATE(root):
    """RB3's gangly font (godark/read_game_config: ui/resource/fonts/gen/gangly.milo_xbox)."""
    return os.path.join(root, "x_rb3", "ui", "resource", "fonts", "gen", "gangly.milo_xbox")


LISTINGS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "listings")


def label_types(dta_text):
    """type -> resource file stem, from RB2 ui_objects.dta's UILabel block."""
    start = dta_text.index("(UILabel (allowed_dirs))")
    end = dta_text.index("(UIButton (allowed_dirs))", start)
    out = {}
    for m in re.finditer(r'\((\w+)(?: \w+)?\s+\(resource_file "resource/([^"]+)\.milo"\)', dta_text[start:end]):
        out.setdefault(m.group(1), m.group(2))
    return out


def rb3_fonts():
    have = set()
    for lst in ("rb3_ark.txt", "dx_ark.txt"):
        path = os.path.join(LISTINGS, lst)
        if os.path.exists(path):
            for line in open(path, encoding="utf-8", errors="replace"):
                m = re.search(r"ui/resource/fonts/gen/([^/\s]+)\.milo_xbox", line)
                if m:
                    have.add(m.group(1).lower())
    return have


def used_types(root):
    """Font types of the BandLabels in the old venue files (sets and shared props)."""
    types = set()
    for g in ("rb1", "rb2"):
        for f in glob.glob(os.path.join(root, f"x_{g}", "world", "**", "*.milo_xbox"), recursive=True):
            if os.path.basename(f)[:-len(".milo_xbox")] in PARENTS:
                continue      # the old parent scenes are never loaded
            d = miloinfo.decompress(open(f, "rb").read())[1]
            if b"BandLabel" not in d:
                continue
            for _, _, ents, end in dropobjs.headers(d):
                segs = dropobjs.walk_segments(d, end, ents)
                if not segs:
                    continue
                for (t, _, _, _), (s, _) in zip(ents, segs):
                    if t != "BandLabel":
                        continue
                    r = miloinfo.R(d)
                    r.p = s
                    if r.u32() != 15:      # BandLabel rev 15: UILabel, UIComponent, Object revs, type
                        continue
                    r.u32(); r.u32(); r.u32()
                    typ = r.s()
                    if re.fullmatch(r"\w+", typ):
                        types.add(typ)
    return types


def install(root, game, dta_text, types=None):
    """Copy the fonts -> {type: source file} installed."""
    table = label_types(dta_text)
    have = rb3_fonts()
    types = types if types is not None else used_types(root)
    out_dir = os.path.join(game, "ui", "resource", "fonts", "gen")
    done = {}
    for t in sorted(types):
        if t.lower() in have:
            continue
        src = None
        for g in ("rb2", "rb1"):
            # a type RB2's UILabel table lacks (RB1's chalet1980) is its own file name
            cand = os.path.join(root, f"x_{g}", "ui", "resource", "gen", table.get(t, t) + ".milo_xbox")
            if os.path.exists(cand):
                src = cand
                break
        if src is None:
            print(f"# {t}: no {table.get(t, t)}.milo_xbox extracted")
            continue
        os.makedirs(out_dir, exist_ok=True)
        # RB2's file is a PanelDir; RB3's label wants a UILabelDir that names its text object
        fontconv.convert(TEMPLATE(root), src, os.path.join(out_dir, t + ".milo_xbox"))
        done[t] = os.path.relpath(src, root)
    return done


def main():
    root, game, dta = sys.argv[1:4]
    for g in ("rb1", "rb2"):
        dropobjs.learn_revs(glob.glob(os.path.join(root, f"x_{g}", "world", "**", "*.milo_xbox"), recursive=True))
    types = set(sys.argv[4:]) or None
    for t, src in install(root, game, open(dta, encoding="utf-8").read(), types).items():
        print(t, "<-", src)


if __name__ == "__main__":
    main()

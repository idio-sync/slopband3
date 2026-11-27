import os as _os
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_REPO = _os.path.abspath(_os.path.join(_HERE, '..', '..', '..'))
_PROBE = _os.environ.get('RB12_PROBE', _os.path.join(_REPO, 'out', 'rb12_probe'))
_EXTRACT = _os.environ.get('RB12_EXTRACT', '')  # extract root with x_rb1, x_rb2, x_rb3
import sys
sys.path.insert(0, _os.path.join(_REPO, 'tools'))
import read_game_config as rgc
for f in sys.argv[1:]:
    raw = open(f, "rb").read()
    try:
        text = rgc.DtbPrinter(rgc.decrypt(raw)).print()
    except Exception as e:
        text = rgc.DtbPrinter(raw).print()
    out = f[:-4] + ".dta"
    open(out, "w", encoding="utf-8").write(text)
    print(out, len(text))

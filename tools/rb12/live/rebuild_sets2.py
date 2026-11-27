import os as _os
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_REPO = _os.path.abspath(_os.path.join(_HERE, '..', '..', '..'))
_PROBE = _os.environ.get('RB12_PROBE', _os.path.join(_REPO, 'out', 'rb12_probe'))
_EXTRACT = _os.environ.get('RB12_EXTRACT', '')  # extract root with x_rb1, x_rb2, x_rb3
import glob, os, shutil, sys
sys.path.insert(0, _os.path.join(_HERE, '..'))
import dropobjs, graft, lightmats, miloinfo
from labelpass import DROP
X = _EXTRACT
V = _os.path.join(_PROBE, 'user_data/game/world/venue')
for g in ('rb1', 'rb2'):
    dropobjs.learn_revs(glob.glob(f'{X}/x_{g}/world/**/*.milo_xbox', recursive=True))
drop = set(DROP) - ({'BandLabel'} if '--keep-labels' in sys.argv else set())
for v in [a for a in sys.argv[1:] if not a.startswith('--')]:
    name, g = v.rsplit('_', 1)
    cls = next(c for c in ('small_club', 'big_club', 'arena', 'theater') if name.startswith(c))
    src = f'{X}/x_{g}/world/{cls}/{name}/gen/{name}.milo_xbox'
    dst = os.path.join(V, g, cls, name, 'gen', name + '.milo_xbox')
    shutil.copy(src, dst)
    removed, skipped = dropobjs.drop_classes(dst, drop)
    graft.drop_parent(dst, cls)
    print(v, 'dropped', len(removed), skipped, lightmats.fix_file(f'{X}/x_{g}/world', dst, cls))

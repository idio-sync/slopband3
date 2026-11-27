import os as _os
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_REPO = _os.path.abspath(_os.path.join(_HERE, '..', '..', '..'))
_PROBE = _os.environ.get('RB12_PROBE', _os.path.join(_REPO, 'out', 'rb12_probe'))
_EXTRACT = _os.environ.get('RB12_EXTRACT', '')  # extract root with x_rb1, x_rb2, x_rb3
import glob,sys,os,shutil
sys.path.insert(0,_os.path.join(_HERE, '..'))
import dropobjs, shotsfile, crowd, graft
X=_EXTRACT
dropobjs.learn_revs(glob.glob(X+'/x_rb2/world/**/*.milo_xbox',recursive=True))
G=_os.path.join(_PROBE, 'user_data/game'); V=G+'/world/venue'
B=_os.path.join(_PROBE, 'venue_build4/game/world/venue')
flow='--flow' in sys.argv
for venue in [a for a in sys.argv[1:] if not a.startswith('--')]:
    name,g=venue.rsplit('_',1)
    cls=next(c for c in ('small_club','big_club','arena','theater') if name.startswith(c))
    sp=f'{V}/{g}/{cls}/{name}/gen/{name}.milo_xbox'
    shutil.copy(f'{B}/{g}/{cls}/{name}/gen/{name}.milo_xbox', sp)
    c1=shotsfile.convert_in_place(sp)
    keep=[]
    for n,b in shotsfile.parent_shots(X+'/x_rb2/world',cls):
        nb,cat=shotsfile.convert(b, ())
        if cat and (flow or cat.startswith(('coop_','directed_'))): keep.append((n,b))
    c2=shotsfile.add_parent_shots(X+'/x_rb2/world', sp, cls, shots=keep)
    hide={c for c in set(c1)|set(c2) if flow or c.startswith(('coop_','directed_'))}
    print(venue, 'set', sum(c1.values()), 'added', sum(c2.values()), 'hidden cats', len(hide))
    host_name = name if os.path.exists(f'{X}/x_rb3/world/venue/{cls}/{name}/gen/{name}.milo_xbox') else f'{cls}_01'
    host=f'{X}/x_rb3/world/venue/{cls}/{host_name}/gen/{host_name}.milo_xbox'
    subs=[f'{g}/{cls}/{name}/gen/{name}.milo_xbox',f'{g}/{cls}/gen/{cls}_geom.milo_xbox',f'{g}/{cls}/gen/{cls}_bank.milo_xbox']
    graft.graft_host(host,G,venue,subs,rename=crowd.bank_names(f'{V}/{g}/{cls}/gen/{cls}_bank.milo_xbox'),hide_categories=hide)

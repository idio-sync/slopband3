"""Build small_club_14_rb2 with a subset of RB2's parent shots: argv[1] = python expr on (n, cat)."""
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
sp=V+'/rb2/small_club/small_club_14/gen/small_club_14.milo_xbox'
shutil.copy(B+'/rb2/small_club/small_club_14/gen/small_club_14.milo_xbox', sp)
c1=shotsfile.convert_in_place(sp)
pred=eval('lambda n, cat: '+sys.argv[1])
keep=[]
for n,b in shotsfile.parent_shots(X+'/x_rb2/world','small_club'):
    nb,cat=shotsfile.convert(b,())
    if cat and cat.startswith(('coop_','directed_')) and pred(n,cat): keep.append((n,b))
c2=shotsfile.add_parent_shots(X+'/x_rb2/world', sp, 'small_club', shots=keep)
hide={c for c in set(c1)|set(c2) if c.startswith(('coop_','directed_'))}
print('kept', len(keep), 'added', sum(c2.values()))
open(_os.path.join(_PROBE, 'tour/polish3/bisect_kept.txt'),'w').write('\n'.join(n for n,_ in keep))
host=f'{X}/x_rb3/world/venue/small_club/small_club_14/gen/small_club_14.milo_xbox'
subs=['rb2/small_club/small_club_14/gen/small_club_14.milo_xbox','rb2/small_club/gen/small_club_geom.milo_xbox','rb2/small_club/gen/small_club_bank.milo_xbox']
graft.graft_host(host,G,'small_club_14_rb2',subs,rename=crowd.bank_names(V+'/rb2/small_club/gen/small_club_bank.milo_xbox'),hide_categories=hide)

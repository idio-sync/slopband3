from build_roster import *
for c in CAST:
    n,p,w=read_rig(resources("Rig",[c.path])[c.path])
    if c.id in ('ozzy','doviculus','ophelia_robed','drowned_ophelia', 'lionwhyte'):
        print(c.id,[(x,n[p[i]],np.round(w[i,3,:3],2).tolist()) for i,x in enumerate(n) if re.search('Robe|Sash|DressLeg|Skirt|Cowl|Fringe',x,re.I)])

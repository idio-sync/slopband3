from build_roster import *
for c in CAST:
    names, _, _ = read_rig(resources("Rig", [c.path])[c.path])
    raw,size = get_mesh(c.path); parts, mats = read_mesh(raw,size,len(names))
    print(c.id)
    for i,p in enumerate(parts):
        w = np.bincount(p.joints.ravel(), p.weights.ravel(), minlength=len(names))
        if c.id in {'kage','mangus','doviculus','drowned_ophelia'} or any(re.search('Hair|Robe|Sash|Dress|Skirt|Fringe',n,re.I) and w[j]>4 for j,n in enumerate(names)):
            print(i, mats[p.material].split('/')[-1], ' '.join(f'{names[j]}:{w[j]:.0f}' for j in w.argsort()[-10:][::-1] if w[j]>3))
    for m, f in zip(mats, Materials(mats,parts).defs):
        if f.get('Layer1SecondUV')=='1' and ref(f,'Layer1Texture'):
            print('UV2',m,[(p.uv_detail.min(0),p.uv_detail.max(0),np.unique(p.uv_detail,axis=0).shape) for p in parts if mats[p.material]==m])

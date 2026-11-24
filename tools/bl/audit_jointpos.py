from build_roster import *
for c in (c for c in CAST if c.id in {'mangus','kage','doviculus','drowned_ophelia'}):
 n,p,w=read_rig(resources('Rig',[c.path])[c.path])
 raw,size=get_mesh(c.path); parts,mats=read_mesh(raw,size,len(n))
 print(c.id, [(i,x,n[p[i]],np.round(w[i,3,:3]*c.scale,2).tolist()) for i,x in enumerate(n) if re.search('Spine|Clav|Shoulder|Sleeve|Elbow|Skirt',x)])
 for i in ({7,10,18} if c.id=='mangus' else {15,20}):
    if i < len(parts):
       po=parts[i].positions*c.scale
       print(i,mats[parts[i].material].split('/')[-1],po.min(0),po.max(0))

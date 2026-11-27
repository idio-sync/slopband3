from build_roster import *
for c in CAST:
 if c.id not in ('ophelia_robed','ozzy','doviculus','drowned_ophelia'): continue
 n, _, _=read_rig(resources('Rig',[c.path])[c.path]); raw,size=get_mesh(c.path); parts,mats=read_mesh(raw,size,len(n))
 print(c.id)
 for i,p in enumerate(parts):
  short=mats[p.material].split('/')[-1]
  if short in ('robebody','robefringe','robehood','d06_druid_robe','d01_avatar_cloth','dressink'):
   weight=np.bincount(p.joints.ravel(),p.weights.ravel(), minlength=len(n))
   print(i,short, [(n[j], round(weight[j],1)) for j in np.argsort(weight)[::-1][:22] if weight[j]>1])

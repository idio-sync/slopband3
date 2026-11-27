from build_roster import *
c=next(c for c in CAST if c.id=="ozzy")
n,_,_=read_rig(resources("Rig",[c.path])[c.path]); raw,size=get_mesh(c.path); ps,ms=read_mesh(raw,size,len(n))
for i,p in enumerate(ps):
 w=np.bincount(p.joints.ravel(),p.weights.ravel(),minlength=len(n))
 print(i,ms[p.material].split("/")[-1],len(p.positions),[(n[j],round(w[j],1)) for j in np.argsort(w)[-7:][::-1] if w[j]])

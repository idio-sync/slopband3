from build_roster import *
c=next(c for c in CAST if c.id=='drowned_ophelia')
n,p,w=read_rig(resources('Rig',[c.path])[c.path]); raw,size=get_mesh(c.path); parts,mats=read_mesh(raw,size,len(n))
f=resources('Material', mats)
for m in mats:
 if m.split('/')[-1] in ('opheliawingink','wingbones','opheliaInk','opheliaink','dressink','tentacleink','skin'):
    print(m)
    print(f[m].decode('ascii','ignore')[:6000])

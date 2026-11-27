from build_roster import *
c=next(c for c in CAST if c.id=="ozzy")
n,p,w=read_rig(resources("Rig",[c.path])[c.path])
for j,x in enumerate(n):
 if "Tassle" in x and x.endswith("1"):
  print(x,n[p[j]],w[j,3,:3].round(3))

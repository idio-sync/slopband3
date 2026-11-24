from build_roster import *
for c in CAST:
    names, _, _=read_rig(resources('Rig',[c.path])[c.path]); raw,size=get_mesh(c.path); parts,mats=read_mesh(raw,size,len(names))
    fields=resources('Material',mats)
    print(c.id)
    for p in mats:
        f=source_fields(fields[p])
        if any(x in p.lower().split('/')[-1] for x in ('eye','iris','jacket','wingink')) or f.get('Normal1Tiling','1') not in ('1','0') and ref(f,'Normal1Texture') and float(f.get('Normal1Scale','1'))>0:
            print(p.split('/')[-1],f.get('ShaderName'),f.get('BlendMode'),f.get('DiffuseColor'),ref(f,'DiffuseTexture').split('/')[-1],f.get('Normal1Tiling'),ref(f,'Normal1Texture').split('/')[-1],f.get('Normal1SecondUV'))

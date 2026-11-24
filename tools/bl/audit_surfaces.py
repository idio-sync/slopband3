from build_roster import *
for c in CAST:
    names, _, _ = read_rig(resources("Rig", [c.path])[c.path])
    raw,size = get_mesh(c.path)
    parts, mats = read_mesh(raw,size,len(names))
    print(c.id, [(i,n) for i,n in enumerate(mats) if 'tattoo' in n or 'shirt' in n])
    for mat, m in zip(mats, Materials(mats, parts).defs):
        for k in ('Layer1','Layer2'):
            if ref(m,k+'Texture') and float(m.get(k+'Strength','1')):
                print(k, mat.split('/')[-1], [f'{a}={b}' for a,b in m.items() if a.startswith(k)])

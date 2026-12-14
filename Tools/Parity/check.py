"""Require byte-identical editable terrain and adaptive mesher inputs before timing."""
import csv
import hashlib
from pathlib import Path
import sys

def rows(p):
    with p.open(encoding="utf-8-sig") as f:
        return list(csv.reader(f))

def validate(base):
    ue=base/'auditUE'
    tiles=rows(ue/'tiles.csv')
    actions=rows(ue/'actions.csv')
    if [int(r[1]) for r in actions]!=[0,4,7,10,5,7,7,2,2,3,4,7,8,7]:
        raise ValueError('Unexpected action order')
    required=set()
    for row in tiles:
        i,x,z,mask,sdf=map(int,row[:5])
        for n in range(16):
            for kind,bits in [('field',sdf),('terrain',mask)]:
                if bits & (1<<n):
                    name=f'{kind}_{i}_{4*x+n%4}_{4*z+n//4}.bin'
                    if name in required: raise ValueError('Duplicate chunk '+name)
                    required.add(name)
    if sum(n.startswith('terrain_') for n in required)!=188 or sum(n.startswith('field_') for n in required)!=56:
        raise ValueError('Unexpected terrain or adaptive chunk count')
    if len(tiles)!=31 or sum(int(r[5]) for r in tiles if r[0]=='0')!=196 or any(int(r[5]) for r in tiles if r[0]!='0'):
        raise ValueError('Unexpected resident footprint')
    engines=[ue,base/'auditVulkan',base/'auditNative']
    for p in engines:
        if rows(p/'actions.csv')!=actions: raise ValueError(f'Action mismatch in {p}')
        if [r[:5] for r in rows(p/'tiles.csv')]!=[r[:5] for r in tiles]:
            raise ValueError(f'Different tile masks in {p}')
        found={q.name for q in p.glob('*.bin') if q.name.startswith(('field_','terrain_'))}
        if required!=found: raise ValueError(f'Chunk set mismatch in {p} {sorted(required^found)[:5]}')
    failures=[]
    with (base/'inputs.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['input','edit','cx','cz','bytes','ue_sha256','vulkan_sha256','native_sha256'])
        for name in sorted(required):
            data=[(p/name).read_bytes() for p in engines]
            if not data[0] or any(s!=data[0] for s in data):
                for p,b in zip(engines[1:],data[1:]):
                    if b!=data[0]:
                        pos=next((j for j,(a,c) in enumerate(zip(data[0],b)) if a!=c),min(len(data[0]),len(b)))
                        failures.append((p.name,name,pos))
            w.writerow([*Path(name).stem.split('_'),len(data[0]),*[hashlib.sha256(b).hexdigest() for b in data]])
    if failures: raise ValueError(f'{len(failures)} input mismatches, first offsets {failures[:12]}')
    for k in ('terrain','field'):
        print(k,sum(n.startswith(k) for n in required),'identical records')

if __name__=='__main__': validate(Path(sys.argv[1]))

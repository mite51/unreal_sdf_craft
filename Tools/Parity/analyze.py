"""Validate the time series against the capture, then export raw rows and means."""
import csv
import json
import math
from pathlib import Path
from statistics import mean
import shutil
import sys

groups={'initial':[0], 'fresh':[1,4,7,8,9,10], 'brush':[1,4,10], 'voxel':[7,8,9],
        'history':[2,3,5,6,11,12,13], 'all':range(1,14)}

def require(condition, msg):
    if not condition: raise ValueError(msg)

def read(p):
    with p.open(encoding='utf-8-sig') as f:
        return [{k:float(v) for k,v in row.items()} for row in csv.DictReader(f)]

def write(p,rows):
    keys=list(dict.fromkeys(k for row in rows for k in row))
    with p.open('w',newline='') as f:
        out=csv.DictWriter(f,keys)
        out.writeheader()
        for row in rows:
            out.writerow({k:round(v,5) if isinstance(v,float) else v for k,v in row.items()})

def timings(path,tiles,actions,frames,run):
    if not path.is_dir():
        data=read(path.with_suffix('.csv'))
        require([x['edit'] for x in data]==list(range(14)) and
                [x['action'] for x in data]==actions and
                [x['generated'] for x in data]==[196]+13*[0],run+' invalid workload')
        return data
    require(json.loads((path/'edit.json').read_text())['pass'],run+' failed replay')
    data=read(path/'edits.csv')[:13]
    present=read(path/'presentation.csv')[:13]
    transfer=read(path/'transfer.csv')[:31]
    require([r['action'] for r in data]==actions[1:] and
            [r['step'] for r in present]==[1,*range(3,15)],run+' wrong sequence')
    for i in range(14):
        batch=tiles[i]
        parts=transfer[:len(batch)]
        transfer=transfer[len(batch):]
        keys=sorted((r['tile_x'],r['tile_z'],r['mask'],r['mask']-r['generated_mask']) for r in parts)
        require(keys==sorted(batch),f'{run} edit {i} mismatched mask')
        for r in parts:
            require(r['status']==r['host_mesh_bytes']==r['validation_bytes']==0 and
                    r['adaptive_workers']==min(2,int(r['mask']-r['generated_mask']).bit_count()),
                    f'{run} edit {i} fallback')
        if i==0: continue
        edit,p=data[i-1],present[i-1]
        require(edit['tiles']==len(batch) and edit['chunks']==sum(m.bit_count() for x,z,m,a in batch)
                and p['collision_ms']==edit['total_ms'] and p['fence_ms']>=p['collision_ms'],
                f'{run} edit {i} timing mismatch')
        edit['edit']=i
        edit['transfer_ms']=sum(r['transfer_ms'] for r in parts)
        edit['conversion_ex_transfer_ms']=edit['convert_ms']-edit['transfer_ms']
        edit['outside_adaptive_ms']=edit['total_ms']-edit['adaptive_ms']
        # The leading tile can convert while its neighbour is meshing.
        edit['other_ms']=(edit['total_ms']-edit['mesh_ms']-edit['convert_ms']-edit['swap_ms']
                          +edit.get('overlap_ms',0))
        edit['fence_ms']=p['fence_ms']
        edit['after_collision_ms']=p['fence_ms']-p['collision_ms']
    frames.extend(r for r in read(path/'play.csv') if 1<=r['step']<=14)
    return data

def summarize(source,dest):
    dest.mkdir(parents=True,exist_ok=True)
    for name in ['order.txt','binaries.txt']: shutil.copy2(source/name,dest)
    runs=(source/'order.txt').read_text(encoding='utf-8-sig').splitlines()
    groups_by_mode={}
    for run in runs:
        mode='Cap60' if run.startswith('Cap60') else run.rstrip('0123456789')
        groups_by_mode.setdefault(mode,[]).append(run)
    order=(['Unpaced','Cap60'] if source.name=='control' else
           ['Vulkan','SerialFull','Serial','Pair','Unpaced','Shipping'])
    count=len(runs)//len(order)
    expected=[mode+str(i) for i in range(1,count+1)
              for mode in (order if i%2 else order[::-1])]
    require(count>=2 and runs==expected, 'Incomplete or reordered block')
    with (dest.parent/'tiles.csv').open() as f:
        tiles=[[] for _ in range(14)]
        for row in csv.reader(f):
            i,x,z,m,a=map(int,row[:5])
            tiles[i].append((x,z,m,a))
    with (dest.parent/'actions.csv').open() as f:
        actions=[int(row[1]) for row in csv.reader(f)]
    summary,raw,frame_summary,runs_summary=[],[],[],[]
    for mode,block in groups_by_mode.items():
        frames=[]
        by_run={}
        for run in block:
            path=source/run
            by_run[run]=timings(path,tiles,actions,frames,run)
            if path.is_dir(): shutil.copytree(path,dest/run,dirs_exist_ok=True)
            else: shutil.copy2(path.with_suffix('.csv'),dest)
            raw.extend(dict(mode=mode,run=run,**r) for r in by_run[run])
        for group,steps in groups.items():
            rows=[r for data in by_run.values() for r in data if r['edit'] in steps]
            if not rows: continue
            require(len(rows)==len(block)*len(steps),mode+' missing edit')
            keys=[k for k in rows[0] if k.endswith('_ms')]
            summary.append(dict(mode=mode,group=group,n=len(rows),
                                **{k:mean(r[k] for r in rows) for k in keys}))
            for run,data in by_run.items():
                runs_summary.append(dict(mode=mode,run=run,group=group,
                    **{k:mean(r[k] for r in data if r['edit'] in steps) for k in keys}))
        if frames:
            for k in ['frame_ms','gpu_ms']:
                values=sorted(r[k] for r in frames)
                def pct(q): return values[math.ceil(q*len(values))-1]
                frame_summary.append(dict(mode=mode,metric=k,n=len(values),median=pct(.5),p95=pct(.95),
                                          p99=pct(.99),worst=max(values),over10=sum(v>10 for v in values)))
    write(dest/'steps.csv',raw)
    write(dest/'summary.csv',summary)
    write(dest/'runs.csv',runs_summary)
    write(dest/'frames.csv',frame_summary)

if __name__=='__main__':
    base=Path(sys.argv[1])
    out=Path(sys.argv[2])
    out.mkdir(exist_ok=True,parents=True)
    from check import validate
    validate(base)
    for name in ['actions.csv','tiles.csv','step0.sdf','step1.sdf']:
        shutil.copy2(base/'auditUE'/name,out)
    shutil.copy2(base/'inputs.csv',out)
    for folder in ['timing','control']:
        if (base/folder).exists(): summarize(base/folder,out/folder)
    if (base/'poll/poll.csv').exists(): shutil.copy2(base/'poll/poll.csv',out)
    if (base/'profile/kernels.csv').exists(): shutil.copy2(base/'profile/kernels.csv',out)

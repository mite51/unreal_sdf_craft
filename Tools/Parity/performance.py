"""Validate the paired runs, retain raw evidence, and generate the offline report."""
import argparse
import csv
import json
import math
from pathlib import Path
import re
import shutil
import struct
import zipfile
from collections import defaultdict

def read(d,name):
    return json.loads((d/(name+'.json')).read_text(encoding='utf-8-sig'))

def rows(d,name):
    with (d/(name+'.csv')).open(encoding='utf-8-sig',newline='') as f:
        return list(csv.DictReader(f))

def stats(values):
    a=sorted(map(float,values))
    assert a and all(map(math.isfinite,a))
    return [len(a)]+[round(a[int((len(a)-1)*p)],4) for p in (.50,.95,.99,1)]

def field(data,key):
    return stats(r[key] for r in data)

def samplelog(f):
    ops=defaultdict(list)
    for line in f.read_text().splitlines():
        if line.startswith('SAMPLE,'):
            _,backend,scene,op,i,value=line.split(',')
            assert int(i)==len(ops[op])
            ops[op].append(float(value))
    return {op:stats(values) for op,values in ops.items()}

def verify(audit):
    a,b=sorted(audit.glob('*-720-1'))
    for i in range(33):
        def tokens(d):
            s=(d/f'state{i}.sdf').read_text().split('LIGHTING')[0].strip()
            shapes,vox=s.split('VOXELS ')
            lines=vox.splitlines()
            return shapes.split()+[lines[0]]+sorted(lines[1:])
        for x,y in zip(tokens(a),tokens(b),strict=True):
            if x!=y:
                assert math.isclose(float(x),float(y),rel_tol=5.1e-6,abs_tol=1e-7) and ('.' in x or '.' in y),(i,x,y)
    print('Matched 33 saves')

def window(d):
    if d.name.startswith('Vulkan'):
        assert 'geometry_readback=0' in (d/'stdout.log').read_text()
        return samplelog(d/'stdout.log')
    raw=rows(d,'window')
    result={}
    for op in sorted({r['operation'] for r in raw}):
        group=[r for r in raw if r['operation']==op]
        if op=='full_remesh':
            assert all(r['parts']=='64' for r in group)
            if 'showcase' in d.name:
                assert min(float(r['kernel_ms']) for r in group)>0
        if op=='cross_64_border_edit':
            assert all(r['batches']=='2' for r in group)
        result[op]=field(group,'wall_ms')
        result[op+'_stages']={k:field(group,k) for k in raw[0] if k not in ('operation','index','wall_ms')}
        result[op+'_stages']['after_build_ms']=stats(float(r['wall_ms'])-float(r['build_ms']) for r in group)
    return result

def arrival(d):
    if d.name.startswith('Vulkan'):
        log=(d/'stdout.log').read_text()
        values={k:float(v) for k,v in re.findall(r'(\w+)=([\d.]+)',log)}
        assert values['chunks']==49 and values['vsync']==1
        trace=[float(s.split(',')[1]) for s in log.splitlines() if s.startswith('FRAME,')]
        a={k:values[k] for k in ('catalog_setup_ms','terrain_ms','first_ms','half_ms','all_ms','ready_ms','setup_ms')}
    else:
        a0=read(d,'arrival')
        s=read(d,'startup')
        assert a0['visible']==49 and a0['tiles']==21
        a={k+'_ms':a0[k+'Ms'] for k in ('terrain','first','half','all')}
        a['catalog_setup_ms']=s['catalogMs']
        a['setup_ms']=round(read(d,'process')['startup_file_ms']-s['pickupMs'],3)
        trace=[float(r['tick_ms']) for r in rows(d,'frames') if float(r['tick_ms'])]
    a['tick']=stats(trace)
    a['launch_terrain_ms']=round(a['setup_ms']+a['terrain_ms'],2)
    a['launch_all_ms']=round(a['setup_ms']+a['all_ms'],2)
    return a
def play(d,plan,loops,out):
    vk=d.name.startswith('Vulkan')
    cfg=read(d,'settings')
    h=int(d.name.split('-')[1])
    assert (cfg['height'],cfg['width'],cfg['screen'],cfg['vsync'],cfg['actions'])==(h,h*16//9,100,0,32*loops)
    enhanced=d.name.startswith('Enhanced')
    assert cfg['aa']==int(enhanced)
    if not vk:
        assert cfg['hardware']==cfg['lumen']==int(enhanced)
    with (d/'Workshop.png').open('rb') as image:
        assert image.read(8)==bytes.fromhex('89504e470d0a1a0a')
        image.seek(16)
        assert struct.unpack('>II',image.read(8))==(cfg['width'],h),d
    assert rows(d,'route')==plan,d
    data=rows(d,'play')
    assert sorted(set(int(r['step']) for r in data))==list(range(1,len(plan)+1))
    assert all(int(a['step'])<=int(b['step']) for a,b in zip(data,data[1:]))
    assert int(data[-1]['live_tiles'])==9
    settled={}
    phases=defaultdict(list)
    cycles=defaultdict(list)
    for r in data:
        pose=plan[int(r['step'])-1]
        settled[(pose['cycle'],pose['phase'])]=int(r['live_tiles'])
        phases[pose['phase']].append(r)
        cycles[pose['cycle']].append(r)
    assert len(settled)==10*loops
    for (cycle,phase),tiles in settled.items():
        assert tiles==(1 if phase=='spawn' else 9),(d,cycle,phase,tiles)
    edits=rows(d,'edits')
    marked=[r for r in plan if r['action']!='0']
    assert len(edits)==len(marked)==32*loops
    assert [e['action'] for e in edits]==[p['action'] for p in marked]
    editgroups=defaultdict(list)
    presented={r['step']:r for r in rows(d,'presentation')} if not vk else {}
    if not vk:
        assert len(presented)==len(edits)
    for e,p in zip(edits,marked):
        if vk:
            assert e['step']==p['step']
        else:
            mark=presented[p['step']]
            assert mark['collision_ms']==e['total_ms'] and float(mark['fence_ms'])>=float(e['total_ms'])
            e['fence_ms']=mark['fence_ms']
        editgroups[p['phase']].append(e)
    cpu=read(d,'process')
    rss=rows(d,'resources')
    vram=[int(r['dedicated_bytes']) for r in rss if r['dedicated_bytes']]
    assert vram and cpu['exit']==0
    peak=max(range(len(data)),key=lambda i:float(data[i]['frame_ms']))
    with (out/'hitches'/(d.name+'.csv')).open('w',newline='') as f:
        w=csv.DictWriter(f,['tick','phase','action',*data[0]])
        w.writeheader()
        for i in range(max(0,peak-8),min(len(data),peak+9)):
            r=data[i]
            p=plan[int(r['step'])-1]
            w.writerow(dict(r,tick=i+1,phase=p['phase'],action=p['action']))
    def summary(g):
        # Fixed command steps on X. Include every asynchronous hold in the
        # peak of its logical step, then combine adjacent steps for display.
        by_step=defaultdict(float)
        for r in g:
            step=int(r['step'])
            by_step[step]=max(by_step[step],float(r['frame_ms']))
        items=list(by_step.items())
        stride=math.ceil(len(items)/540)
        peaks=[max(items[i:i+stride],key=lambda v:v[1]) for i in range(0,len(items),stride)]
        return {'peaks':peaks,'frame':field(g,'frame_ms'),'ms':round(sum(float(r['frame_ms']) for r in g),2),
                'gpu':stats(r['gpu_ms'] for r in g if float(r['gpu_ms'])>0),
                'queue':field(g,'queue'),'tiles':field(g,'live_tiles')}
    result=summary(data)
    result.update(settings=cfg,phases={k:summary(g) for k,g in phases.items()},
        cycles={k:summary(g) for k,g in cycles.items()},hitch=plan[int(data[peak]['step'])-1],
        edits={k:{key:field(v,key) for key in v[0] if key.endswith('_ms')} for k,v in dict(editgroups,all=edits).items()},
        process_cpu_ms=cpu['cpu_ms'],process_wall_ms=cpu['wall_ms'],
        process_cores=round(cpu['cpu_ms']/cpu['wall_ms'],2),
        ram=round(max(int(r['ram_bytes']) for r in rss)/1048576),
        vram=round(max(vram)/1048576),gpu_samples=len(vram),
        over16=sum(float(r['frame_ms'])>1000/60 for r in data),
        over33=sum(float(r['frame_ms'])>1000/30 for r in data))
    if vk:
        result['copies']={k:int(data[-1][k]) for k in ('source_bytes','count_bytes')}
        result['cpu']={k:field(data,k) for k in ('stream_ms','wait_ms','record_ms','submit_ms','present_ms')}
    else:
        t=rows(d,'transfer')
        assert t and all(int(r['validation_bytes'])==0 and int(r['status'])==0 for r in t)
        result['resident_mib_by_return']=[int(group[-1]['working_mib']) for group in cycles.values()]
        result['copies']={k:sum(int(r[k]) for r in t) for k in ('bytes','source_bytes','host_mesh_bytes')}
        result['copies']['transfer_ms']=field(t,'transfer_ms')
        result['cpu']={k:field(data,k) for k in ('cook_submit_ms','swap_ms','water_ms')}
    return result
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for k in ('baseline','audit','window','before','arrival','schedule','profile','play','out'):
        p.add_argument('--'+k,type=Path,required=True)
    args=p.parse_args()
    out=args.out
    out.mkdir(exist_ok=True,parents=True)
    (out/'hitches').mkdir(exist_ok=True)
    def runs(folder):
        return sorted(d for d in folder.iterdir() if d.is_dir() and d.name.startswith(('Vulkan','Unreal','Raster','Enhanced','Ahead','Single')))
    def version(folder,file):
        return next(l.split()[0] for l in (folder/'binaries.txt').read_text().splitlines() if l.endswith('  '+file))
    env=read(args.play,'environment')
    verify(args.audit)
    baseline=read(args.baseline,'environment')
    assert baseline['checkout']==env['commit'] and not baseline['modified']
    assert baseline['binary_sha256']==version(args.window,'RuntimeTerrainBench.exe')
    assert '100% tests passed' in (args.baseline/'tests.log').read_text()
    for d in (args.audit,args.window,args.before,args.arrival,args.schedule,args.profile,args.play):
        e=read(d,'environment')
        assert (env['cpu'],env['gpu'],env['commit'])==(e['cpu'],e['gpu'],e['commit'])
        assert all(read(sub,'process')['exit']==0 for sub in runs(d))
        assert version(d,'SdfCuda.dll')==version(args.play,'SdfCuda.dll')
    assert version(args.audit,'SdfCraft-Win64-Shipping.exe')==version(args.play,'SdfCraft-Win64-Shipping.exe')
    assert version(args.audit,'Route.exe')==version(args.play,'Route.exe')
    assert version(args.before,'Arrival.exe')==version(args.arrival,'Arrival.exe')
    assert version(args.play,'SdfCraft-Win64-Shipping.exe')==version(args.arrival,'SdfCraft-Win64-Shipping.exe')
    assert len(runs(args.schedule))==8 and len(runs(args.profile))==4
    assert version(args.profile,'SdfCraft-Win64-Shipping.exe')==version(args.play,'SdfCraft-Win64-Shipping.exe')
    assert version(args.schedule,'SdfCraft-Win64-Shipping.exe')==version(args.play,'SdfCraft-Win64-Shipping.exe')
    assert len(runs(args.window))==12 and len(runs(args.play))==12
    assert len(runs(args.before))==len(runs(args.arrival))==8
    plan=rows(args.play/'Vulkan-1080-1','route')
    assert len(plan)==2814*env['loops']
    assert env['loops']>=2 and env['rounds']==2
    for d in (args.audit,args.play):
        for asset in ('WorkshopRoute.h','step0.sdf'):
            assert version(d,asset)==version(args.window,asset)
    for d in runs(args.audit):
        assert rows(d,'route')==plan[:2814]
    results={'environment':env,
        'source':{f.stem:samplelog(f) for f in args.baseline.glob('*-pass*.log')},
        'arrival':{d.name:arrival(d) for d in runs(args.arrival)},
        'profile':{d.name:arrival(d) for d in runs(args.profile)},
        'schedule':{d.name:arrival(d) for d in runs(args.schedule)},
        'before':{d.name:arrival(d) for d in runs(args.before)},
        'window':{d.name:window(d) for d in runs(args.window)},
        'play':{d.name:play(d,plan,env['loops'],out) for d in runs(args.play)}}
    assert len(results['source'])==12
    for r in [*results['window'].values(),*results['source'].values()]:
        assert [r[k][0] for k in ['initial_load','full_remesh','cross_64_border_edit','stream_64_blocks','steady_frame']]==[1,40,40,6,40]
    (out/'summary.json').write_text(json.dumps(results,indent=2),encoding='utf8')
    template=Path(__file__).with_name('performance.html').read_text(encoding='utf8')
    (out/'index.html').write_text(template.replace('/*DATA*/',json.dumps(results).replace('</','<\\/')),encoding='utf8')
    for d in runs(args.play):
        if d.name.endswith('-1'):
            shutil.copy2(d/'Workshop.png',out/(d.name[:-2]+'.png'))
    with zipfile.ZipFile(out/'raw.zip','w',zipfile.ZIP_DEFLATED) as z:
        for key,d in vars(args).items():
            if key=='out':
                continue
            for f in sorted(d.rglob('*')):
                if f.is_file() and f.relative_to(d).parts[0] not in ('temp','Local') and f.suffix.lower() in (
                        '.sdf','.log','.png','.json','.txt','.csv'):
                    z.write(f,key+'/'+f.relative_to(d).as_posix())
    print('Verified paired samples, workload and telemetry:',out)

if __name__=='__main__':
    main()

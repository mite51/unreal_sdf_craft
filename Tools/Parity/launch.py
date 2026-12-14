"""Check each process and retain the timing evidence for the startup comparison."""
import argparse
import csv
from pathlib import Path
import zipfile
from statistics import median
from performance import read, rows, field, arrival

SCENES = ('Enhanced', 'Raster', 'Forest')
MODES = ('Late', 'Cook', 'Early')


def sample(d, reference, fresh, pilot):
    scene, mode, n = d.name.split('-')
    forest = scene == 'Forest'
    early = mode == 'Early'
    cook = mode != 'Late' and not pilot
    process = read(d, 'process')
    assert process['exit'] == 0 and process['startup_file_ms'] > 0
    s = read(d, 'startup')
    assert s['prefetched'] == 1
    if not pilot:
        assert (s['cookJobs'] == 16) == cook
    pso = read(d, 'pipeline')
    assert (pso['factories'] >= 2 and pso['events'] > 0) == early
    transfer = rows(d, 'transfer')
    assert len(transfer) == (21 if forest else 1)
    assert all(int(r['status']) in (0,-6) and int(r['validation_bytes']) == 0 for r in transfer)
    assert transfer[0]['status'] == '0' and transfer[0]['mask'] == '65535'
    cache = 0
    if fresh:
        profile = d.parent/'Profiles'/d.name/'Saved'
        cache = sum(f.stat().st_size for f in profile.glob('*.upipelinecache'))
        assert cache, d
    if forest:
        a = read(d,'arrival')
        assert (a['instances'],a['variants']) == (491,70)
        v = arrival(d)
        assert v['terrain_ms'] <= v['first_ms'] <= v['half_ms'] <= v['all_ms']
        ready, first, peak = a['terrainMs'], a['firstMs'], a['worstMs']
    else:
        cfg = read(d,'settings')
        assert (cfg['width'],cfg['height'],cfg['screen'],cfg['vsync']) == (2560,1440,100,0)
        assert (cfg['actions'],cfg['trees'],cfg['damaged']) == (0,50,1)
        assert cfg['aa'] == cfg['lumen'] == cfg['hardware'] == int(scene=='Enhanced')
        assert rows(d,'route') == reference
        frames = rows(d,'play')
        assert [int(r['step']) for r in frames] == list(range(1,91))
        a = read(d,'launch')
        ready, first = a['firstReadyTickMs'], a['fenceMs']
        peak = field(frames,'frame_ms')[-1]
        assert all(r['live_tiles'] == '1' for r in frames if float(r['elapsed_ms']) >= ready)
        assert 0 < ready <= first <= float(frames[-1]['elapsed_ms'])
        assert (d/'Workshop.png').is_file()
    if not pilot:
        assert 0 <= a['pendingEnd'] <= a['pendingPublish'] <= pso['pending'] <= pso['events']
    setup = round(process['startup_file_ms'] - s['pickupMs'],3)
    return dict(scene=scene, mode=mode, run=int(n), setup_ms=setup,
                ready_ms=ready, first_ms=first, peak_ms=peak, launch_first_ms=round(setup+first,3),
                half_ms=a.get('halfMs'), all_ms=a.get('allMs'),
                launch_all_ms=round(setup+a['allMs'],3) if forest else None,
                worker_ready_ms=s['readyMs'], pickup_ms=s['pickupMs'], cook_jobs=s.get('cookJobs'),
                material_ms=pso['loadMs'], submit_ms=pso['submitMs'], lead_ms=pso['leadMs'],
                requests=pso['events'], pending_start=pso['pending'],
                pending_publish=a.get('pendingPublish'), pending_fence=a.get('pendingFence'),
                pending_end=a.get('pendingEnd'), cache_bytes=cache,
                host_tiles=sum(int(r['status']) != 0 for r in transfer))


def compare(folder, output, pilot=False, repeat=False):
    env = read(folder,'environment')
    assert env['suite']=='Launch' and env['rounds'] >= (2 if repeat else 4)
    modes = ('Late','Early') if pilot else MODES
    ref = rows(folder/'Enhanced-Late-1','route')
    assert len(ref) == 90 and all(r['phase']=='spawn' for r in ref)
    results = []
    commands = (folder/'order.txt').read_text().splitlines()
    for i in range(1,env['rounds']+1):
        direction = 1 if i%2 else -1
        for scene in SCENES[::direction]:
            for mode in modes[::direction]:
                d = folder/f'{scene}-{mode}-{i}'
                line = commands[len(results)]
                assert line.split()[0] == d.name
                assert ('-SdfNoEarlyPSO' in line) == (mode != 'Early')
                assert ('-SdfNoLaunchCook' in line) == (mode == 'Late' and not pilot)
                assert ('-UserDir=' in line) == env['freshProfiles']
                results.append(sample(d,ref,env['freshProfiles'],pilot))
    assert len(results) == len(commands)
    prefix = 'pilot' if pilot else 'repeat' if repeat else 'launch'
    with (output/f'{prefix}.csv').open('w',newline='') as f:
        writer = csv.DictWriter(f, fieldnames=list(results[0]))
        writer.writeheader()
        writer.writerows(results)
    print(prefix,'setup / ready / first / worst tick / launch to first / all / launch to all')
    for scene in SCENES:
        for mode in modes:
            group = [r for r in results if r['scene']==scene and r['mode']==mode]
            keys = ['setup_ms','ready_ms','first_ms','peak_ms','launch_first_ms']
            if scene=='Forest':
                keys += ['all_ms','launch_all_ms']
            print(scene,mode,*(round(median(r[k] for r in group),2) for k in keys))
    return results


def report(results, out, args):
    links = ''
    if args.repeat:
        links += ' · <a href="repeat.csv">Usual profile</a>'
    if args.pilot:
        links += ' · <a href="pilot.csv">Initial experiment</a>'
    fresh = read(args.launch,'environment')['freshProfiles']
    condition = 'a separate empty UE user profile per launch' if fresh else 'the usual UE user profile'
    count = len(results)//(len(MODES)*len(SCENES))
    def cells(items):
        return ''.join(f'<td>{s}</td>' for s in items)
    def bars(key, limit):
        v = median(r[key] for r in subset)
        return f'<td style="--p:{min(100,v*100/limit):.2f}%">{v:.1f}</td>'
    body = ''
    titles = ('Workshop · hardware Lumen','Workshop · raster','Radius-eight forest')
    for scene, title in zip(SCENES,titles):
        forest = scene == 'Forest'
        extra = '<th>Half</th><th>All</th><th>Launch to all</th>' if forest else ''
        body += f'<h2>{title}</h2><div><table><tr><th>Median (ms)</th><th>Setup</th><th>Ready</th><th>First fence</th><th>Launch to fence</th><th>Worst tick*</th>{extra}</tr>'
        details = ''
        for mode,label in zip(MODES,('Previous','Collision only','Collision + pipelines')):
            subset = [r for r in results if r['mode']==mode and r['scene']==scene]
            body += '<tr><th>'+label+'</th>'
            body += bars('setup_ms',2000)+bars('ready_ms',140)+bars('first_ms',160)+bars('launch_first_ms',2000)
            body += cells([round(max(r['peak_ms'] for r in subset),2)])
            if forest:
                body += bars('half_ms',220)+bars('all_ms',320)+bars('launch_all_ms',2200)
            body += '</tr>'
            for r in subset:
                fields = ['setup_ms','ready_ms','first_ms','launch_first_ms','peak_ms','pending_start','pending_publish']
                details += f'<tr><th>{mode} · {r["run"]}</th>'+cells(r[k] for k in fields)+'</tr>'
        body += '</table><details><summary>Individual launches</summary><table><tr><th>Mode · run</th><th>Setup</th><th>Ready</th><th>Fence</th><th>Launch to fence</th><th>Peak</th><th>Pending at start</th><th>At publish</th></tr>'+details+'</table></details></div>'
    (out/'index.html').write_text(f"""<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>SDF Craft · Startup</title>
<style>
body{{background:#f8f7f1;color:#17302b;font:16px/1.5 system-ui;margin:4vw auto;padding:0 4vw;max-width:1100px}}
h1,h2{{letter-spacing:-.03em;line-height:1.1}}h1{{font-size:clamp(32px,5vw,56px);margin:.4em 0}}h2{{margin-top:1.6em}}
a,summary,strong{{color:#06594c}}summary{{cursor:pointer}}p{{max-width:90ch}}div{{overflow:auto}}
table{{border-collapse:collapse;width:100%;margin:1em 0;font-variant-numeric:tabular-nums;font-size:14px}}
td,th{{white-space:nowrap;padding:.65em;text-align:right;border-bottom:1px solid #b9ccc4}}
th:first-child{{text-align:left}}td{{background:linear-gradient(to right,#b2dfca var(--p,0%),transparent 0)}}
</style>
<strong>SDF CRAFT &nbsp; / &nbsp; SHIPPING &nbsp; / &nbsp; STARTUP</strong>
<h1>From launch to first terrain</h1>
<p><a href="launch.csv">Primary runs</a>{links} · <a href="raw.zip">Raw evidence and settings</a> · <a href="../Steady/index.html">Rendering comparison</a></p>
<p>{count} rounds with {condition}. Cooked shaders and shared driver caches remain in place. The collision-only path prepares all center shapes on the launch worker. The combined path also requests the two material pipelines early at high priority.</p>
<p>Lower is faster. Bars share a scale within each column. Setup estimates the interval from process launch to streaming. Ready and fence times start at streaming. Launch to fence includes both intervals for each process. A swapchain fence confirms renderer progress. Physical display time is unmeasured.</p>
<p>The workshop uses the first 90 steps at 1440p with VSync off. Ready marks the first sampled tick with a live center tile. Forest uses 720p with VSync requested. Ready marks terrain publication. Half and all measure coverage of the 49 visible sources.</p>
{body}
<p>* Worst tick takes the largest single interval across the runs. Other columns show medians. The detailed rows use Late for previous, Cook for collision only and Early for both changes. Pending counts refer only to the early game requests. Zero on a control means no such request was issued.</p></html>""", encoding='utf8')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('launch',type=Path)
    parser.add_argument('out',type=Path)
    parser.add_argument('--pilot',type=Path,help='Initial medium-priority experiment before launch cooks')
    parser.add_argument('--repeat',type=Path,help='Second run set using the usual user cache')
    parser.add_argument('--checks',nargs=2,type=Path,metavar=('STREAMING','JOURNEY'))
    parser.add_argument('--traces',type=Path,nargs='+')
    args=parser.parse_args()
    args.out.mkdir(parents=True,exist_ok=True)
    folders = [args.launch]
    results = compare(args.launch,args.out)
    report(results,args.out,args)
    if args.repeat:
        assert (args.launch/'binaries.txt').read_bytes() == (args.repeat/'binaries.txt').read_bytes()
        assert read(args.launch,'environment')['freshProfiles'] and not read(args.repeat,'environment')['freshProfiles']
        compare(args.repeat,args.out,repeat=True)
        folders.append(args.repeat)
    if args.pilot:
        compare(args.pilot,args.out,True)
        folders.append(args.pilot)
    with zipfile.ZipFile(args.out/'raw.zip','w',zipfile.ZIP_DEFLATED) as z:
        for folder in folders:
            for f in sorted([*folder.glob('*.*'),*folder.glob('*/*.*')]):
                if f.is_file() and f.suffix in ('.csv','.txt','.json'):
                    z.write(f,Path(folder.name)/f.relative_to(folder))
        if args.checks:
            hashes = (args.launch/'binaries.txt').read_text().splitlines()
            for d in args.checks:
                assert (d/'binaries.txt').read_text().splitlines() == hashes[:2]
                for f in d.iterdir():
                    if f.suffix in ('.csv','.txt','.json'):
                        z.write(f,Path(d.name)/f.name)
            checks = read(args.checks[0],'summary')
            assert {'Direct','Host','Recovery','Hardware','Raster','Software','Reference','Match'} <= checks.keys()
            assert read(args.checks[0]/'Direct','startup')['cookJobs'] == 16
            journey = read(args.checks[1],'summary')
            assert journey['passed'] and journey['differences']==0
        if args.traces:
            assert len({(d/'binaries.txt').read_bytes() for d in args.traces})==1
            for d in args.traces:
                events = rows(d, 'startup-scopes')
                first = min(float(e['StartTime']) for e in events if e['TimerName']=='Sdf_FrameSample')
                tree = [e for e in events if e['TimerName']=='M_TreePrefab' and e['ThreadName'].startswith('PSOPrecompilePool')]
                if tree:
                    start = 1000*(min(float(e['StartTime']) for e in tree)-first)
                    end = 1000*(max(float(e['EndTime']) for e in tree)-first)
                    print(d.name, len(tree), 'tree pipeline tasks, ms relative to first sample',round(start,2),round(end,2))
                for f in sorted(d.iterdir()):
                    if f.suffix in ('.csv','.txt','.json','.rsp'):
                        z.write(f,Path(d.name)/f.name)


if __name__=='__main__':
    main()

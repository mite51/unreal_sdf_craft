"""Compare packaged terrain rendering and tile priorities on one machine."""
import argparse
import json
import shutil
import zipfile
from pathlib import Path
from statistics import median
from performance import arrival, field, play, read, rows, verify


def coverage(d):
    a = arrival(d)
    if d.name.startswith('Vulkan'):
        assert '21 batches' in (d/'stdout.log').read_text()
    else:
        raw = read(d, 'arrival')
        assert raw['readyMs'] > 0 and (raw['instances'], raw['variants']) == (491, 70)
        startup = read(d, 'startup')
        a.update(prefetch_ready_ms=startup['readyMs'], pickup_ms=startup['pickupMs'])
        t = rows(d, 'transfer')
        assert len({(r['tile_x'], r['tile_z']) for r in t}) == len(t) == 21
        assert all(int(r['status']) in (0, -6) and not int(r['validation_bytes']) for r in t)
        a.update(ready_ms=raw['readyMs'], instances=raw['instances'], variants=raw['variants'],
                 fallback=sum(int(r['status']) != 0 for r in t),
                 generated=sum(int(r['generated_chunks']) for r in t))
    assert 0 < a['first_ms'] <= a['half_ms'] <= a['all_ms']
    return a


def gameplay(d, plan, loops, out):
    result = play(d, plan, loops, out)
    if not d.name.startswith('Vulkan'):
        assert not result['copies']['host_mesh_bytes']
        assert (result['settings']['trees'], result['settings']['damaged']) == (377, 9)
    data = rows(d, 'play')
    # Fixed pose at noon after the return. Exclude the first 180 steps for
    # streaming, temporal history and the delayed GPU frame counter.
    still = [r for r in data if (p := plan[int(r['step'])-1])['phase'] == 'back'
             and int(p['frame']) >= 180]
    assert len(still) == 180 * loops
    assert all(int(r['live_tiles']) == 9 and not int(r['queue']) and
               not int(r.get('staged',0)) and float(r['gpu_ms']) > 0 for r in still)
    result['still'] = {k: field(still, k+'_ms') for k in ('frame', 'gpu')}
    for group in [result, *result['phases'].values(), *result['cycles'].values()]:
        del group['peaks']
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ['coverage','steady','audit','out']:
        parser.add_argument(name, type=Path)
    parser.add_argument('--checks', nargs=2, type=Path, metavar=('STREAMING','JOURNEY'))
    args = parser.parse_args()
    out = args.out
    (out/'hitches').mkdir(parents=True, exist_ok=True)
    env = read(args.steady, 'environment')
    c = read(args.coverage, 'environment')
    def versions(folder):
        return {name:digest for digest,name in (line.split() for line in
                (folder/'binaries.txt').read_text(encoding='utf-8-sig').splitlines())}
    baseline = versions(args.steady)
    for folder in (args.coverage, args.audit, args.steady):
        e = read(folder, 'environment')
        assert all(env[k] == e[k] for k in ('cpu','gpu','commit'))
        binaries = versions(folder)
        for asset in ('SdfCuda.dll','SdfCraft-Win64-Shipping.exe','Route.exe','WorkshopRoute.h','step0.sdf'):
            assert binaries[asset] == baseline[asset], (folder, asset)
        assert all(read(d,'process')['exit'] == 0 for d in folder.iterdir() if d.is_dir())
    verify(args.audit)
    assert env['rounds'] >= 2 and c['rounds'] >= 4 and set(env['heights']) == {1080,1440}
    assert env['suite'] == 'Steady' and c['suite'] == 'Coverage'
    for folder in (args.coverage, args.steady):
        for line in (folder/'order.txt').read_text().splitlines():
            name = line.split()[0]
            previous = 'Old' in name or name.startswith('Previous')
            assert ('-SdfDynamicTerrain' in line) == ('-SdfSharedMaterial' in line) == previous
            assert ('-SdfDistanceOrder' in line) == (previous or name.startswith('Distance'))
    plan = rows(args.steady/'Vulkan-1440-1','route')
    assert len(plan) == 2814 * env['loops']
    assert 'Arrival.exe' in versions(args.coverage)
    assert all(r['action']=='0' for r in plan if r['phase']=='back')
    assert all(rows(d,'route') == plan[:2814] for d in args.audit.glob('*-720-1'))
    # Match the tile coordinates as well as counts, including host fallbacks.
    footprints = [{(r['tile_x'],r['tile_z']) for r in rows(d.parent,'transfer')}
                  for d in args.coverage.glob('*/arrival.json')]
    assert len(footprints) == 3*c['rounds'] and all(f == footprints[0] for f in footprints)
    arrivals = {}
    for mode in ('Vulkan','Previous','Distance','Unreal'):
        group = [coverage(args.coverage/f'{mode}{n+1}') for n in range(c['rounds'])]
        arrivals[mode] = group
        print(mode, [round(median(r[k+'_ms'] for r in group),2) for k in
                     ('terrain','first','half','all','ready','launch_all')])
    runs = {}
    for h in sorted(env['heights']):
        for mode in ('Vulkan','RasterOld','Raster','EnhancedOld','Enhanced'):
            key = f'{mode}-{h}'
            group = [gameplay(args.steady/f'{key}-{n+1}', plan, env['loops'], out) for n in range(env['rounds'])]
            runs[key] = group
            print(key, [round(median(r['still'][k][1] for r in group),3) for k in ('frame','gpu')],
                  [r['ms'] for r in group])
            if h == 1440:
                shutil.copyfile(args.steady/f'{key}-1/Workshop.png', out/f'{mode}.png')
    summary = dict(environment=env, coverage=arrivals, runs=runs,
                   stats=['count','p50','p95','p99','max'], unit='ms')
    if args.checks:
        for folder in args.checks:
            checks = versions(folder)
            for asset in ('SdfCuda.dll','SdfCraft-Win64-Shipping.exe'):
                assert checks[asset] == baseline[asset], (folder, asset)
        stream, journey = (read(d,'summary') for d in args.checks)
        assert journey['passed'] and journey['differences'] == 0
        assert {'Direct','Host','Recovery','Match','Hardware','Software','Reference','Raster'} <= stream.keys()
        summary.update(streaming=stream, journey=journey)
    (out/'summary.json').write_text(json.dumps(summary,indent=1),encoding='utf-8')
    with zipfile.ZipFile(out/'raw.zip','w',zipfile.ZIP_DEFLATED) as z:
        for folder in (args.coverage, args.steady, args.audit):
            for f in sorted(folder.rglob('*')):
                if f.is_file() and (f.suffix in ('.csv','.txt','.sdf','.json') or f.name == 'stdout.log'):
                    z.write(f, Path(folder.name)/f.relative_to(folder))
        if args.checks:
            for name, folder in zip(('Streaming','Journey'), args.checks):
                for f in folder.iterdir():
                    if f.suffix in ('.csv','.json','.txt'):
                        z.write(f, Path(name)/f.name)
    report(summary, out)


def report(summary, out):
    env = summary['environment']
    labels = ['Vulkan','UE previous','UE materials + static draws','UE + view priority']
    def cells(values):
        return ''.join(f'<td>{v}</td>' for v in values)
    def head(labels):
        return '<tr>'+''.join(f'<th>{s}</th>' for s in labels)+'</tr>'
    def bar(v, limit):
        return f'<td style="--p:{min(100,100*v/limit):.1f}%">{v:.2f}</td>'
    cover = head(['1280 × 720','Terrain','First trees','Half','All visible','Ready','Launch to all','Worst tick'])
    for label, group in zip(labels,summary['coverage'].values(),strict=True):
        values = [median(r[k+'_ms'] for r in group) for k in
                  ('terrain','first','half','all','ready','launch_all')]
        cover += '<tr><th>'+label+'</th>'+''.join(bar(v,limit) for v,limit in zip(values,[100,150,250,500,550,2500]))
        cover += cells([f"{max(r['tick'][4] for r in group):.1f}"])+'</tr>'
    details = head(['Run','Terrain','First trees','Half','All visible','Ready','Launch to all','Worst tick','Generated','Fallbacks'])
    for mode, group in summary['coverage'].items():
        for n, r in enumerate(group,1):
            details += f'<tr><th>{mode} {n}</th>'+cells([f'{r[k+"_ms"]:.2f}' for k in
                ('terrain','first','half','all','ready','launch_all')]+[r['tick'][4],r.get('generated','–'),r.get('fallback','–')])+'</tr>'
    titles = ['Vulkan','Raster · previous','Raster · updated','Lumen · previous','Lumen · updated']
    route = ''
    for h in (1440,1080):
        route += '<table>'+head([f'{h}p','Still GPU','Still frame','Flight','Flight p95','Route','Route p95','Worst','Time (s)'])
        links = head(['Run','Still GPU','Still frame','Flight','Flight p95','Route','Route p95','Worst','Time (s)','Hitch'])
        for mode, label in zip(('Vulkan','RasterOld','Raster','EnhancedOld','Enhanced'),titles):
            key = f'{mode}-{h}'
            g = summary['runs'][key]
            samples = []
            for n, r in enumerate(g,1):
                flight = r['phases']['flight']['frame']
                samples.append([r['still']['gpu'][1],r['still']['frame'][1],flight[1],flight[2],
                                r['frame'][1],r['frame'][2],r['frame'][4],r['ms']/1000])
                links += f'<tr><th>{label} {n}</th>'+cells(f'{v:.2f}' for v in samples[-1])
                links += f'<td><a href="hitches/{key}-{n}.csv">Step {r["hitch"]["step"]}</a></td></tr>'
            route += '<tr><th>'+label+'</th>'
            route += ''.join(bar(max(v) if i==6 else median(v), limit)
                             for i,(v,limit) in enumerate(zip(zip(*samples),[6,6,6,8,6,8,100,20])))+'</tr>'
        route += f'</table><details><summary>Individual {h}p runs and worst-frame CSVs</summary><table>{links}</table></details>'
    images = ''.join(f'<figure><a href="{m}.png"><img loading="lazy" alt="{label}" src="{m}.png"></a><figcaption>{label}</figcaption></figure>'
                     for m,label in zip(('RasterOld','Raster','EnhancedOld','Enhanced'),titles[1:]))
    (out/'index.html').write_text(f"""<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Workshop performance · Rendering and forest arrival</title>
<style>
body{{background:#f7f6f0;color:#152e29;font:16px/1.5 system-ui;margin:4vw auto;padding:0 4vw;max-width:1100px}}
h1,h2{{letter-spacing:-.035em;line-height:1.1}}h1{{font-size:clamp(32px,5vw,60px);margin:.5em 0}}h2{{margin-top:1.8em}}
a,summary,strong{{color:#035e55}}summary{{cursor:pointer}}p{{max-width:84ch}}section{{overflow:auto}}
table{{border-collapse:collapse;width:100%;margin:1em 0;font-variant-numeric:tabular-nums;font-size:14px}}
td,th{{white-space:nowrap;padding:.6em;text-align:right;border-bottom:1px solid #b9ccc4}}
th:first-child{{text-align:left}}td{{background:linear-gradient(to right,#b9e0cf var(--p,0%),transparent 0)}}
aside{{display:grid;grid-template-columns:repeat(2,1fr);gap:1em}}figure{{margin:0}}img{{width:100%}}
</style>
<strong>SDF CRAFT &nbsp; / &nbsp; SHIPPING &nbsp; / &nbsp; 03</strong><h1>Rendering and forest arrival</h1>
<p>{env['cpu']} · {env['gpu']}<br>
<a href="raw.zip">Download raw data and commands</a> · <a href="summary.json">Summary JSON</a> · <a href="../Performance/index.html">Original comparison</a></p>
<p>Lower is faster. Times in milliseconds unless marked. Each row shows the median across processes, except worst which takes the largest single interval. Bars share a scale within each column.</p>
<h2>Forest arrival</h2>
<p>Four rounds with VSync requested. The first five milestones start with streaming. All visible covers 49 sources. Ready includes all 21 tiles, even behind the camera. Each UE run ended with 491 trees in 70 batches. UE observes a swapchain fence for visible trees, Vulkan records submission. Generated counts source chunks including repeated halos. Fallbacks count transfers that used a host upload when all slots were busy. These timing endpoints differ from physical display time.</p>
<section><table>{cover}</table><details><summary>Every launch, including first use and transfer fallbacks</summary><table>{details}</table></details></section>
<h2>Hillside workshop</h2>
<p>{env['rounds']} rounds in alternating order. Each process ran {env['loops']*2814:,} steps and {env['loops']*32} edits with VSync off. Still uses the final 180 frames at noon after each return. Flight and route show median frame time and p95. Total time includes streaming and edit waits. Both UE presets retain the same nine tiles, 377 trees and collision. Vulkan uses its own lighting and renderer.</p>
<section>{route}</section>
<h2>Workshop after the return</h2><p>First round at 1440p. Open an image for the native capture. <a href="Vulkan.png">Vulkan reference</a></p>
<aside>{images}</aside></html>""",encoding='utf-8')


if __name__ == '__main__':
    main()

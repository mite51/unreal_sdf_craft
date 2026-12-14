"""Validate the scheduling A/B against the archived workshop commands and masks."""
from analyze import csv, groups, json, math, mean, Path, read, require, sys, timings, write


def stats(label, samples):
    edits=[e for s in samples for e in s['edits']]
    frames=[f for s in samples for f in s['frames']]
    fresh=[e for e in edits if e['edit'] in groups['fresh']]
    history=[e for e in edits if e['edit'] in groups['history']]
    delta=sorted(f['frame_ms'] for f in frames)
    fresh_frames=[f for f in frames if f['step'] in [1,5,8,9,10,11]]
    gpu=sorted(f['gpu_ms'] for f in fresh_frames if f['gpu_ms']>0)
    def pct(q,values=delta): return values[math.ceil(q*len(values))-1] if values else ''
    return dict(mode=label, runs=len(samples), source_ms=mean(s['source'] for s in samples),
                forest_ms=mean(s['forest'] for s in samples),
                adaptive_ms=mean(e['adaptive_ms'] for e in fresh),
                collision_ms=mean(e['total_ms'] for e in fresh),
                fence_ms=mean(e['fence_ms'] for e in fresh),
                history_fence_ms=mean(e['fence_ms'] for e in history),
                frames=len(frames), limited=sum(f['edit_limit_fps']>0 for f in frames),
                median=pct(.5), p95=pct(.95), p99=pct(.99), worst=max(delta),
                over_10=sum(v>10 for v in delta), over_120hz=sum(v>1000/120 for v in delta),
                fresh_frame_count=len(fresh_frames),fresh_gpu_samples=len(gpu),
                fresh_gpu_median=pct(.5,gpu),fresh_gpu_p95=pct(.95,gpu),fresh_gpu_p99=pct(.99,gpu),
                fresh_round_waits=sum(f['pacing_rounds'] for f in fresh_frames),
                requested_ms=sum(f['pacing_requested_us'] for f in fresh_frames)/1000)


def verify_pipeline(run, enabled, edits, transfers):
    offset=9
    for e in edits:
        count=int(e['tiles'])
        batch=transfers[offset:offset+count]
        offset+=count
        require(e['chained_tiles']==(count if enabled else 0),run+' wrong dispatch')
        if enabled:
            require(len({t['slot'] for t in batch})==count,run+' in-flight lease reuse')
        if not enabled or count==1:
            require(e['snapshot_ms']==e['overlap_ms']==0,run+' unexpected conversion task')
        else:
            require(e['snapshot_ms']>0,run+' missing snapshot')
        require(e['worker_cooks']==sum(int(t['mask']-t['generated_mask']).bit_count() for t in batch),
                run+' incomplete adaptive collision publication')
    if enabled:
        require(any(e['overlap_ms']>0 for e in edits),run+' no conversion overlap')


def pipeline_stats(label,samples):
    edits=[e for s in samples for e in s['edits']]
    for group in ['fresh','fresh_single','fresh_pair','brush','voxel','history','all']:
        category=group.split('_')[0]
        selected=[e for e in edits if e['edit'] in groups[category]]
        if category!=group:
            count=1 if group=='fresh_single' else 2
            selected=[e for e in selected if e['tiles']==count]
        two=[e for e in selected if e['tiles']==2]
        yield dict(mode=label, group=group, samples=len(selected), pairs=len(two),
                   overlapping=sum(e['overlap_ms']>0 for e in two),
                   overlap_ms=mean(e['overlap_ms'] for e in two) if two else 0,
                   snapshot_ms=mean(e['snapshot_ms'] for e in two) if two else 0,
                   **{k:mean(e[k] for e in selected) for k in
                      ['adaptive_ms','convert_ms','transfer_ms','worker_max_ms','swap_ms','total_ms','fence_ms']})


def summarize(base, fps, cap, mode_name='Scheduling'):
    require(mode_name in ('Scheduling','Pipeline','Contention','GpuRounds','Flips','Submission','Readback'), 'Unknown comparison')
    pipeline=mode_name in ('Pipeline','Contention','GpuRounds','Flips','Submission','Readback')
    ref=Path(__file__).resolve().parents[2]/'Measurements/Parity'
    tiles=[[] for _ in range(14)]
    with (ref/'tiles.csv').open() as f:
        for row in csv.reader(f):
            i,x,z,m,a=map(int,row[:5])
            tiles[i].append((x,z,m,a))
    with (ref/'actions.csv').open() as f:
        actions=[int(row[1]) for row in csv.reader(f)]
    runs=(base/'order.txt').read_text(encoding='utf-8-sig').splitlines()
    modes=['Before','After']
    require(runs and runs==[m+str(i) for i in range(1,1+len(runs)//2)
                            for m in (modes if i%2 else modes[::-1])], 'Incomplete block')
    blocks={m:[] for m in modes}
    results=[]
    for run in runs:
        mode=next(m for m in modes if run.startswith(m))
        p=base/run
        frames=[]
        edits=timings(p,tiles,actions,frames,run)
        transfers=read(p/'transfer.csv')
        require(all(t['status']==t['host_mesh_bytes']==t['validation_bytes']==0 for t in transfers),
                run+' transfer failure')
        require(sum(t['generated_chunks'] for t in transfers[:9])==196 and
                not any(t['generated_chunks'] for t in transfers[9:31]),run+' source mismatch')
        limited=[f for f in read(p/'play.csv') if f['edit_limit_fps']]
        if pipeline:
            verify_pipeline(run,mode_name in ('Contention','GpuRounds','Flips','Submission','Readback') or mode=='After',edits,transfers)
        expected=(pipeline or mode=='After') and (not cap or cap>fps)
        require(bool(limited)==expected and all(f['edit_limit_fps']==fps and f['step'] in
                [1,5,8,9,10,11,15] for f in limited),run+' frame limit misapplied')
        if expected:
            require(all(any(f['step']==step for f in limited) for step in [1,5,8,9,10,11]),
                    run+' missing frame scheduling on fresh edit')
        sample=dict(edits=edits,frames=frames,source=sum(t['source_ms'] for t in transfers[:9]),
                    forest=json.loads((p/'forest.json').read_text())['readyMs'])
        results.append(stats(run,[sample]))
        blocks[mode].append(sample)
    if pipeline:
        write(base/'pipeline.csv',[row for m in modes for row in pipeline_stats(m,blocks[m])])
    totals=[dict(edit_fps=fps if pipeline or m=='After' else 0, max_fps=cap, **stats(m,blocks[m])) for m in modes]
    write(base/'runs.csv',results)
    write(base/'summary.csv',totals)
    print((base/'summary.csv').read_text())


if __name__=='__main__':
    summarize(Path(sys.argv[1]),int(sys.argv[2]),int(sys.argv[3]),*sys.argv[4:])

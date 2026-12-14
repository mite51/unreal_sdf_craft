"""Condense separate Development Insights captures. Timers are inclusive."""
from collections import defaultdict
import csv
import json
from pathlib import Path
import sys
import zipfile

from performance import stats, rows, read


def collect(d):
    hitch=read(d,'hitch')
    lo,hi=float(hitch['start']),float(hitch['end'])
    assert abs(1000*(hi-lo)-float(hitch['frame']['frame_ms']))<.2
    gpu=defaultdict(list)
    cpu=defaultdict(list)
    for r in rows(d,'sun'):
        name=r['TimerName']
        duration=1000*(float(r['EndTime'])-float(r['StartTime']))
        if r['ThreadName']=='GPU0-Graphics0':
            gpu[name].append(duration)
        elif r['ThreadName'].startswith('GPU0-'):
            gpu[r['ThreadName']+'/'+name].append(duration)
        elif name in ('Sync_RenderingThread','Submission_Wait','D3D12_Present',
                       'WaitForVisibilityTasks','GameThreadWaitForTask',
                       'GPUBound_WaitingForGPUForOcclusionQueries_SeeGPUTrack'):
            cpu[name].append(duration)
    assert len(gpu['Frame'])>=50, 'No GPU frame track'
    def top(mapping,n):
        groups=[(k,stats(g)) for k,g in mapping.items() if len(g)>=50]
        return dict(sorted(groups,key=lambda item:-item[1][1])[:n])
    hitch_events=defaultdict(dict)
    for r in rows(d,'hitch'):
        dt=1000*(min(hi,float(r['EndTime']))-max(lo,float(r['StartTime'])))
        if dt<.2:
            continue
        name=r['TimerName']
        track=hitch_events[r['ThreadName']]
        track[name]=max(track.get(name,0),round(dt,4))
    return dict(hitch=hitch,settings=read(d,'settings'),gpu=top(gpu,45),cpu=top(cpu,10),
                overlaps={k:dict(sorted(v.items(),key=lambda x:-x[1])[:25]) for k,v in hitch_events.items()})


if __name__=='__main__':
    out=Path(sys.argv[1])
    out.mkdir(parents=True,exist_ok=True)
    results={}
    with zipfile.ZipFile(out/'profiles.zip','w',zipfile.ZIP_DEFLATED) as z:
        for d in map(Path,sys.argv[2:]):
            name='Enhanced' if read(d,'settings')['hardware'] else 'Raster'
            results[name]=collect(d)
            for f in d.iterdir():
                if f.suffix in ('.csv','.json','.txt','.rsp'):
                    z.write(f,name+'/'+f.name)
        assert set(results)=={'Raster','Enhanced'}
        z.writestr('profiles.json',json.dumps(results,indent=2))
    (out/'profiles.json').write_text(json.dumps(results,indent=2),encoding='utf8')

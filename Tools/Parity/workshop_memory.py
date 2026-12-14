"""Check the full-coverage memory checkpoints of the Development replay."""
from pathlib import Path
import json
import sys
from performance import rows, read, stats
import zipfile

def main(source,out):
    d=source/'Soak1'
    cfg=read(source,'environment')
    state=read(d,'settings')
    cycles=cfg['loops']
    assert read(d,'process')['exit']==0 and state['actions']==cycles*32
    assert state['hardware']==1 and state['height']==1440
    frames=rows(d,'play')
    marks=rows(d,'memory')
    back=[r for r in marks if r['phase']=='back']
    assert len(back)==cycles and len(frames)>=cycles*2814
    assert len(set((r['tiles'],r['trees']) for r in back))==1 and back[0]['tiles']=='9'
    gpu=rows(d,'resources')
    start=read(d,'process')['startup_file_ms']-read(d,'startup')['pickupMs']
    samples=[r for r in gpu if r['dedicated_bytes']]
    for row in back:
        stamp=float(row['elapsed_ms'])+start
        closest=min(samples,key=lambda r:abs(float(r['ms'])-stamp))
        row['gpu_sample_offset_ms']=round(float(closest['ms'])-stamp,1)
        row['dedicated_mib']=round(int(closest['dedicated_bytes'])/1048576)
    result={'frames':stats(r['frame_ms'] for r in frames),
            'total_s':float(frames[-1]['elapsed_ms'])/1000,
            'gpu_peak_mib':round(max(int(r['dedicated_bytes']) for r in samples)/1048576),
            'returns':back}
    out.mkdir(parents=True,exist_ok=True)
    (out/'memory.json').write_text(json.dumps(result,indent=2))
    with zipfile.ZipFile(out/'memory.zip','w',zipfile.ZIP_DEFLATED) as z:
        for f in source.rglob('*'):
            if f.is_file() and f.suffix in ('.json','.csv','.txt','.png'):
                z.write(f,f.relative_to(source).as_posix())
    for r in back:
        print(r['cycle'],r['working_mib'],r['uobjects'],r['last_gc_ms'],r['dedicated_mib'])
if __name__=='__main__':
    main(*map(Path,sys.argv[1:]))

"""Summarize CUDA activity from the one-worker replays. Exclude startup and history."""
from pathlib import Path
import csv
import sqlite3
import sys

def collect(folder, mode):
    with sqlite3.connect((folder/(mode+'.sqlite')).as_uri()+'?mode=ro',uri=True) as db:
        tags=db.execute("SELECT start,end,text FROM NVTX_EVENTS WHERE text LIKE 'mesh-%' ORDER BY start").fetchall()
        if [r[2] for r in tags]!=['mesh-'+str(i) for i in range(14)]:
            raise ValueError(f'{mode} missing NVTX markers {tags[:3]}')
        for i in [1,4,7,8,9,10]:
            start,end,_=tags[i]
            records=db.execute("""
                SELECT s.value, count(*),sum(k.end-k.start)
                FROM CUPTI_ACTIVITY_KIND_KERNEL k JOIN StringIds s ON k.shortName=s.id
                WHERE k.start>=? AND k.end<=? GROUP BY s.value ORDER BY 3 DESC
                """,(start,end)).fetchall()
            if not records: raise ValueError(f'{mode} edit {i} has no CUDA events')
            for name,count,elapsed in records:
                yield mode,i,name,count,elapsed/1e6

if __name__=='__main__':
    folder=Path(sys.argv[1]).resolve()
    with (folder/'kernels.csv').open('w',newline='') as f:
        out=csv.writer(f)
        out.writerow(['mode','edit','kernel','calls','ms'])
        for mode in ('Vulkan','SerialFull','Serial'):
            rows=list(collect(folder,mode))
            out.writerows(rows)
            print(mode,round(sum(r[4] for r in rows)/6,3),'ms per fresh edit')

"""Aggregate paired captures, retaining each edit and frame for independent review."""
from collections import defaultdict
from pathlib import Path
from statistics import mean
import csv
import json
import math
import shutil
import sys

from analyze import groups, read, require, write
from insights import replay


def table(path):
    with path.open(encoding="utf-8-sig",newline="") as f:
        return list(csv.DictReader(f))


def stats(label,runs):
    fresh=[e for e in runs["edits"] if e["edit"] in groups["fresh"]]
    history=[e for e in runs["edits"] if e["edit"] in groups["history"]]
    frames=runs["frames"]
    times=sorted(f["frame_ms"] for f in frames)
    def pct(q):
        return times[math.ceil(q*len(times))-1]
    return dict(mode=label,runs=len(fresh)//6,frames=len(frames),
                adaptive_ms=mean(e["adaptive_ms"] for e in fresh),
                collision_ms=mean(e["total_ms"] for e in fresh),
                fence_ms=mean(e["fence_ms"] for e in fresh),
                history_ms=mean(e["fence_ms"] for e in history),
                p50=pct(.5),p95=pct(.95),p99=pct(.99),worst=max(times),
                over10=sum(t>10 for t in times))


def report(base):
    modes=defaultdict(lambda:defaultdict(list))
    exports=base/"results"
    exports.mkdir(exist_ok=True)
    individual=[]
    tile_policies=set()
    plots={}
    labels={'Default':'Default readback','Async':'Async readback','One':'One query frame','Two':'Two query frames'}
    for capture in table(base/"captures.csv"):
        label=capture["mode"]
        name=capture["run"]
        p=Path(capture["directory"])
        edits,frames=replay(p)
        rows=dict(edits=edits,frames=frames)
        individual.append(dict(run=name,**stats(label,rows)))
        if label.startswith(("One","Two")):
            value=1 if label.startswith("One") else 2
            if (p/"occlusion.json").exists():
                state=json.loads((p/"occlusion.json").read_text())
                tile_policies.add(state.pop("tileQueries",1))
                require(len(tile_policies)==1 and state==dict(frames=value,holdReset=value-1,queries=1,probe=0),
                        name+" visibility configuration not confirmed")
            else:
                # Legacy Development captures used the console directly.
                require(f'r.NumBufferedOcclusionQueries = "{value}"' in (p/"run.log").read_text(errors="replace"),
                        name+" query setting not confirmed")
        dest=exports/name
        dest.mkdir(exist_ok=True)
        files=["edit.json","edits.csv","play.csv","presentation.csv","transfer.csv"]
        if (p/"occlusion.json").exists():
            files.append("occlusion.json")
        if "Bare" not in label:
            latency=table(p/"latency.csv")
            stalls=read(p/"stalls.csv")
            require(len(latency)==13 and len(stalls)==len(frames),name+" incomplete export")
            rows.update(latency=latency,stalls=stalls)
            plots[name]=dict(label=labels[label]+" · "+name,edits=latency,frames=stalls)
            files.extend(["latency.csv","stalls.csv","graphics.csv"])
        for f in files:
            shutil.copy2(p/f,dest/f)
        for kind,records in rows.items():
            modes[label][kind].extend(dict(run=name,**r) for r in records)
    write(exports/"runs.csv",individual)
    write(exports/"summary.csv",[stats(k,v) for k,v in modes.items()])
    latency=[]
    stalls=[]
    worst=[]
    for label,rows in modes.items():
        if "Bare" in label: continue
        for kind in ("fresh","history"):
            data=[r for r in rows["latency"] if r["kind"]==kind]
            latency.append(dict(mode=label,kind=kind,edits=len(data),
                **{k:mean(float(r[k]) for r in data) for k in data[0]
                   if k.endswith("_ms") and k!="dispatch_ms"}))
        for group in ("all","over10","within10"):
            data=[r for r in rows["stalls"] if group=="all" or (r["frame_ms"]>10)==(group=="over10")]
            if not data: continue
            stalls.append(dict(mode=label,group=group,frames=len(data),
                **{k:mean(r[k] for r in data) for k in data[0] if k.endswith("_ms") and k!="start_ms"}))
        worst.extend(sorted(rows["stalls"],key=lambda x:-x["frame_ms"])[:10])
    write(exports/"latency.csv",latency)
    write(exports/"stalls.csv",stalls)
    write(exports/"longest.csv",worst)
    template=Path(__file__).with_name("insights.html").read_text(encoding="utf-8")
    payload=json.dumps(plots,separators=(",",":")).replace("<","\\u003c")
    (exports/"index.html").write_text(template.replace("__CAPTURES__",payload),encoding="utf-8")
    print(exports)


if __name__=="__main__":
    report(Path(sys.argv[1]))

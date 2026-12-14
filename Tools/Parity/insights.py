"""Align the packaged terrain workshop with Development Timing Insights exports."""
from collections import defaultdict
from pathlib import Path
from statistics import mean
import csv
import math
import sys

from analyze import groups, read, require, timings, write
from scheduling import verify_pipeline


def replay(path):
    ref=Path(__file__).resolve().parents[2]/"Measurements/Parity"
    tiles=[[] for _ in range(14)]
    with (ref/"tiles.csv").open() as f:
        for row in csv.reader(f):
            i,x,z,m,a=map(int,row[:5])
            tiles[i].append((x,z,m,a))
    with (ref/"actions.csv").open() as f:
        actions=[int(row[1]) for row in csv.reader(f)]
    frames=[]
    edits=timings(path,tiles,actions,frames,path.name)
    verify_pipeline(path.name,True,edits,read(path/"transfer.csv"))
    return edits,frames


def events(path,name):
    with (path/(name+".csv")).open(encoding="utf-8-sig",newline="") as f:
        for row in csv.DictReader(f):
            yield (row["TimerName"],row["ThreadName"],
                   1000*float(row["StartTime"]),1000*float(row["EndTime"]))


def overlap(ranges,start,stop):
    """Length of the union. Parallel workers and nested timers must not double count."""
    end=start
    total=0
    for a,b in ranges:
        if a>=stop:
            break
        total+=max(0,min(b,stop)-max(a,end))
        end=max(end,b)
    return total


def milestones(path,edits,spans):
    rows=[]
    for i,(data,pres) in enumerate(zip(edits,read(path/"presentation.csv")),1):
        step=int(pres["step"])
        # Step 2 is a save. Two more commands run after the terrain sequence.
        dispatch=spans["EditDispatch"][step-1][0]
        start,finish=spans["EditWorker"][step-1]
        pickup=spans["EditPickup"][step-1][0]
        ready=spans["CollisionReady"][i-1][0]
        seen=spans[f"Present_{step}"][0][0]
        publish=next(a for a,b in spans["Publish"] if a<=ready<=b)
        require(dispatch<=start<=finish<=pickup<=publish<=ready<=seen,
                f"Step {step} edit order mismatch")
        require(abs(ready-dispatch-data["total_ms"])<0.25 and
                abs(seen-dispatch-data["fence_ms"])<0.25,
                f"Step {step} trace/CSV clock mismatch")
        # The first sample after publication starts the fence. Remaining
        # samples poll it. These boundaries describe observation, not scanout.
        ticks=[a for a,b in spans["FrameSample"] if ready<a<=seen]
        require(len(ticks)>=2,f"Step {step} missing fence start or poll")
        tiles=int(data["tiles"])
        def within(name):
            return [(a,b) for a,b in spans[name] if dispatch<=a<=ready]
        for name in ("NativeMesh","Transfer","ConvertTile","StageTile"):
            require(len(within(name))==tiles,f"Step {step} missing {name} span")
        cooks=within("ChaosCook")
        require(len(cooks)==data["worker_cooks"],f"Step {step} missing Chaos jobs")
        mesh=within("NativeMesh")
        conversion=within("ConvertTile")
        # Consecutive critical-path intervals from dispatch through the swapchain
        # marker. Worker detail below overlaps and must be treated separately.
        rows.append(dict(edit=i,step=step,kind="fresh" if i in groups["fresh"] else "history",
                         dispatch_ms=dispatch,queue_ms=start-dispatch,worker_ms=finish-start,
                         pickup_ms=pickup-finish,stage_ms=publish-pickup,publish_ms=ready-publish,
                         fence_tail_ms=seen-ready,to_fence_tick_ms=ticks[0]-ready,
                         until_observed_ms=seen-ticks[0],fence_polls=len(ticks)-1,
                         collision_ms=ready-dispatch,fence_ms=seen-dispatch,
                         native_ms=overlap(mesh,start,finish),adaptive_ms=data["adaptive_ms"],
                         transfer_ms=overlap(within("Transfer"),start,finish),
                         snapshot_ms=overlap(within("Snapshot"),start,finish),
                         conversion_ms=overlap(conversion,start,finish),
                         conversion_overlap_ms=sum(overlap(conversion,a,b) for a,b in mesh),
                         join_ms=overlap(within("JoinConvert"),start,finish),
                         cooks=len(cooks),longest_cook_ms=max((b-a for a,b in cooks),default=0),
                         cook_after_worker_ms=max([0]+[b-finish for a,b in cooks]),
                         cook_after_pickup_ms=max([0]+[b-pickup for a,b in cooks])))
    require(len(rows)==13,"Expected 13 publication milestones")
    return rows


def frames(path,spans):
    # Sample-to-sample intervals are the ones in play.csv. They can cross
    # engine tick boundaries. GPU event timestamps are not CPU fences.
    samples=[a for a,b in spans["FrameSample"]]
    play=read(path/"play.csv")
    require(len(samples)==len(play)+1,"Frame sample count does not match play.csv")
    tracks=defaultdict(list)
    gpu=defaultdict(list)
    for name,thread,a,b in events(path,"edit-threads"):
        if thread=="GameThread":
            if name=="Sync_RenderingThread": tracks["game_sync"].append((a,b))
            if name=="FEngineLoop_UpdateTimeAndHandleMaxTickRate": tracks["game_limit"].append((a,b))
            if name=="GameThreadWaitForTask": tracks["game_task_wait"].append((a,b))
        elif thread.startswith("RenderThread") and name=="WaitForVisibilityTasks":
            tracks["render_visibility"].append((a,b))
        elif thread=="RHIThread" and name=="Submission_Wait":
            tracks["rhi_submit_wait"].append((a,b))
        elif thread=="RHIThread" and name=="D3D12_Present":
            tracks["rhi_present"].append((a,b))
        elif thread=="GPU0-Graphics0" and name in {
                "Frame","SceneRender","RenderDeferredLighting","ShadowDepths","BasePass",
                "DiffuseIndirectAndAO","VolumetricCloudShadow","RayTracingGeometry",
                "RayTracingScene","PostProcessing","LumenReflections"}:
            gpu[name].append(b-a)
    for name,thread,a,b in events(path,"edit-visibility"):
        if name=="GPUBound_WaitingForGPUForOcclusionQueries_SeeGPUTrack":
            tracks["occlusion"].append((a,b))
    for name in ("game_sync","render_visibility","rhi_submit_wait"):
        require(tracks[name],"Missing Insights track "+name)
    require(gpu["Frame"],"Missing GPU graphics frame track")
    # Graphics spans are inclusive and may nest. Summarize the exported window
    # independently of the frame samples rather than assuming a queue offset.
    graphics=[]
    for name,values in sorted(gpu.items()):
        values.sort()
        graphics.append(dict(timer=name,calls=len(values),mean_ms=mean(values),
                             p95_ms=values[math.ceil(.95*len(values))-1],max_ms=values[-1]))
    write(path/"graphics.csv",graphics)
    # Retain intersections, not sums of concurrently blocked threads.
    tracks["visibility_query"]=[(max(a,c),min(b,d)) for a,b in tracks["render_visibility"]
                                for c,d in tracks["occlusion"] if c<b and d>a]
    tracks["sync_visibility_query"]=[(max(a,c),min(b,d)) for a,b in tracks["game_sync"]
                                     for c,d in tracks["visibility_query"] if c<b and d>a]
    for name in ("Tick","NativeMesh","ChaosCook","ConvertTile","Publish","StageTile","RenderUpload","RhiCopy"):
        require(spans[name],"Missing Sdf scope "+name)
        tracks[name]=spans[name]
    for v in tracks.values():
        v.sort()
    rows=[]
    for i,(data,a,b) in enumerate(zip(play,samples,samples[1:])):
        step=int(data["step"])
        if not 1<=step<=14: continue
        require(abs(b-a-data["frame_ms"])<0.25,"Frame recording clock mismatch")
        rows.append(dict(sample=i,step=step,start_ms=a,frame_ms=data["frame_ms"],
                         reported_gpu_ms=data["gpu_ms"],limit=int(data["edit_limit_fps"]),
                         **{name+"_ms":overlap(v,a,b) for name,v in tracks.items()}))
    return rows


def analyze(path):
    edits,_=replay(path)
    spans=defaultdict(list)
    for name,thread,a,b in events(path,"edit-events"):
        if name.startswith("Sdf_"):
            spans[name[4:]].append((a,b))
    for v in spans.values(): v.sort()
    parts=milestones(path,edits,spans)
    data=frames(path,spans)
    write(path/"latency.csv",parts)
    write(path/"stalls.csv",data)
    print("Aligned",len(parts),"edits and",len(data),"frames in",path)


if __name__=="__main__":
    for folder in sys.argv[1:]:
        analyze(Path(folder))

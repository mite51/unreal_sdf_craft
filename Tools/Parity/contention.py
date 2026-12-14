"""Summarize two Nsight Systems CUDA SQLite exports of the 1440p workshop."""
import sqlite3
from pathlib import Path
import sys

from analyze import require, write


def round_times(db,mode,kernels,interval):
    """Per-stream intervals. Gaps can include CUDA copies, pacing and graphics."""
    jobs={}
    total=0
    for stream,name,start,end,graph in db.execute(
            "SELECT k.streamId,s.value,k.start,k.end,k.graphId "+kernels+
            " WHERE k.start BETWEEN ? AND ? ORDER BY k.start",interval):
        if name=="startRounds":
            require(stream not in jobs,mode+" unexpected grid restart")
            total+=1
            jobs[stream]=dict(job=total,index=0,previous=end)
        elif stream in jobs:
            job=jobs[stream]
            if name=="kScoreEdges":
                job.update(first=start,busy=0,count=0,graph=bool(graph))
            require("first" in job,mode+" missing edge scores")
            job["busy"]+=end-start
            job["count"]+=1
            if name=="finishRound":
                job["index"]+=1
                first=job.pop("first")
                yield dict(mode=mode,job=job["job"],stream=stream,round=job["index"],
                           graph=int(job["graph"]),kernels=job["count"],
                           before_ms=(first-job["previous"])/1e6,
                           span_ms=(end-first)/1e6,kernel_ms=job["busy"]/1e6,
                           between_kernels_ms=(end-first-job["busy"])/1e6)
                job["previous"]=end
                if job["index"]==8:
                    del jobs[stream]
    require(total==16 and not jobs,mode+" incomplete round samples")


def readback_waits(db,mode,interval):
    # Associate each worker's copy with its immediately following event
    # record. Match waits by record generation because handles are reused.
    # A wait on the newest slot can also complete an older, unobserved copy.
    records={}
    previous={}
    submissions={}
    for tid,api,cor,start,end,size,kind in db.execute("""
        SELECT r.globalTid,s.value,r.correlationId,r.start,r.end,m.bytes,m.copyKind
        FROM CUPTI_ACTIVITY_KIND_RUNTIME r JOIN StringIds s ON r.nameId=s.id
        LEFT JOIN CUPTI_ACTIVITY_KIND_MEMCPY m ON m.correlationId=r.correlationId
        WHERE r.start BETWEEN ? AND ? ORDER BY r.start
        """,interval):
        if api.startswith(("cudaLaunchKernel","cudaGraphLaunch")):
            submissions.setdefault(tid,[]).append(start)
        if api.startswith("cudaEventRecord") and tid in previous:
            records[cor]=previous[tid]
        previous.pop(tid,None)
        if kind==2 and api.startswith("cudaMemcpyAsync") and (size==32 or size>102400):
            previous[tid]=(tid,size,start,end)
    if not records:
        return
    waits={record:(start,end) for record,start,end in db.execute("""
        SELECT e.correlationId,r.start,r.end
        FROM CUPTI_ACTIVITY_KIND_CUDA_EVENT e
        JOIN CUPTI_ACTIVITY_KIND_SYNCHRONIZATION y
          ON y.eventSyncId=e.eventSyncId AND y.eventId=e.eventId AND y.contextId=e.contextId
        JOIN CUPTI_ACTIVITY_KIND_RUNTIME r ON r.correlationId=y.correlationId
        JOIN StringIds s ON r.nameId=s.id
        WHERE s.value LIKE 'cudaEventSynchronize%' AND r.start BETWEEN ? AND ?
        """,interval)}
    for record,(tid,size,start,end) in records.items():
        wait=waits.get(record)
        yield dict(mode=mode,operation="progress" if size==32 else "clip",bytes=size,
                   enqueue_ms=(end-start)/1e6,
                   intervening_launches=sum(end<t<wait[0] for t in submissions.get(tid,[])) if wait else "",
                   until_wait_ms=(wait[0]-end)/1e6 if wait else "",
                   wait_ms=(wait[1]-wait[0])/1e6 if wait else "")


def measure(path, mode, kernel_times, rounds=None, readbacks=None):
    db=sqlite3.connect(path.resolve().as_uri()+"?mode=ro",uri=True)
    kernels="FROM CUPTI_ACTIVITY_KIND_KERNEL k JOIN StringIds s ON k.shortName=s.id"
    # The first 9 full tiles precede 13 edit actions covering 44 partitions.
    # Stop at the last pack before travel and streaming begin.
    packs=list(db.execute("SELECT k.end "+kernels+" WHERE s.value='pack' ORDER BY k.start"))
    require(len(packs)==580,mode+" incomplete workshop")
    interval=(packs[143][0],packs[187][0])
    counts=dict(db.execute("SELECT s.value,count(*) "+kernels+
                           " WHERE k.start BETWEEN ? AND ? GROUP BY s.value",interval))
    require(counts["copyClipped"]==39 and counts["kScoutActiveBlocks"]==16 and
            counts["finishSplitCount"]==128,mode+" unexpected adaptive workload")
    # A 32-byte progress snapshot replaces separate split and flip reads
    # when the GPU owns convergence. Count these only on a device run.
    starts=counts.get("startRounds",0)
    require(starts in (0,16) and counts.get("finishRound",0)==8*starts,
            mode+" incomplete GPU refinement")
    if readbacks is not None:
        readbacks.extend(readback_waits(db,mode,interval))
    if rounds is not None:
        rounds.extend(round_times(db,mode,kernels,interval))
    if kernel_times is not None:
        # A dense scalar pass uses 256 threads. The compact scalar
        # control and warp evaluator use 32. Keep the passes separate.
        for name,block,calls,ms in db.execute(
                "SELECT s.value,k.blockX,count(*),sum(k.end-k.start)/1e6 "+kernels+
                " WHERE k.start BETWEEN ? AND ? GROUP BY s.value,k.blockX ORDER BY 4 DESC",interval):
            kernel_times.append(dict(mode=mode,kernel=name,block_x=block,calls=calls,summed_ms=ms))
    rows=db.execute("""
        SELECT s.value,m.copyKind,m.bytes,r.end-r.start,m.end-m.start
        FROM CUPTI_ACTIVITY_KIND_RUNTIME r JOIN StringIds s ON r.nameId=s.id
        LEFT JOIN CUPTI_ACTIVITY_KIND_MEMCPY m ON r.correlationId=m.correlationId
        WHERE r.start BETWEEN ? AND ? AND
            (s.value LIKE 'cudaMemcpy%_pt%' OR s.value LIKE 'cudaStreamSynchronize%'
             OR s.value LIKE 'cudaStreamWaitEvent%' OR s.value LIKE 'cudaEvent%'
             OR s.value LIKE 'cuda%ExternalSemaphoresAsync%' OR s.value LIKE 'cudaLaunchKernel%'
             OR s.value LIKE 'cudaGraph%' OR s.value LIKE 'cudaStream%Capture%')
        """,interval)
    sums={}
    for api,kind,size,host,gpu in rows:
        if api.startswith("cudaStreamSynchronize"):
            group="stream_sync" if "_ptsz" in api else "transfer_stream_sync"
        elif not api.startswith("cudaMemcpy"):
            # Separate explicit-stream D3D12 publication from per-thread work.
            group=api.split("_")[0]+("_worker" if "_ptsz" in api else "")
        elif kind==1:
            group="scene_upload"
        elif kind==2 and starts and size==32:
            group="round_progress"
        elif kind==2:
            group="clip_read" if size>102400 else f"count_{size}B"
        else:
            continue
        if kind==2 and api.startswith("cudaMemcpyAsync"):
            group+="_async"
        data=sums.setdefault(group,[0,0,0,0])
        data[0]+=1
        data[1]+=size or 0
        data[2]+=host
        data[3]+=gpu or 0
    db.close()
    if starts:
        reads=sum(sums.get(k,[0])[0] for k in ("round_progress","round_progress_async"))
        require("count_12B" not in sums and reads>=starts,
                mode+" unexpected split or progress reads")
    for group,(calls,size,host,gpu) in sorted(sums.items()):
        yield dict(mode=mode,operation=group,calls=calls,bytes=size,worker_ms=host/1e6,
                   copy_ms=gpu/1e6 if size else "",clip_kernels=counts["clip"] if group.startswith("clip_read") else "")


if __name__=="__main__":
    before,after,output,*optional=map(Path,sys.argv[1:])
    times=[] if optional else None
    rounds=[] if len(optional)>1 else None
    readbacks=[] if len(optional)>2 else None
    write(output,[*measure(before,"Before",times,rounds,readbacks),
                  *measure(after,"After",times,rounds,readbacks)])
    if readbacks is not None:
        require(readbacks,"No asynchronous readback records")
        write(optional[2],readbacks)
    if rounds is not None:
        write(optional[1],rounds)
    if optional:
        write(optional[0],times)

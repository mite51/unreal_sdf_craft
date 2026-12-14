"""Compare matched Shipping replays with one and two buffered query frames."""
import csv
import json
import math
from pathlib import Path
import shutil
from statistics import mean, median
import sys

from analyze import groups, read, require, write
from insights import replay

PHASES = dict(terrain=range(1,15), forest=range(15,20), flight=(20,21),
              teleport=(22,), return_home=(23,))


def metrics(phase, samples):
    frames = sorted(row["frame_ms"] for batch, _ in samples for row in batch)
    n = len(frames)
    slow = sum(x > 10 for x in frames)
    result = dict(phase=phase, frames=n, median_ms=median(frames),
                  p95_ms=frames[math.ceil(.95*n)-1], p99_ms=frames[math.ceil(.99*n)-1],
                  max_ms=frames[-1], over10=slow, over10_pct=100*slow/n,
                  over120hz_pct=100*sum(x > 1000/120 for x in frames)/n,
                  gpu_median_ms=median(row["gpu_ms"] for batch,_ in samples for row in batch))
    if phase == "terrain":
        for kind in ("fresh","history"):
            for key in ("adaptive_ms","total_ms","after_collision_ms","fence_ms"):
                result[kind+"_"+key] = mean(row[key] for _, edits in samples
                                            for row in edits if row["edit"] in groups[kind])
    if phase in ("teleport","return_home"):
        times = []
        for batch,_ in samples:
            start = next(i for i,r in enumerate(batch) if r["live_tiles"] == 0)
            finish = next(r for r in batch[start:] if r["live_tiles"] == 9)
            times.append(finish["elapsed_ms"] - batch[start]["elapsed_ms"])
        result["repopulate_ms"] = mean(times)
    return result


def summarize(base):
    with (base/"captures.csv").open(encoding="utf-8-sig") as f:
        captures = list(csv.DictReader(f))
    rounds = len(captures)//2
    compare_tiles = bool(captures and captures[0]["run"]=="Queried1")
    modes = ("Queried","Protected") if compare_tiles else ("One","Two")
    order = [f"{mode}{i}" for i in range(1,rounds+1)
             for mode in (modes if i%2 else modes[::-1])]
    require(rounds and [r["run"] for r in captures]==order, "Incomplete or unordered pairs")
    out = base/"results"
    out.mkdir(exist_ok=True)
    shutil.copy2(base/"binaries.txt",out)
    (out/"order.txt").write_text("\n".join(order)+"\n")
    runs, summary, pairs = [], [], []
    policy = None
    for mode in modes:
        depth = 2 if mode=="Two" else 1
        samples = {p:[] for p in PHASES}
        for cap in captures:
            name, path = cap["run"], Path(cap["directory"])
            if not name.startswith(mode):
                continue
            settings = json.loads((path/"occlusion.json").read_text())
            tile_queries = settings.pop("tileQueries",1)  # Initial captures always queried tiles
            if policy is None:
                policy = tile_queries
            expected = int(mode=="Queried") if compare_tiles else policy
            require(tile_queries==expected and settings ==
                    dict(frames=depth,holdReset=depth-1,queries=1,probe=0),name+" settings")
            with (path/"summary.csv").open(encoding="utf-8-sig") as f:
                require({r["height"] for r in csv.DictReader(f)}=={"1440"},name+" height")
            edits,_ = replay(path)
            transfers = read(path/"transfer.csv")
            require(len(transfers)==59 and sum(int(r["mask"]).bit_count() for r in transfers)==580
                    and all(r["status"]==r["host_mesh_bytes"]==r["validation_bytes"]==0
                            for r in transfers),name+" transfers")
            frames = read(path/"play.csv")
            for phase,steps in PHASES.items():
                batch = [r for r in frames if r["step"] in steps]
                require({r["step"] for r in batch}==set(steps),name+" "+phase)
                sample = batch, edits
                samples[phase].append(sample)
                runs.append(dict(run=name,**metrics(phase,[sample])))
            (out/name).mkdir(exist_ok=True)
            for p in [*path.glob("*.csv"), *path.glob("*.json")]:
                shutil.copy2(p,out/name)
        for phase,values in samples.items():
            summary.append(dict(mode=mode,**metrics(phase,values)))
    by_run = {(r["run"],r["phase"]):r for r in runs}
    for phase in PHASES:
        for i in range(1,rounds+1):
            one,two = [by_run[m+str(i),phase] for m in modes]
            pairs.append(dict(pair=i,phase=phase,**{k:two[k]-one[k] for k in one
                                                    if k.endswith(("_ms","_pct"))}))
    write(out/"runs.csv",runs)
    write(out/("protected_minus_queried.csv" if compare_tiles else "two_minus_one.csv"),pairs)
    write(out/"summary.csv",summary)


if __name__ == "__main__":
    summarize(Path(sys.argv[1]))

"""Match UE geometry GPU scopes to CPU D3D12 build batches in submission order."""
import csv
import math
import statistics
import sys
from pathlib import Path


def summarize(directory):
    with (directory / "events.csv").open(encoding="utf-8-sig", newline="") as source:
        events = list(csv.DictReader(source))

    def scopes(thread, name):
        return sorted((float(e["StartTime"]), float(e["EndTime"]), float(e["Duration"]) * 1000)
                      for e in events if e["ThreadName"] == thread and e["TimerName"] == name)

    with (directory / "startup-scopes.csv").open("w", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["name", "start_s", "end_s", "duration_ms"])
        first = scopes("GameThread", "FEngineLoop::Tick")[0]
        for name in ("FEngineLoop::Tick", "Slate_FlushFontCache", "FlushRenderingCommands"):
            for event in scopes("GameThread", name):
                if event[0] <= first[1]:
                    writer.writerow([name, *event])

    gpu = scopes("GPU0-Graphics0", "RayTracingGeometry")
    rhi = scopes("RHIThread", "RayTracingGeometry")
    builds = scopes("RHIThread", "BuildAccelerationStructure_BottomLevel")
    scene = scopes("GPU0-Graphics0", "RayTracingScene")
    if not builds or not gpu or not scene or len(gpu) != len(rhi):
        raise ValueError("Expected matching GPU and RHI geometry scopes and BLAS submissions")
    # Each RHI scope submits the corresponding graphics breadcrumb. CPU and
    # GPU clocks are asynchronous, so never compare their start times directly.
    groups = {"GPU geometry with BLAS": [], "GPU geometry without BLAS": [],
              "GPU scene": [s[2] for s in scene], "CPU BLAS batch": [s[2] for s in builds]}
    j = 0
    with (directory / "batches.csv").open("w", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["ordinal", "rhi_start_s", "gpu_start_s", "build_batches", "gpu_ms"])
        for i, ((start, end, _), (stamp, _, duration)) in enumerate(zip(rhi, gpu)):
            old = j
            while j < len(builds) and builds[j][0] < end:
                if builds[j][0] < start or builds[j][1] > end:
                    raise ValueError("BLAS batch outside a geometry scope")
                j += 1
            writer.writerow([i, start, stamp, j-old, round(duration, 7)])
            groups["GPU geometry with BLAS" if j > old else "GPU geometry without BLAS"].append(duration)
    if j != len(builds):
        raise ValueError("Unpaired BLAS batches")
    with (directory / "geometry.csv").open("w", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["scope", "count", "median_ms", "p95_ms", "worst_ms", "total_ms"])
        for name, samples in groups.items():
            samples.sort()
            n = len(samples)
            writer.writerow([name, n, round(statistics.median(samples), 7),
                             round(samples[math.ceil(.95*n)-1], 7), round(samples[-1], 7), round(sum(samples), 7)])


if __name__ == "__main__":
    summarize(Path(sys.argv[1]))

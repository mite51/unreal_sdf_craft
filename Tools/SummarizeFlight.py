"""Summarize timed flights separately from fixed-step lighting views."""
import csv
import math
import statistics
import sys
from pathlib import Path


def percentile(values, fraction):
    return sorted(values)[math.ceil(len(values) * fraction) - 1]


def summarize(path):
    with path.open(newline="") as file:
        rows = list(csv.DictReader(file))
    flags = (path.parent / "flags.txt").read_text()
    if "-SdfFlightViews" in flags or "-SdfHorizonViews" in flags:
        raise ValueError("Screenshot intervals are not timing data")
    if "-SdfSimulationProbe" in flags:
        rows = [r for r in rows if r["phase"] != "probe"]
    if len({r["radius"] for r in rows}) != 1 or rows[-1]["phase"] != "landed":
        raise ValueError(f"Incomplete or resized flight in {path}")
    for previous, current in zip(rows, rows[1:]):
        current["published"] = int(current["committed"]) - int(previous["committed"])
    # The renderer may still be catching up on the first ready frames.
    idle = statistics.median([float(r["frame_ms"]) for r in rows if r["phase"] == "idle"][-60:])
    flight = [r for r in rows if r["phase"] == "flight"]

    def cell(row, size):
        return tuple(math.floor(float(row[key]) / size) for key in ("x", "y"))

    # Each row measures the preceding tick. The residency flag is sampled
    # after that tick has processed the movement recorded in the row.
    crosses = {size: [i for i in range(1, len(flight))
                      if cell(flight[i], size) != cell(flight[i - 1], size)]
               for size in (16, 64)}
    if len(crosses[64]) < 8:
        raise ValueError(f"Missing tile crossings in {path}")
    near = {j for i in crosses[64] for j in range(i, i + 5)}
    # Count a new crossing before full readiness as an interrupted refill.
    # The ready flag covers the whole requested window, including physics.
    stops = crosses[64][1:] + [len(flight)]
    refill = []
    for start, stop in zip(crosses[64], stops):
        end = next((i for i in range(start, stop) if flight[i]["ready"] == "1"), None)
        if end is not None:
            refill.append(float(flight[end]["elapsed_ms"]) - float(flight[start - 1]["elapsed_ms"]))
    for phase in ("fill", "idle", "flight", "crossing", "recovery", "landed"):
        group = ([r for i, r in enumerate(flight) if i in near] if phase == "crossing"
                 else [r for r in rows if r["phase"] == phase])
        frames = [float(r["frame_ms"]) for r in group]
        gpu_frames = [float(r["gpu_ms"]) for r in group if float(r.get("gpu_ms", 0)) > 0]
        scale = 60000 / sum(frames)
        publications = [float(r["publish_ms"]) for r in group if r.get("published", 0)]
        yield dict(run=path.parent.name, cards=rows[-1]["cards"], radius=rows[-1]["radius"],
                   phase=phase, samples=len(frames), ms=round(sum(frames), 2),
                   median=round(statistics.median(frames), 3), p95=percentile(frames, .95),
                   p99=percentile(frames, .99), worst=max(frames),
                   over16_per_min=round(sum(x > 1000/60 for x in frames)*scale, 2),
                   over33_per_min=round(sum(x > 1000/30 for x in frames)*scale, 2),
                   spikes_per_min=round(sum(x > 2*idle for x in frames)*scale, 2),
                   publish_p95=percentile(publications, .95) if publications else "",
                   median_gpu_ms=round(statistics.median(gpu_frames), 3) if gpu_frames else "",
                   chunk_crossings=len(crosses[16]), tile_crossings=len(crosses[64]),
                   completed_refills=len(refill),
                   median_refill_ms=round(statistics.median(refill), 3) if refill else "",
                   new_tiles=sum(r.get("published", 0) for r in group))


if __name__ == "__main__":
    base = Path(sys.argv[1])
    results = [r for path in sorted(base.glob("*/flight.csv")) for r in summarize(path)]
    with (base / "summary.csv").open("w", newline="") as out:
        writer = csv.DictWriter(out, fieldnames=results[0])
        writer.writeheader()
        writer.writerows(results)
    for result in results:
        if result["phase"] in ("flight", "crossing"):
            print(result["run"], result["phase"], "median/p95/p99/worst",
                  *(result[k] for k in ("median", "p95", "p99", "worst")))

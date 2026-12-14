"""Verify a workshop save across processes and after eviction. No timing thresholds."""
import csv
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
from decimal import Decimal

VIEWS = ["Workshop", "Tunnel", "Bridge", "Watchtower", "Cove", "DryTunnel"]
# Saved PrefabsV1 owner key in source coordinates, followed by species, age and placement seed.
TREE = (45, 50, -314, 2, 1, 3736337876)
SURFACES = ("west", "east", "mine", "terrace_west", "terrace_east", "terrace", "arch", "shaft", "bridge",
            "tunnel", "torch_support", "dry_tunnel_roof", "dry_tunnel_floor", "bore_support")
KEYS = {f"{site}.{kind}" for site in SURFACES for kind in ("pick_m","collision_m","material","finish")}
KEYS.update(("bore.x","bore.y","bore.z","bore.channel","torch.x","torch.y","torch.z","torch.channel","shaft.sky","tree.damage",
             "neighbor.x","neighbor.y","cove.cells","bridge.cells","hour","paused"))


def require(ok, message):
    if not ok:
        raise ValueError(message)


def table(path):
    with path.open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f))


def read_probes(path):
    rows = table(path)
    values = {r["probe"]: (Decimal(r["value"]), Decimal(r["tolerance"])) for r in rows}
    require(len(rows) == len(KEYS) and values.keys() == KEYS,
            f"{path} incomplete probes {KEYS.symmetric_difference(values)}")
    limits = {"pick_m":"0.02", "collision_m":"0.03", "cells":"4", "hour":"0.001"}
    for key, (value, tolerance) in values.items():
        suffix = key.split(".")[-1]
        expected = "0.001" if key.startswith(("torch.", "bore.")) and suffix in {"x","y","z"} else limits.get(suffix,"0")
        require(value.is_finite() and tolerance == Decimal(expected), f"{path} invalid {key}")
    return values


def check_save(path):
    lines = path.read_text().splitlines()
    require(lines[:2] == ["MINECRAFTSDF 4","TREE_LAYOUT 3"], f"{path} expected prefab v4")
    i = next(i for i,r in enumerate(lines) if r.startswith("VOXELS "))
    cells = [list(map(int, r.split())) for r in lines[i+1:i+1+int(lines[i].split()[1])]]
    mined = [tuple(r[7:]) for r in cells if r[5] == 1]
    require(mined == [TREE], f"{path} expected mined tree {TREE}, found {mined}")
    require(sum(r[0] == 2 and r[2] == -307 and r[3] == 0 for r in cells) == 3,
            f"{path} expected three excavated cells at (2,-307)")
    require("LIGHTING 1 17.75 1 2" in lines, f"{path} expected two torches at paused dusk")
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_process(path):
    log = (path/"result.txt").read_text(encoding="utf-8-sig").splitlines()
    require(log[-1] == "PASS", f"{path} incomplete journey {log[-1]}")
    if path.name == "Create":
        require(sum(r.startswith("Grounded at") for r in log)==3, f"{path} expected three walks")
    else:
        require(any(r.startswith("Return to workshop") for r in log), f"{path} missing return")
    for name in VIEWS:
        png = path/(name+".png")
        with png.open("rb") as f:
            header = f.read(24)
        require(header[:8] == b"\x89PNG\r\n\x1a\n" and struct.unpack(">II",header[16:])==(1280,720),
                f"{png} expected a 720p view")
    edits = table(path/"edits.csv")
    require(edits and all(float(e["collision_faces"])>0 for e in edits), f"{path} missing collision")
    # Torch-only changes do not remesh. Check the terrain publication sequence.
    expected = [4,7,8,2,2,2,6,4,4,7,4,7,2,4,4,4,4,4,4] if path.name=="Create" else [10]
    require([int(e["action"]) for e in edits]==expected, f"{path} unexpected published edit sequence")
    return int(re.search(r"process (\d+)",log[0])[1])


def probe_location(slot, stage, key):
    phase = "Create" if stage == "fresh_repeat" else "Reload"
    name = key.split(".")[0]
    label = {"bore":"bore_support", "torch":"torch_support", "tree":"Damaged tree",
             "neighbor":"Intact neighbor", "cove":"Connected basins",
             "hour":"Dusk clock", "paused":"Dusk clock"}.get(name, name)
    lines = (slot/phase/"result.txt").read_text(encoding="utf-8-sig").splitlines()
    return next((line for line in lines if line.startswith(label+" at ")), label)


def verify(base, runs):
    results = []
    comparisons = []
    first = None
    for i in range(1,runs+1):
        slot = base/f"Run{i}"
        create, reload = slot/"Create", slot/"Reload"
        pids = [check_process(p) for p in (create,reload)]
        require(pids[0] != pids[1], f"{slot} expected process restart")
        digest = check_save(create/"forest-v4.sdf")
        before = read_probes(create/"saved.csv")
        if first is None:
            first = before
        stages = {"loaded": read_probes(reload/"loaded.csv"),
                  "returned": read_probes(reload/"returned.csv")}
        if i>1:
            stages["fresh_repeat"] = before
        for stage, values in stages.items():
            reference = first if stage=="fresh_repeat" else before
            for key, (expected, tolerance) in reference.items():
                actual, limit = values[key]
                ok = tolerance == limit and abs(actual-expected)<=tolerance
                comparisons.append([slot.name,stage,key,expected,actual,tolerance,ok])
        results.append(dict(run=i,processes=pids,sha256=digest,probes=len(before)))
    with (base/"comparison.csv").open("w",newline="") as f:
        out = csv.writer(f)
        out.writerow(["run","stage","probe","expected","actual","tolerance","pass"])
        out.writerows(comparisons)
    failures = [row for row in comparisons if not row[-1]]
    report = dict(passed=not failures, runs=results, comparisons=len(comparisons),
                  captures=len(results)*2*len(VIEWS), differences=len(failures))
    for run,stage,key,expected,actual,tolerance,_ in failures:
        where = probe_location(base/run, stage, key)
        print(f"{run} {stage} {where} | {key} expected {expected} +/- {tolerance}, got {actual}")
    images = table(base/"views.csv")
    expected_views = {(f"Run{i}",view) for i in range(1,runs+1) for view in VIEWS}
    require(len(images) == len(expected_views) and
            {(row["run"],row["view"]) for row in images} == expected_views, "Incomplete image comparison")
    (base/"summary.json").write_text(json.dumps(report,indent=2)+"\n")
    require(not failures,f"{len(failures)} failed probes in {base/'comparison.csv'}")
    payload = json.dumps(dict(summary=report,images=images,views=VIEWS)).replace("<",r"\u003c")
    page = Path(__file__).with_name("journey.html").read_text(encoding="utf-8")
    (base/"index.html").write_text(page.replace("__DATA__",payload),encoding="utf-8")
    print(json.dumps(report))


if __name__ == "__main__":
    verify(Path(sys.argv[1]),int(sys.argv[2]))

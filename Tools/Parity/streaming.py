"""Validate the streaming and rendering audit. Uses only the standard library."""
from pathlib import Path
import csv
import hashlib
import json
import sys


def require(ok, message):
    if not ok:
        raise ValueError(message)


def rows(path):
    with path.open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f))


def stress(folder):
    events = rows(folder/"events.csv")
    def select(kind):
        return [r for r in events if r["event"] == kind]

    returns = select("returned")
    require(len(returns) == 3 and all(r["live"] == "9" and r["staged"] == "0" for r in returns),
            f"{folder} missing complete return")
    for kind, expected in [("drop_edit",6), ("drop_stream",3), ("evict",30), ("edit",22)]:
        require(len(select(kind)) == expected, f"{folder} expected {expected} {kind} events")
    urgent = [(r["x"],r["y"]) for r in select("dispatch") if r["live"] == r["staged"] == "0"]
    require(urgent == [("-4","-5"),("-1","-5")]*3, f"{folder} center priority {urgent}")
    edits = rows(folder/"edits.csv")
    require([int(r["action"]) for r in edits] == [4,7,8,7,10]*3 and
            all(int(r["tiles"]) == 2 and int(r["collision_faces"]) > 0 for r in edits),
            f"{folder} expected 15 paired publications")
    batches = rows(folder/"transfer.csv")
    require(len(batches) == 69 and all(r["status"] == "0" for r in batches),
            f"{folder} missing tile transfers")
    if folder.name == "Host":
        require(all(r["mask"] == r["bytes"] == "0" for r in batches), f"{folder} unexpected shared buffers")
    else:
        require(all(int(r["mask"]) and r["host_mesh_bytes"] == "0" for r in batches),
                f"{folder} unexpected host mesh")
        if folder.name == "Direct":
            require(all(int(r["validation_bytes"]) > 0 for r in batches), f"{folder} missing CUDA validation")
        require(any(int(r["fence"]) > 1 for r in batches), f"{folder} missing slot reuse")
    return dict(returnMiB=[int(r["working_mib"]) for r in returns],
                evicted=len(select("evict")), staleEdits=len(select("drop_edit")),
                staleBuilds=len(select("drop_stream")), urgent=len(urgent), publications=len(edits),
                batches=len(batches), reused=sum(int(r["fence"]) > 1 for r in batches),
                save=hashlib.sha256((folder/"forest-v4.sdf").read_bytes()).hexdigest())


def render(folder):
    name=folder.name
    preset="Software" if name.startswith("Software") else "Raster" if name=="Raster" else "Hardware"
    info=json.loads((folder/"renderer.json").read_text(encoding="utf-8-sig"))
    require(info["mode"] == preset and info["tileQueries"] == 0 and
            info["queries"] == int(name != "Reference"), f"{name} unexpected renderer {info}")
    diagnostics={"HardwareScene":'r.Lumen.Visualize = "3"', "SoftwareScene":'r.Lumen.Visualize = "3"',
                 "HardwareReflections":'r.Lumen.Visualize = "4"', "SoftwareReflections":'r.Lumen.Visualize = "4"',
                 "NoShadows":'ShowFlag.DynamicShadows = "0"', "Velocity":'r.BufferVisualizationTarget = "Velocity"',
                 "SceneDepth":'r.BufferVisualizationTarget = "SceneDepth"'}
    if name in diagnostics:
        log=(folder/"run.log").read_text(encoding="utf-8-sig",errors="replace")
        require(diagnostics[name] in log, f"{name} expected {diagnostics[name]}")
        info["override"]=diagnostics[name]
    frames=rows(folder/"frames.csv")
    images={r["image"]:r for r in frames}
    if name=="Match":
        expected={"Cove","Bridge","Workshop","Tunnel","Watchtower","DryTunnel","Classic","Generated","Procedural"}
        require(all(r["lamps"]=="2" for r in frames), "Missing dusk torches")
    else:
        expected={site+step for site in ("Wall","Tree") for step in
                  ("Base","Cut","CutFirst","Undo","UndoFirst","Reload","ReloadFirst")}
        moves=[f"Move{i:02}" for i in range(0,33,4)]
        expected.update(moves)
        require(all(abs(float(images[m]["x"])-(22.2-13*i/8))<.001 for i,m in enumerate(moves)),
                f"{name} unexpected camera path")
        counts=[int(images["Tree"+k]["damaged"]) for k in ("Base","Cut","Undo","Reload")]
        require(counts==[counts[0],counts[0]+1]*2,f"{name} tree damage {counts}")
        if name in ("Hardware","Reference","Software","Raster"):
            require(bool(info["traceMeshes"]) == (preset=="Hardware"), f"{name} unexpected tracing")
            wet=[f"Water{i:02}" for i in range(0,81,10)]
            lamps=["Dusk","Lit","SupportGone","Restored","Dark"]
            expected.update(wet+lamps)
            require([int(images[i]["underwater"]) for i in wet]==[0]*3+[1]*3+[0]*3,
                    f"{name} incorrect water transitions")
            focus=[float(images[i]["focus_cm"]) for i in wet]
            require(all(images[i]["photo"]=="1" for i in wet) and abs(focus[4]-240)<40 and
                    all(a<=b for a,b in zip(focus[4:],focus[5:])) and focus[-1]>1100,
                    f"{name} unexpected focus {focus}")
            require([int(images[i]["lamps"]) for i in lamps]==[0,1,0,1,0] and
                    all(images[i]["underwater"]==images[i]["photo"]=="0" for i in lamps),
                    f"{name} leaked light, water or focus mode")
    require(len(frames)==len(expected) and set(images)==expected,f"{name} missing poses {expected-set(images)}")
    for view in expected:
        with (folder/(view+".png")).open("rb") as f:
            header=f.read(24)
        require(header.startswith(b"\x89PNG\r\n\x1a\n") and header[16:24]==b"\0\0\x05\0\0\0\x02\xd0",
                f"{name}/{view} expected 1280 x 720")
    return dict(info,images=len(images))


def viewer(base, result):
    files=[f.relative_to(base).with_suffix("").as_posix() for f in sorted(base.rglob("*.png"))]
    if not files:
        return
    links={"Direct/events.csv":"Streaming events", "Direct/result.txt":"Collision and teardown",
           "Hardware/frames.csv":"Camera samples", "visibility.csv":"Visibility replay",
           "Before/deltas.csv":"Before the seam fix"}
    html=Path(__file__).with_name("streaming.html").read_text(encoding="utf-8")
    html=html.replace("__LINKS__", "".join(f'<a href="{f}">{label}</a>' for f,label in links.items() if (base/f).exists()))
    html=html.replace("__AVAILABLE__",json.dumps(files).replace("<",r"\u003c"))
    html=html.replace("__REPORT__",json.dumps(result).replace("<",r"\u003c"))
    (base/"index.html").write_text(html,encoding="utf-8")


def verify(base, cases):
    result={}
    require(cases, "No streaming cases provided")
    for name in cases:
        folder=base/name
        log=(folder/"result.txt").read_text(encoding="utf-8-sig")
        require(log.splitlines()[-1]=="PASS",f"{folder} incomplete")
        if name in ("Direct","Host","Recovery"):
            require(log.count("still referenced 0")==3 and "drained worker=1 queued=1" in log,
                    f"{folder} incomplete teardown or retired data still held")
            result[name]=stress(folder)
        else:
            result[name]=render(folder)
    if "Host" in result:
        require(len({result[n]["save"] for n in ("Direct","Host","Recovery")})==1,
                "Direct, host and recovery saves differ")
    if "Hardware" in result:
        slot=base/"Match/forest-v4.sdf"
        fixture=Path(__file__).parent/"fixtures/workshop-v4.sdf"
        require(slot.read_bytes()==fixture.read_bytes(), "Replaying source views changed the slot")
        if (base/"Source").exists():
            require((base/"Source/forest-v4.sdf").read_bytes()==fixture.read_bytes(), "Vulkan slot differs")
            for frame in rows(base/"Match/frames.csv"):
                file=base/"Source"/(frame["image"]+".png")
                require(file.is_file() and file.stat().st_size>1024, f"Missing reference {file}")
    if any("images" in r for r in result.values()):
        check_views(base,result)
    (base/"summary.json").write_text(json.dumps(result,indent=2)+"\n")
    viewer(base,result)
    print(f"{len(result)} cases passed with {sum(r.get('images',0) for r in result.values())} captures")


def check_views(base, result):
    deltas=rows(base/"deltas.csv")
    for name, info in result.items():
        if "images" not in info or name=="Match":
            continue
        d={(r["before"],r["after"],r["region"]):r for r in deltas if r["mode"]==r["control"]==name}
        def change(a,b,region):
            return float(d[a,b,region]["mae"])
        require(int(d["Move00","Move16","Frame"]["changed"])>10000,f"{name} missing camera motion")
        if name=="Velocity":
            for site, region in [("Tree","Crown"),("Wall","Pier")]:
                for step in ("Cut","Undo","Reload"):
                    require(change(site+step+"First",site+step,region)<2 and
                            change(site+("Cut" if step=="Reload" else "Base"),site+step,region)<1,f"unexpected velocity on {site}{step}")
            continue
        for site,region in [("Tree","Crown"),("Wall","Pier")]:
            cut=change(site+"Base",site+"Cut",region)
            undo=change(site+"Base",site+"Undo",region)
            reload=change(site+"Cut",site+"Reload",region)
            if name=="SceneDepth":
                require(cut>0 and max(undo,reload)<.01,f"{site} depth did not restore")
            elif site=="Wall":
                require(cut>30 and max(undo,reload)<cut/3,f"{name} stale pier after cut, undo or load")
            else:
                require(cut>1,f"{name} missing crown update")
        if name.endswith(("Scene","Reflections")):
            for pair in [("TreeBase","TreeCut"),("TreeUndo","TreeReload")]:
                r=d[pair+("Frame",)]
                require(max(int(r["skyBefore"]),int(r["skyAfter"]))<32,
                        f"{name} sky showing through ground in {pair}")
        if name in ("Hardware","Software","Raster","Reference"):
            lit=change("Dusk","Lit","Frame")
            require(lit>3 and max(change("Dusk","Dark","Frame"),change("Lit","Restored","Frame"))<lit/3,
                    f"{name} torch light failed to restore")
    if "Hardware" in result:
        for control in ("NoTrees","NoShadows"):
            if control in result:
                checks=[r for r in deltas if r["mode"]==control and r["control"]=="Hardware"]
                require(len(checks)==9 and all(int(r["over32"])>1000 for r in checks),
                        f"{control} missing shadow response")
        path=[r for r in deltas if r["mode"]=="Hardware" and r["control"]=="Reference" and r["before"].startswith("Move")]
        require(len(path)==9 and all(int(r["peak"])<800 for r in path),
                "Inspect large occlusion differences along the camera path")


if __name__=="__main__":
    verify(Path(sys.argv[1]),sys.argv[2:])

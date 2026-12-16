# Chunk streaming stalls

December 15, 2026 · Baseline checkout `aa56e79`

## Implemented changes

The game now uses 64 [Lumen surface cache captures per frame](Config/DefaultEngine.ini#L30). The limit affects how quickly indirect lighting catches up. Material detail, terrain geometry and the collision mesh are unchanged. The previous budget was 300. A pilot at radius 4 yielded flight p95 times of 10.76, 8.78 and 8.30 ms at 300, 128 and 64 respectively. All three still had slow boundary frames.

The flight trace put the longest pauses at tile eviction. The [streamer](Plugins/SdfTerrain/Source/SdfTerrain/TerrainStream.cpp) now groups terrain components by tile and spreads distant edge removal across frames at radii of two and up. An outgoing tile keeps its full mesh and collision while it awaits removal, so a reversal can reuse it. Only one extra outer ring is eligible. Resizes, jumps outside the resident area and pending edits bypass this delay. Readiness includes outstanding removals.

Ordinary play publishes one collision-ready streaming tile per tick with the player's tile first. A backlog of three staged tiles pauses neighbor dispatch. Edits still swap every related chunk together. [Forest instances](Plugins/SdfTerrain/Source/SdfTerrain/Forest.cpp) count the tiles sharing each site. [Local light propagation](Plugins/SdfTerrain/Source/SdfTerrain/LightBricks.h) visits the changed bricks and neighbors. [Atlas uploads](Plugins/SdfTerrain/Source/SdfTerrain/HillsideLight.cpp) cover changed or newly exposed pages and lamp components persist while their visible set stays the same.

### Moving flight results

The [flight benchmark](Plugins/SdfTerrain/Source/SdfTerrain/FlightBench.inl) starts from the settled workshop camera, moves the flying pawn to the start of the route, then follows a 13.6 s path at 15 and 45 m/s. It crosses 42 chunk boundaries and 11 tile boundaries after the initial repositioning, returns over the cove, waits for recovery, then lands and walks across x=0 with collision enabled. Timing runs use elapsed wall time. The flight figures include the initial repositioning. The crossing subset covers the first five ticks after each of the 11 tile transitions, counting overlapping windows once.

These are individual runs of the local packaged Development build at 1280×720 on the same machine as the stationary test. The control uses the original streamer with the benchmark added and the original 300-card budget. The updated runs use all changes. Counts vary because the game can complete different amounts of work before the route reverses.

| Radius and build | Newly published tiles in flight | Flight p95, ms | Flight p99, ms | Worst flight, ms | Crossing p95, ms | Median full refill, ms |
|---|---:|---:|---:|---:|---:|---:|
| 4 original | 100 | 10.76 | 13.70 | 18.31 | 17.64 | 174 |
| 4 updated | 101 | 8.99 | 10.91 | 14.37 | 11.09 | 165 |
| 12 original | 264 | 34.46 | 69.88 | 76.94 | 73.91 | 648 |
| 12 updated | 275 | 14.85 | 17.10 | 19.39 | 16.59 | 468 |

Refill measures time from the boundary until the full square is collision-ready. At radius 4, 10 of 11 refills finished before another crossing or the end of flight. At radius 12, 9 of 11 did. Interrupted refills are excluded. These results do not cover all possible camera paths. The updated radius-12 run still had a 47.15 ms frame during initial population. The 25% flight p95 goal was met at radius 12 and missed at radius 4.

In separate radius-12 Development traces, both at 64 cards, the mean game-thread cost of removing terrain on the 12 initial crossing frames fell from 42.00 to 0.33 ms. The rest of the retirement work now spans subsequent ticks. Light refresh on those frames fell from 12.69 to 2.83 ms. Mean physics state creation per frame with component registration fell from 3.49 to 0.46 ms. The 12 slowest flight ticks in the first trace were all eviction ticks. None of those ticks registered a new chunk. There was no evidence to justify replacing the adaptive CUDA readback path for this issue.

### Shipping results

Four alternating pairs at 2560×1440 and radius 12 used the same optimized Shipping binary on the RTX 4090. The only change between runs was the Lumen budget. That isolates the effect of spreading lighting across frames. Each run covered the same 13.6 seconds of flight. The table shows medians of per-run statistics except for the total count and the maximum.

| Measurement | 300 cards | 64 cards |
|---|---:|---:|
| Median flight frame, ms | 8.32 | 9.20 |
| Flight p95, ms | 33.67 | 13.69 |
| Flight p99, ms | 40.62 | 16.28 |
| Worst flight frame across four runs, ms | 52.42 | 20.47 |
| Total flight frames above 33.33 ms | 204 | 0 |
| Tile crossing p95, ms | 36.12 | 14.75 |
| Recovery p95, ms | 28.30 | 13.39 |
| Full refill after a crossing, ms | 667 | 459 |
| Initial fill, s | 12.20 | 10.96 |
| Stationary lead-in median, ms | 6.80 | 7.04 |

The lower budget raised the median flight frame time by about 0.88 ms while cutting flight p95 by 59%. Over the same total flight time the game recorded 5,798 ticks at 64 and 3,851 at 300, averaging 106.5 and 70.8 ticks per second respectively. Frames over twice the local idle median fell from 1,601 to 320 per minute. The shorter initial fill and recovery argue against merely shifting the pauses to the end. These are tick intervals on one machine. The flight maximum excludes startup, recovery, landing and walking.

In a separate 4K radius-4 Shipping pair, reducing the budget took flight p95 from 12.02 to 9.84 ms. At the default radius of 1 at 720p, p95 changed from 3.74 to 3.81 ms and the maximum rose from 7.06 to 8.49 ms. The small-window run showed no clear benefit. Each of these checks used one pair. They cannot establish a consistent ranking.

The [per-run data](Measurements/Flight/summary.csv) includes the original and updated Development runs and the three Shipping workloads. The numeric suffix in the build column is the requested output height. Capture IDs locate the raw data under `Saved/Flight`. A crossing is part of flight, so those intervals must not be added again. The refill columns refer to the full route. Frame thresholds use 1000/60 and 1000/30 ms, and spikes use twice the median of the last 60 stationary lead-in ticks.

### Lighting review

Both visual runs use the updated streamer. At each hour the 300 and 64 budgets follow the same fixed camera steps, independently of the timing runs. Each comparison covers 35 pairs at radius 4, including turns, tree crowns, shaded ground, water, the bridge and the stationary return. At noon the median mean absolute RGB difference was 1.40 on a 0–255 scale and the largest absolute change in whole-frame mean brightness was 1.00. At 17.75 the corresponding differences were 0.41 and 0.45. The largest local changes included moving water highlights and foliage edges. Inspection of the sampled views showed no clear loss of indirect lighting. Isolated transient changes between captures remain possible. The route passes through dark foliage near the cove at dusk in both runs.

Run the following from the repository root after packaging. A zero in the card list leaves the project setting in effect. Each run writes its settings and measurements to a fresh directory in `Saved/Flight`. Screenshot runs produce `deltas.csv` when a 300-card reference is present.

```powershell
./Tools/TestFlight.ps1 -Radius 12 -Cards 0 -Trace
./Tools/TestFlight.ps1 -Radius 4 -Cards 300,0 -Views
./Tools/TestFlight.ps1 -Radius 4 -Cards 300,0 -Views -Hour 17.75
./Tools/TestFlight.ps1 -Configuration Shipping -Height 1440 -Radius 12 -Cards 300,0 -Rounds 4
```

Local Development control captures are in `Saved/Flight/20261215-123938-277` and `20261215-124043-758`. Updated timings are in `20261215-124414-562` and `20261215-124317-655`. The traces are in `20261215-123737-416` and `20261215-124436-794`. The local [lighting comparison](Saved/Flight/LightingComparison.html) reads the screenshots in `20261215-124511-937` and `20261215-124553-745`. These paths are ignored by Git.

### Correctness checks

The rebuilt native `StreamingTileParity` test compared incremental lighting with a full refill after terrain and torch changes. Development passed live radius changes (9 → 81 → 25 → 81 tiles), direct transfer, host fallback, recovery and a two-process journey with all 144 save comparisons matching. Shipping passed the edit replay with collision checks, eight release cases with 157 captures, and lighting checks for hardware Lumen, software Lumen and raster. The paired flight images use hardware Lumen.

## Original stationary investigation

I used a large stationary fill to separate generation from camera movement, tile removal and edits. This reproduces a sustained slowdown. A seam crossing can also have a separate one-frame stall.

The previous local `Jump12Keys` capture expanded the radius from 1 to 12. Median tick time grew from 9.39 ms with 9–80 tiles resident to 19.65 ms with 441–624, then fell to 7.51 ms over the final 600 samples. A fresh Development trace of a radius-12 start showed where time grew.

| Median duration, ms | Early fill | Late fill | Settled |
|---|---:|---:|---:|
| GPU graphics frame | 10.50 | 22.75 | 8.94 |
| GPU Lumen mesh card captures | 0.88 | 13.95 | 0.84 |
| Render thread waiting for visibility tasks | <0.01 | 8.57 | 1.58 |
| Game thread publishing one tile | 2.87 | 8.37 | — |
| Creating physics state within that publication | 0.52 | 3.13 | — |

Lumen captures material and lighting information for surfaces as they enter the scene. Late in this run, the GPU spent most of a typical graphics frame capturing mesh cards. The trace also showed workers waiting for GPU occlusion query results while the render thread waited on visibility tasks. These waits can overlap the GPU work. The rows are inclusive and cannot be added.

The trace windows were 2.85–3.50, 14.00–15.30 and 18.00–18.50 seconds from trace start. Excluding the first and last scope per window left 57, 55 and 56 graphics frames. GPU capture time is the union of `MeshCardCapture` intervals per graphics frame. The publication sample uses 33 early and 32 late `Sdf_Publish` scopes with 32 `SdfTileComponent` events each, the signature of a single 16-chunk tile in this trace. A separate check using the next tick's resident count across the wider 9–80 and 441–624 bands gave 2.80 and 7.93 ms for single-tile publication.

## Controlled lighting test

I ran the local packaged Development game with the normal settings and with one process-only change, `-DPCVars=r.LumenScene.SurfaceCache.CardCapturesPerFrame=64`. The local UE 5.9 source initializes this limit to 300. The log confirmed the override. No project settings, collision behavior or game code changed.

Each pair of numbers gives round 1 / round 2. All eight runs reached 625 tiles with 13,031 trees. The 95th percentile of frame time during generation fell by 40–43% across the four comparisons. Readiness came slightly sooner each time.

| Requested size | Card budget | Fill median, ms | Fill p95, ms | Fill p99, ms | Worst fill, ms | Fill frames >33.33 ms | Ready, s |
|---|---|---:|---:|---:|---:|---:|---:|
| 720p | Default | 14.48 / 15.37 | 27.09 / 26.95 | 33.07 / 32.91 | 43.53 / 46.15 | 6 / 6 | 12.96 / 13.58 |
| 720p | 64 | 10.14 / 10.28 | 16.23 / 15.43 | 19.44 / 19.09 | 29.73 / 30.17 | 0 / 0 | 12.33 / 12.39 |
| 4K | Default | 17.09 / 16.95 | 30.21 / 29.36 | 36.11 / 36.72 | 45.73 / 42.70 | 19 / 13 | 14.16 / 13.27 |
| 4K | 64 | 12.69 / 11.86 | 17.77 / 17.68 | 23.21 / 21.62 | 57.88 / 31.78 | 1 / 0 | 13.99 / 12.89 |

Across the four default runs there were 44 fill intervals over 33.33 ms, compared with one at 64. That remaining 57.88 ms hitch occurred at 31 resident tiles in the first 4K test. It exceeded the worst control frame and is unattributed. Capture a short trace around similar spikes before claiming a fix. In the 119 intervals immediately after readiness, the default runs had eight more frames over 33.33 ms in total, the limited runs had zero, and neither group crossed that threshold in the final 600 intervals. This leaves lighting quality and recovery during motion open.

**Protocol.** Use the same executable and native DLL, fresh isolated user directories, D3D12 hardware Lumen, frozen workshop view, VSync off and no tracing or screenshots. The machine was an i9-12900K and RTX 4090 with driver 621.40. Run default, 64, 64, default at each requested resolution. Use the [distance test](Tools/TestDistance.ps1) as a starting point. For these runs I invoked the packaged `SdfCraft/Binaries/Win64/SdfCraft.exe` directly with the following arguments, substituting a fresh absolute directory and the requested dimensions.

```text
-d3d12 -windowed -ForceRes -unattended -nosound -nosplash -NoVSync -ResX=1280 -ResY=720 -SdfFreeze -SdfRadius=12 -UserDir="<dir>/Profile" -SdfDistanceCapture="<dir>" -abslog="<dir>/run.log"
```

For each `distance.csv`, begin with the interval **after** the first sample with at least nine resident tiles. End with the first ready sample at 625 tiles. Use nearest-rank percentiles of `frame_ms`. Ready time is `elapsed_ms` from terrain initialization, including the starting tiles. Inspect the next 119 intervals and the final 600 separately to catch delayed work. The CSV measures wall time between game ticks. It does not measure display presentation or prove that indirect lighting has converged.

Local evidence is under `Saved/Distance/` in `Hitch-20261215-105811-420`, `Budget-20261215-105932-274` and `Budget4K-20261215-110113-031`. These ignored directories contain flags, binary hashes, logs and per-frame data. The first also holds the Insights trace and window exports. For a separate diagnostic run add `-trace=cpu,gpu,frame,bookmark -tracefile="<dir>/Replay.utrace"`. Use [TraceEdits.ps1](Tools/TraceEdits.ps1) with `-Launch` for the broad scopes, then export the detailed windows in Insights.

## Where collision fits

- [SdfBuildParts](Native/Tile.cpp#L468) builds ordinary chunk meshes on the CPU. [Geometry.cu](Native/Geometry.cu#L266) can also generate their render geometry on CUDA, with a four-byte validation read and a stream wait. Time that wait separately. Ordinary collision already has CPU vertices.
- Adaptive SDF chunks take another path. [Clip.cu](Native/Clip.cu#L112) copies clipped geometry to the worker. [Conversion](Plugins/SdfTerrain/Source/SdfTerrain/TerrainStream.cpp#L289) also uses the triangles for water, lighting and Lumen. The [earlier asynchronous readback experiment](MEASUREMENTS.md#asynchronous-refinement-progress-and-readback) tested partial rebuilds and left full-tile copies synchronous. Its edit results cannot settle the streaming question.
- [Collision cooking](Plugins/SdfTerrain/Source/SdfTerrain/SdfCollision.cpp#L83) runs asynchronously. Most ordinary chunks use the engine's async path, so counting only `Sdf_ChaosCook` misses them. After cooking, [publication](Plugins/SdfTerrain/Source/SdfTerrain/TerrainStream.cpp#L1767) registers up to 16 components per tile, installs physics, updates trees and refreshes water and lighting. Physics registration is a measured cost. A worker blocked on a copy can delay readiness without blocking the game thread.

## Original investigation plan

1. **Reproduce movement without capture artifacts.** Add a timing-only route to the [distance capture](Plugins/SdfTerrain/Source/SdfTerrain/TerrainStream.cpp#L1231). It currently locks player input, and the existing motion test selects a separate path. Script a time-based path with a stationary lead-in, walking, 15 and 45 m/s flight, straight and diagonal 64 m crossings, reversal and landing. Include negative coordinates and a previously edited area. Mark the 16 m chunk boundaries separately. Compare fresh and already resident sections at radii 1, 4 and 12 where memory allows. Log the actual radius and reject pairs that shrink. Keep screenshots in a separate replay.
2. **Find the highest lighting budget that stays smooth.** Compare default, 128 and 64 on the same route. Measure GPU capture time, p95 and p99 frame times, time from boundary to usable terrain and time for lighting to settle after stopping. Check approaching terrain, tree canopies, cave entrances, water, torch changes and fast turns for black patches, lag or popping. If a fixed limit visibly delays lighting, test a temporary streaming limit with gradual recovery and measure the entire recovery period. Preserve user overrides. Use software Lumen and raster as controls.
3. **Isolate the remaining CPU spikes.** In [TerrainStream.cpp](Plugins/SdfTerrain/Source/SdfTerrain/TerrainStream.cpp#L1538), record tile ID, revision, frame and timestamps for eviction, mesh completion, cook submission, callback, polling, registration, forest, water and lighting. Separate single and double publications. Trace [light updates](Plugins/SdfTerrain/Source/SdfTerrain/HillsideLight.cpp#L119) because streaming can recreate lamp components and [scan all live bricks](Plugins/SdfTerrain/Source/SdfTerrain/LightBricks.h) for a local change. Compare a crossing with a stationary fill at the same residency. If eviction dominates, retire distant resources in bounded batches while removing stale collision promptly.
4. **Test one CPU change at a time.** Try a one-tile publication limit for independent neighbors, retaining center priority and bounding the ready queue and outstanding transfer slots. Use `-SdfSingleTile` separately to test dispatch pressure. A single late publication already costs about 8 ms, so a tile limit alone cannot guarantee a high frame rate. If lighting dominates residual time, update only dirty bricks and changed lamps. If physics registration dominates, profile the body setup and owner-component work, then test grouped static collision for distant tiles with exact per-chunk replacement near edits. Preserve edit atomicity and never expose walkable ground before its matching collision is ready.
5. **Reopen readback only with matching evidence.** Record ordinary versus adaptive counts, actual device-to-host bytes, GPU copy duration, worker wait, transfer fallback and time to collision and rendering per tile. Compare ordinary travel with adaptive revisits. Use `-SdfHostMesh` to isolate the direct render path, which also changes uploads. For a confirmed adaptive bottleneck, prototype position/index-only readback and validate every CPU consumer, buffer lifetime and fallback. Avoid delaying physics on the player's route.

## Proposed acceptance criteria

Run at least four alternating pairs of untraced Shipping tests per workload for the finalist. Compare each pair at identical settings and route speed. Report p95, p99, worst frame, frames over 16.67 and 33.33 ms per minute, and frames over twice the local settled median. Separate startup, crossing, sustained generation, recovery and idle. Check the worst frames in a separate Development trace.

Target at least 25% lower streaming p95 and half as many spikes over twice the settled median on affected routes. Allow at most 5% slower terrain readiness and settled median. Reject a change that shifts stalls into recovery, creates lighting artifacts, grows the queue without bound or misses a landing. Check collision traces across seams, targeting, undo/redo, rapid reversals, teleport and save/reload using [streaming](Tools/TestStreaming.ps1), [journey](Tools/TestJourney.ps1), [edits](Tools/TestEdits.ps1) and [lighting](Tools/TestLighting.ps1) checks.

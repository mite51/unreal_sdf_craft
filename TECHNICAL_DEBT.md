# Technical debt and deferred investigations

The [remaining plan](REMAINING_PLAN.md) sets the delivery order. Revisit these topics when a gameplay failure or a matched performance trace warrants the work. Archived timings describe the builds that produced them.

## First-scene rendering stalls and startup frame pacing

**Resume here.** Keep early material pipeline requests and spawn collision preparation enabled for now. Both helped get the first terrain on screen sooner in the measured Lumen runs. The second and third ticks can still stall. Track the highest tick as well as the first observed swapchain fence. The fence measures renderer progress and does not give physical display time.

### What changed

The [first-frame comparison](MEASUREMENTS.md#first-frame-preparation-and-startup-latency) used four fresh UE user profiles per mode on the RTX 4090. The OS and graphics driver retained their caches. All seven tree pipeline tasks moved from 16–24 ms after the first frame sample to about 308 ms before it. Both requested material events completed before the first terrain tick on all 12 combined starts.

| 1440p hardware Lumen, median ms | Previous | Prefetched collision | Collision and early pipelines |
|---|---:|---:|---:|
| Process launch to first fence | 1821 | 1773 | 1728 |
| Streaming start to first fence | 113.3 | 95.8 | 79.5 |
| Longest tick per launch | 27.8 | 30.6 | 36.8 |

All four Lumen pairs had a larger peak tick with both changes. The [usual-profile repeats](Measurements/FirstFrame/repeat.csv) also showed a higher median peak, from 22.0 to 30.8 ms. The combined Development trace included 36.7 ms of game-thread render synchronization inside a 39.1 ms tick. Another 45 graphics and 40 compute pipeline creation scopes started after the first sample. Those scopes overlap. The [previous 172 ms Shipping hitch](Measurements/Steady/hitches/Enhanced-1440-1.csv) remains unattributed.

### Next experiment

1. Repeat the [startup protocol](Tools/Parity/PERFORMANCE.md#first-frame-preparation) with the same build, camera, lighting and resolution. Keep the previous, collision-only and combined settings. Add a pipeline-only control with `-SdfNoLaunchCook` to isolate interaction between early publication and rendering.
2. Use the [trace exports](Measurements/FirstFrame/raw.zip) to align the first publication with the game, render and RHI thread waits. Capture the remaining pipeline misses with their parent passes, especially sky capture, volumetric clouds and first-scene lighting. Identify the task that releases each long wait before changing a setting.
3. Compare complete launch time, first fence, worst tick, ticks over 16.7 and 33.3 ms, and first visible forest coverage. Keep first-use results separate from repeats. Measure truly cold driver caches on an isolated install. Leave shared caches intact.
4. Retain a change only if untraced Shipping repeats reduce the stalls without moving the delay into setup, dropping scene content or delaying collision. Recheck hardware Lumen, software Lumen and raster. Repeat the camera and save journeys if publication timing changes.

## Remaining performance gaps

- **Rendering and flight.** [The paired rendering tests](MEASUREMENTS.md#steady-rendering-and-forest-arrival) improved steady GPU time in all eight pairs. The second 1080p Lumen flight slowed from 4.32 to 4.68 ms. Repeat over longer routes and compare the daylight sweep with and without Insights. Separate base pass, cloud shadows, screen probes, deferred lighting and frame waits. The reference renderer has a different lighting workload.
- **Forest arrival.** Full visible coverage improved. The [launch runs](Measurements/FirstFrame/launch.csv) still took about 46 ms to first trees and 133 ms to half coverage. Repeat against the pinned Vulkan build with the same view and coverage. Compare submission and fence endpoints explicitly. Check the three host fallbacks in 84 combined forest tile transfers before increasing buffer capacity.
- **Hardware coverage.** The main performance evidence is from one RTX 4090. Check lower VRAM, single-worker fallback, CUDA compute on a different adapter, and software Lumen on another machine. Record driver, resolution, lighting and available memory with each run.

## Release and maintenance

- **Clean checkout.** Reproduce both packaged configurations from a new checkout, including the native DLL, without reusing local build products. Follow [phase 4](REMAINING_PLAN.md#4-verify-release-from-a-clean-checkout). Distinguish dependencies for play, regeneration of named assets and comparisons against the sibling Vulkan project.
- **Imports and redistribution.** Verify the [pinned native import](Tools/VerifyReference.py) when updating it. Record provenance and redistribution terms for the imported code, generated atlases, supplied TestWater assets and runtime dependencies before distributing a package. Keep the comparison project and its save independent.
- **Controls and saves.** Replay coverage drives commands directly. Check physical keyboard and mouse controls, focus, photo capture, HUD restoration, walking and landing after rapid changes. Exercise interrupted saves, legacy v3 and v4 histories and incompatible layouts with isolated slots.
- **Benchmark maintenance.** Keep new raw traces and repeated timing captures in `Saved`. Publish summaries, reproduction commands, selected views and the inputs needed by linked reports. Existing captures can include local paths. Review those and the size of archived evidence before sharing the repository externally.

## Asynchronous readback for collision and terrain data

**Decision — retire the optional implementation.** Continue using the existing worker-side blocking copies and asynchronous Chaos cooking. The experiment changed when the CPU waited for the same data. No reliable end-to-end improvement was demonstrated.

### What the CPU still uses

- [Refinement](Native/RuntimeRefine.inl) reads a small progress record at checkpoints to stop, grow the working grid or pace further work. Counts also size extraction and export work. Even a tiny transfer can wait behind several kernels.
- [Adaptive clipping](Native/Clip.cu) returns the count header, vertices and indices to CPU memory. [Unreal conversion](Plugins/SdfTerrain/Source/SdfTerrain/TerrainStream.cpp) derives bounds, winding and welded collision faces. Those faces also feed water crossings, cave lighting and the Lumen distance field. The host mesh supports fallback. The remesh history currently relies on completion of the copy before reuse.
- The render path already passes clipped geometry through shared CUDA and D3D12 buffers. Zero host mesh **uploads** in the transfer log can coexist with substantial GPU-to-CPU **readback**. The renderer's on-device copy is separate.

### Evidence

The [six paired Shipping runs](Measurements/Readback/summary.csv) on the RTX 4090 at 1440p covered 36 fresh edits per mode. Mean collision readiness changed from 78.95 to 78.55 ms and dispatch to observed swapchain fence from 96.08 to 95.59 ms. The 0.49 ms average difference was small relative to the pair range of 7.46 ms faster to 8.23 ms slower. Frame p99 went from 10.45 to 10.23 ms. The worst asynchronous frame was 45.60 ms and its cause was unresolved.

A separate [CUDA trace](Measurements/Readback/trace.csv) counted 111,779,628 bytes across 39 blocking clip copies. Aggregate GPU copy time dropped from 28.08 to 10.83 ms in the asynchronous trace. The CPU still waited for geometry before publication. Those totals span multiple jobs and workers. They cannot be subtracted from one edit. The [Insights comparison](MEASUREMENTS.md#diagnostic-comparisons) also failed to reproduce the traced latency gain in untraced controls.

The retired path used two progress slots and up to 8 MiB of pinned memory per worker for partial rebuilds. A broader experiment had one unexplained failed landing. Record player position, movement mode and collision revision in any repeat. The current code keeps packed input uploads, CUDA Graph submission, direct rendering, spill buffers for rapid undo, synchronous progress checks and collision publication as one revision. Historical benchmark data and offline analysis remain available.

### If reopened

1. Measure a diagnostic build with the CPU geometry branch bypassed to estimate the upper bound. Keep that build out of gameplay comparisons. Measure GPU copy time, worker waits, conversion, cooking, publication and fence observation separately.
2. Try a compact collision-only output with positions and indices, or independent local collision evaluated from the same ordered SDF and voxel edits. Compare against the rendered surface at seams, thin walls, shafts, steep slopes and tree cuts. Check targeting, landing and rapid undo through streaming and reload.
3. Account for water, lighting, bounds, fallback and history synchronization before dropping the full copy. Replace implicit completion with an explicit dependency. Keep the old render and collision revision active until the replacement is safe.
4. Require repeatable end-to-end gains on matched workloads with stable tail frames and unchanged gameplay before adopting a replacement.

## Streaming memory over long sessions

[Repeated returns](MEASUREMENTS.md#streaming-and-rendering-checks) showed that dead terrain components retained mesh data until garbage collection. The game now drops those references after unregistering completed components. The test checks weak references after a render flush. In three returns all 540 retired meshes per process expired, while working sets still increased. This short test cannot distinguish allocator caching, pending UObject or Chaos collection and retained resources. Keep the test-only flush out of normal play.

The [nine-return Development run](MEASUREMENTS.md#nine-returns-and-natural-garbage-collection) showed a rise of about 1,472 UObject slots and 200–220 MiB per return between collections. Both natural collections reduced the working set and live slot counts. The final process working set was 110 MiB below the first return. GPU memory samples at returns ranged from 4,022 to 4,062 MiB. Repeat across more collections before drawing a long-term conclusion. If the post-collection minimum continues to rise, inspect allocation owners and rerun the negative-seam stress case before changing lifetimes.

## Other deferred work

| Topic | Current evidence and follow-up |
|---|---|
| Terrain occlusion | [The camera replay](Measurements/Occlusion/Visibility/index.html) exposed holes with both query depths. Keep terrain queries skipped, other objects queried and one frame buffered. Two frames also delayed a shrub. If hidden geometry is expensive, try conservative bounds and rerun the same motion sequence against queries off. |
| Edit latency | [Insights](Measurements/Occlusion/Insights/index.html) separates worker conversion, pickup, publication and observed fence delay. The last tile has less opportunity to overlap work. Measure which stage limits the player-visible edit before changing scheduling. |
| Ordinary tile residency | [Direct transfer](MEASUREMENTS.md#cuda-to-d3d12-terrain-transfer) still uses an on-device copy and retains CPU geometry. Evaluate a fully resident 64-block mesher only if the matched streaming run attributes a material cost to those stages. Preserve adapter fallback and buffer lifetimes. |
| Lighting and material fidelity | [Acceleration structure timings](MEASUREMENTS.md#acceleration-structure-updates) aggregate multiple meshes. Attribute builds to individual terrain and prefab updates before tuning. The procedural material match is approximate, and new topology lacks vertex motion history. |
| Water scope | [Water checks](MEASUREMENTS.md#milestone-06) cover connected pools at fixed levels. Revisit dynamic levels or the UE Water plugin only if gameplay needs them. Preserve dry disconnected tunnels and compare cost in motion. |

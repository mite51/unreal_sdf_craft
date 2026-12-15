# First package measurements, December 12, 2026

UE 5.9.0 CL 61469031, Win64 D3D12, RTX 4090 driver 621.40, CUDA 12.8, MSVC 14.44. Both packages found matching CUDA device 0 and produced a black Entry screenshot at 960×540. The Development capture overlapped the source benchmark. Shipping ran separately. Use Shipping as the initial empty-level reference. No terrain was drawn.

| Entry, 600 frames | Median ms | p95 ms | p99 ms | Worst ms | Worst frame (zero-based) |
|---|---:|---:|---:|---:|---:|
| Development (concurrent) | 3.913 | 4.595 | 5.200 | 30.378 | 485 |
| Shipping | 2.549 | 2.995 | 3.295 | 5.181 | 253 |

Raw frame intervals and screenshots are local under Saved/Measurements/20261212-163337-862 and Saved/Measurements/20261212-163823-688. These measurements have no per-pass GPU attribution.

## Open source performance issue

The original Release tests passed 12/12 after retrying two temp-folder failures. All twelve alternating benchmark combinations completed, with the final CPU showcase run restarted after timeout. The alternating runs overlapped builds. A separate GPU64 hillside run after compilation and packaging confirmed a large difference from the older results.

| GPU64 hillside workload | Historical medians ms | Isolated median ms | UE equivalent |
|---|---:|---:|---|
| Full rebuild | 2.32–2.62 | 196.20 | Pending |
| Cross-border edit | 2.22–2.64 | 15.57 | Pending |
| 64-block stream | 5.73–7.18 | 196.00 | Pending |

See Saved/Baseline/isolated-hillside.log and environment.json. The source changelog dates the older numbers before the mountain-wall correction. In the current benchmark, forced rebuilds call meshGeneratedTrees for ordinary chunks even on GPU64. Measure CPU tree generation, uploads and GPU waits separately before attributing the difference. Retain the full workload for comparisons.

A clean checkout and live MCP inspection remain unverified.

## Milestone 02 initial streaming runs

The packaged Shipping path uses the source CUDA generator, CPU terrain and tree meshing, one ProceduralMeshComponent per tile, a lit vertex-color material, FXAA, and no depth of field or motion blur. The settings changed after the first package. The following empty control uses the current settings. All captures use the same RTX 4090 at 960×540 with VSync off.

| Scene | Median ms | p95 ms | p99 ms | Worst steady frame ms | Worst streaming frame ms |
|---|---:|---:|---:|---:|---:|
| Empty control | 1.124 | 1.819 | 2.617 | 3.309 | — |
| Hillside 1 | 1.264 | 1.647 | 1.946 | 2.227 | 86.143 |
| Hillside 2 | 1.209 | 2.482 | 3.116 | 3.512 | 71.884 |

| Streaming metric | Hillside 1 | Hillside 2 |
|---|---:|---:|
| First tile submitted, ms | 278.10 | 276.32 |
| Three replacement tiles submitted after crossing, ms | 188.19 | 181.12 |
| Longest frame during crossing, ms | 32.45 | 31.37 |
| Largest game-thread component submission, ms | 26.06 | 18.90 |

The worst hitches occurred during initial population at indices 99 and 114 of streaming_ms. The instantaneous 16-block move crossed X=0 at indices 209 and 325. The game submitted nine initial and three replacement tiles per run. The 600 steady samples start after 120 additional warmup frames. Component submission excludes render-thread completion. This test has different coverage and synchronization from the original 128×128 workload. No Vulkan performance parity claim follows.

The shared fence test succeeded twice after sampling. A dedicated copy queue on the actual UE D3D12 device signaled CUDA, CUDA wrote a four-byte pattern to a shared buffer and signaled back, then the copy queue read it into a validation buffer. No terrain geometry uses that shared allocation yet.

[First trace](Measurements/Streaming/Run1/frames.json) · [Second trace](Measurements/Streaming/Run2/frames.json) · [Empty trace](Measurements/Streaming/Empty/frames.json) · [Hillside screenshot](Measurements/Streaming/Run2/Hillside.png)

The following profile isolates component uploads. GPU buffer pooling is still pending. Missing-face and edit-priority regressions, an extended moving trace, and actual tile visibility timestamps are still outstanding.

## Generation profile and direct buffer submission

The main costs were tree geometry, repeated vertex conversion and first-use CUDA setup. The first tile contains 608,416 tree vertices out of 637,088. Across the 12 submissions, trees account for 2,979,631 of 3,323,695 vertices. The camera, material, 960×540 output, tree density, tile selection, source generator and shadow settings stayed fixed.

### Packaged Shipping comparison

All values are milliseconds. Columns show the second launch of each build to compare warm runs. The intermediate build changes only mesh packing and submission. The final build also parallelizes chunk meshing, reuses scratch space, sizes the output once, and initializes CUDA on a worker during engine startup.

| Metric | [ProceduralMesh](Measurements/Generation/Before2/tiles.csv) | [Direct buffers](Measurements/Generation/Proxy2/tiles.csv) | [Combined](Measurements/Generation/After2/tiles.csv) |
|---|---:|---:|---:|
| First tile submitted | 289.54 | 203.67 | 62.77 |
| Initial nine tiles submitted | 859.39 | 583.91 | 246.86 |
| Three replacements after crossing | 181.59 | 111.59 | 56.01 |
| Worst crossing frame | 30.78 | 5.26 | 6.34 |
| Worst initial streaming frame | 70.82 | 16.87 | 16.67 |
| Largest game-thread component submission | 20.85 | 0.13 | 0.20 |
| Steady median | 1.27 | 1.43 | 1.23 |
| Steady p95 | 1.96 | 2.22 | 2.55 |
| Entire process, including screenshot and exit | 4614 | 3645 | 3687 |

Across [run 1](Measurements/Generation/After1/frames.json), [run 2](Measurements/Generation/After2/frames.json) and [run 3](Measurements/Generation/After3/frames.json), first submission took 62.77–70.87 ms and crossing took 54.76–56.01 ms. CUDA initialization took 111.75–131.79 ms outside the streaming clock, overlapping startup. The tile timing ends at game-thread registration. GPU completion and time to visible pixels need separate measurements. The benchmark runs each variant sequentially with only two or three launches. The higher steady p95 and the 29.20 ms first-run hitch at streaming frame 6 remain open. The trace does not identify a GPU pass responsible for the hitch.

Across the 12 warm submissions, native meshing fell from 374.17 to 86.67 ms, assembly from 62.45 to 35.10 ms, worker conversion from 231.38 to 44.62 ms and game-thread submission from 106.11 to 1.20 ms. These are sums of individual stage timings. They exclude subsequent render-thread uploads. The current raster proxy has no custom ray-tracing geometry or collision path.

The native test compared all twelve vertex and index buffers byte for byte with serial CPU results. All counts also matched across the packaged captures. Comparing [before](Measurements/Generation/Before2/Hillside.png) and [after](Measurements/Generation/After2/Hillside.png) gave mean absolute RGB error 4.98 out of 255. Only 83 of 518,400 pixels differed by more than ten levels averaged over RGB. Exposure was not locked, so identical pixels are not established.

### Why the source GPU64 rebuild was slow

The [instrumented Vulkan replay](Measurements/Generation/vulkan.csv) measured 40 full hillside rebuilds after three warmups. Median elapsed time was 162.36 ms using the conventional midpoint median. The original runner reports the lower middle sample, 161.83 ms. Individual stage medians were 5.45 ms for the GPU terrain build call, 54.34 ms for CPU tree meshing, 83.87 ms for 61 tree mesh replacements and uploads, and 15.20 ms for frame submission and completion. Medians of separate stages do not have to sum to the total. The upload timer includes index classification, buffer allocation, staging, queue waits and retirement. Each nonempty createMesh submits its own transfer and waits for the Vulkan queue. No single wait was independently timed.

The [standalone tree replay](Measurements/Generation/tree-profile.csv) found 20.02 ms for bark and 31.95 ms for canopies. The historical 2.32–2.62 ms number cannot describe this full tree workload. These measurements identify current costs and do not establish the exact commit where performance changed. The next experiment should measure reusable intact-tree geometry and cached uploads while preserving the original procedural trees and mined-cell behavior.

## Workshop edits on UE 5.9

The original Development package took 791.39 ms to publish the x=0 sphere cut across two tiles. That included remeshing 32 sources and cooking two whole tiles. The [updated Development test](Measurements/Editing/Development.csv) took 279.01 ms for the same operation, rebuilding and cooking four 16-block chunks. [Collision traces](Measurements/Editing/Development.json) show the ground moving from 4984.37 to 4817.53 cm. Undo restored 4984.37 cm and reload yielded 4817.54 cm. The workshop arch crossed a 16-block seam and replaced two chunks. The [final workshop view](Measurements/Editing/Workshop.png) follows wall undo, redo and a second undo.

These are local 1280x720 D3D12 runs with VSync disabled. Another package was compiling during the final Development run. An earlier [repeat run](Measurements/Editing/Repeat.csv) measured 261.90 ms for the cut and 249.36 and 243.43 ms for the two mining steps. A separate [120 fps run](Measurements/Editing/Limit120.csv) measured 200.24 ms for the cut and 166.46 and 166.52 ms for mining. The earlier sequence ended before the last two wall edits. These samples describe individual runs. They do not establish a typical speedup or guarantee a particular frame rate.

The CSV measures dispatch through collision and mesh registration, excluding time in the input queue and GPU presentation. The cooking window overlaps meshing on other tiles. Adaptive GPU work, host readback and clipping, and Chaos cooking remain substantial. Use `./Tools/TestEdits.ps1` to repeat the trace. The scene uses procedural trees and diagnostic colors. The ordinary streaming benchmark continues to use full render tiles and omits collision.

The [Shipping run at 120 fps](Measurements/Editing/Shipping120.csv) passed the [full sequence](Measurements/Editing/Shipping120.json). The boundary cut took 158.44 ms. Mining took 141.92 and 141.63 ms. Both the build configuration and frame cap differ from the original Development run. Reproduce with `./Tools/TestEdits.ps1 -Configuration Shipping -MaxFPS 120`.

## Milestone 04 forest arrival

The radius-eight passes use the source hillside eye (20.5, 53.4, -290.5), target (16, 51.8, -298.5), 70 degree vertical field of view, 1280×720 window and VSync on. The original baseline skips authored construction. Both fixtures use the same disk of 197 sources and frustum test, with 49 visible tree-bearing sources. Unreal builds 21 whole or partial tiles and counts a chunk once its group is registered with collision. The ordinary play camera starts above the terrain. The historical comparison deliberately uses the original lower eye position.

| Time in ms | Historical source | [Shipping 1](Measurements/Forest/Arrival1.json) | [Shipping 2](Measurements/Forest/Arrival2.json) | Shipping midpoint |
| --- | ---: | ---: | ---: | ---: |
| First visible source | 29 | 254.45 | 169.59 | 212.02 |
| At least half | 121 | 384.36 | 284.92 | 334.64 |
| All 49 | 599 | 601.00 | 485.02 | 543.01 |
| Worst startup tick | unavailable | 103.87 | 36.87 | 70.37 |

The source values come from `minecraft_sdf/benchmarks/README.md`. The source measures presented frames after catalog upload. Unreal measures from subsystem startup including catalog generation. It queues a swapchain fence after the previous scene update and polls it on the game thread. Where swapchain tracking is unavailable UE falls back to RHI submission. This is a visibility estimate. It does not observe display scanout. The two-run midpoint meets the full coverage target, with slower initial and halfway results. These two samples do not establish a speed advantage.

The [first trace](Measurements/Forest/Arrival1.csv) contains a 103.875 ms gap at 15 visible sources and 43 active variant batches. It occurs before the next batch arrives. The [second trace](Measurements/Forest/Arrival2.csv) peaks at 36.871 ms on the first measured tick. These traces cannot isolate shader startup, renderer stalls or scheduling. Neither is a movement measurement.

[Native checks](Measurements/Forest/native.txt) counted 1,231,522 detailed triangles and 1,026,740 distant triangles across the catalog, a 16.6% reduction before culling. Both LODs retain the bark. The catalog took 29.91 ms to generate in this run. The [interactive Shipping fixture](Measurements/Forest/forest.json) registered 377 sites using 64 intact variant batches. Eight sites initially intersect authored geometry. The nine tiles with their full collision and authored scenes became ready in 772.71 ms at a 120 fps cap. A [tree mine](Measurements/Forest/edits.csv) took 24.88 ms from dispatch to publication. The [edit check](Measurements/Forest/edit.json) also covered walking, construction cuts, undo, redo and reload.

### Comparison views

[Workshop](Measurements/Forest/Workshop.png) · [Watchtower](Measurements/Forest/Watchtower.png) · [Bridge](Measurements/Forest/Bridge.png) · [Tunnel](Measurements/Forest/Tunnel.png) · [Cove](Measurements/Forest/Cove.png)

The workshop uses Baked by default. Compare [Generated](Measurements/Forest/Generated.png), [Classic](Measurements/Forest/Classic.png) and [Procedural](Measurements/Forest/Procedural.png) at the same pose. The procedural shader is an interpretation of the source surface functions. Lighting and exposure follow Unreal. The cove waterline is static.

## Milestone 05 lighting

The following measurements describe the original Milestone 05 build. See [runtime terrain in software Lumen](#runtime-terrain-in-software-lumen) for the subsequent fix and [hardware Lumen](#hardware-lumen) for current defaults.

The native fixture uses the CUDA mesh of a stone box with a subtractive chamber. At y = 94 m the sky channel was 0 when sealed, 15 after cutting a shaft, and 0 after capping it. The five-chunk transport fixture compares every sky and torch byte against a full solve after opening, sealing, removing a source and unloading its neighbor. It also checks a thin wall, travel around a bend and light crossing a chunk boundary. The tests exercise the light field independently of camera exposure.

Each active 16 × 16 × 128 brick records six blocked directions at cell centers from the final terrain triangles. This preserves sub-block obstructions where the center rays intersect them. Detail between those rays can be missed. The light solver clears the affected brick and its eight neighbors, includes boundary light from unchanged neighbors and replays active torches. Direct sky travels down a column until the first obstruction. Sky and torch propagation lose one level per face from 15 and 13 respectively. Time changes the renderer without reflooding the field. The GPU uses a 3072 × 1536 two-channel atlas. Each channel carries a four-bit intensity and four bits of page identity to reject opposite-edge samples. Trees shade through the renderer and do not occlude cave transport.

### Shadow comparison

Run `./Tools/TestLighting.ps1 -Configuration Development -Matrix`. This single pass per case used 1280 × 720, D3D12 SM6, VSync off, frozen noon and a stationary workshop camera on the RTX 4090. A wall cut alternated with undo eight times. Frame intervals are game-thread wall time between ticks from step 11 onward. They include asynchronous mesh and collision work. Edit latency measures the whole dispatch-to-publication interval. The comparison used the two-sample terrain shader before the final smoothing pass. These are observations from short runs with different frame counts. They cannot isolate GPU time or establish a stable ranking.

| Development setting | Frames | Median ms | p95 ms | Median edit ms |
| --- | ---: | ---: | ---: | ---: |
| [Cascades](Measurements/Lighting/Cascades.csv) | 1242 | 3.98 | 5.54 | 333.43 |
| [Tree shadows off](Measurements/Lighting/NoTrees.csv) | 1222 | 3.55 | 5.14 | 292.16 |
| [Cloud shadows off](Measurements/Lighting/NoClouds.csv) | 1391 | 3.43 | 4.75 | 325.42 |
| [Virtual shadow maps](Measurements/Lighting/Virtual.csv) | 1197 | 3.75 | 5.27 | 300.82 |
| [Screen-space AO off](Measurements/Lighting/NoAO.csv) | 1232 | 3.98 | 5.54 | 328.88 |

Cascades remain the default. The small virtual shadow advantage here needs confirmation during travel under a moving sun. The default uses a fixed exposure, propagated diffuse fill, shadowed direct lighting and one screen-space AO contribution. Real-time hardware GI stays disabled. The custom adaptive proxy reported shadow, depth and velocity relevance, but reported no mesh distance field or ray tracing representation. Relevance alone does not establish velocity for topology changes. No acceleration structure update cost can be inferred for a mesh absent from the structure.

### Shipping verification and renderer diagnostics

[Noon](Measurements/Lighting/Noon.png) · [Dusk](Measurements/Lighting/Dusk.png) · [Midnight](Measurements/Lighting/Midnight.png) · [Cove](Measurements/Lighting/Cove.png)

[No torches](Measurements/Lighting/Tunnel.png) · [Wall](Measurements/Lighting/Wall.png) · [Wall and floor](Measurements/Lighting/Pair.png) · [One removed](Measurements/Lighting/Removed.png) · [Undo](Measurements/Lighting/Restored.png)

Shipping passed the torch sequence, eight repeated cut/undo pairs, the [walking and edit fixture](Measurements/Lighting/edit.json) and 12 material and camera captures. The [120 fps fixture](Measurements/Lighting/CappedEdits.csv) published the four-chunk seam cut in 159.64 ms and the two-chunk wall cut in 207.62 ms. The [uncapped wall loop](Measurements/Lighting/ShippingEdits.csv) ran while the diagnostic build was starting. Prefer a fresh isolated run for latency comparisons. The native suite also checks clock roundtrip, mining a torch support, restoring the torch, and reading a legacy forest file.

The diagnostic cook enables mesh distance fields so the Lumen shader permutations exist. Compare the [raster cut](Measurements/Lighting/Cut.png) with [Lumen on](Measurements/Lighting/Lumen.png), [Lumen with SSAO disabled](Measurements/Lighting/LumenNoAO.png), [Lumen Scene](Measurements/Lighting/LumenScene.png) and [Reflection View](Measurements/Lighting/Reflections.png). Both software tracing views omit the workshop and hillside, leaving the sky and tiny prop silhouettes. The lit view alone would hide this coverage failure. Lumen with the normal AO setting measured 9.62 ms median and 11.94 ms p95. The following run with SSAO disabled measured 6.45 and 8.68 ms. Startup order, shader warmup and concurrent edits make this difference unsuitable as an isolated estimate of AO cost. Keep Lumen as a diagnostic only.

The packaged buffer overrides produced lit images, so the buffer script uses the editor game process. The [depth view](Measurements/Lighting/SceneDepth.png) shows the carved wall and hillside. The [velocity view](Measurements/Lighting/Velocity.png) is uniform at the stationary camera. The new topology has no previous-frame vertex correspondence. Hardware ray tracing was disabled and the proxy has no ray tracing geometry, so hardware tracing and acceleration structure costs remain unverified.

## Runtime terrain in software Lumen

These earlier captures used software Lumen for diffuse GI and reflections. Use `-SdfSoftware` to reproduce that mode or `-SdfRaster` to compare the previous lighting path. [Hardware Lumen](#hardware-lumen) is now the default on compatible systems.

The terrain worker projects final collision triangles onto three axes, uses vertical crossings to identify solid spans and computes an approximate distance transform. The target spacing is 40 cm for ordinary terrain and 20 cm for adaptive chunks, limited to 20 bricks per axis. A single resident mip contains the brick indirection table and shared-border distance samples. The field and surface cards are owned by the same mesh snapshot as the visible buffers. Replacing a chunk replaces the proxy and its distance field together. Runtime terrain has no disk-backed mips.

A static draw batch lets the surface cache capture the existing terrain material. Six outer cards cover ordinary chunks. Adaptive chunks have up to 24 additional cards grouped by direction and depth, which lets the cache see the workshop facade behind the slope. Fine details and deeply occluded surfaces can still be missing. The translucent cove water and diagnostic benchmark meshes are outside the terrain field. The [instanced forest](#instanced-trees-in-software-lumen) now has its own representation.

Run `./Tools/TestLighting.ps1 -Diagnostics -Extra '-SdfMaxFPS=120'` against the normal Development package. The test checks the renderer mode in the log and samples the pier between the door and window after 90 frames of cache updates. It compares a cut and undo at a fixed camera and exposure. A missing or stale surface fails the check. The original [empty Lumen Scene](Measurements/Lighting/LumenScene.png) and [empty reflection view](Measurements/Lighting/Reflections.png) remain available for comparison.

### Packaged verification

Development, D3D12 SM6, 1280 × 720, frozen noon and a 120 fps cap. The measured values are average display brightness in a 30 × 60 pixel region of the workshop pier, sampled every other pixel. Both visualization overrides were confirmed in the log.

| Capture | Intact | Cut | Undo |
| --- | ---: | ---: | ---: |
| Software Lumen Scene | [135.35](Measurements/Lumen/LumenSceneNoon.png) | [9.41](Measurements/Lumen/LumenSceneCut.png) | [138.32](Measurements/Lumen/LumenSceneUndo.png) |
| Software Reflection View | [134.64](Measurements/Lumen/ReflectionsNoon.png) | [9.47](Measurements/Lumen/ReflectionsCut.png) | [139.37](Measurements/Lumen/ReflectionsUndo.png) |
| Lit view | [Intact](Measurements/Lumen/LumenNoon.png) | [Cut](Measurements/Lumen/LumenCut.png) | [Undo](Measurements/Lumen/LumenUndo.png) |

Shipping passed [walking and edit verification](Measurements/Lumen/edit.json), 12 camera and water captures, and both lighting sequences. The 16 alternating wall cuts and undos had a median dispatch-to-publication time of [193.1 ms with Lumen](Measurements/Lumen/Shippingedits.csv) and [176.4 ms with the raster fallback](Measurements/Lumen/Rasteredits.csv). These are single runs at a 120 fps cap and include asynchronous meshing and collision. They do not isolate the render cost. Compare [Lumen](Measurements/Lumen/ShippingNoon.png), [raster](Measurements/Lumen/RasterNoon.png) and the [cove](Measurements/Lumen/Cove.png).

## Instanced trees in software Lumen

The forest builds a two-sided unsigned distance field and six surface cards from each variant's full-detail mesh. Instances share these across rotations and display LODs. The field traces the full outlines of leaf cards, so gaps in the alpha mask and thin foliage are approximate. This test covers software Lumen only.

Development at 1280 × 720 with a 120 fps cap. Both diagnostic views showed canopy colors in 235 of 240 samples for the gold tree and 239 of 240 for the green tree. The workshop pier still disappeared on a cut and returned on undo.

| View | Terrain only | With instances | Tree | Mined | Undo |
| --- | --- | --- | --- | --- | --- |
| Lumen Scene | [Before](Measurements/Lumen/LumenSceneNoon.png) | [After](Measurements/ForestLumen/LumenSceneNoon.png) | [Intact](Measurements/ForestLumen/LumenSceneTree.png) | [Cut](Measurements/ForestLumen/LumenSceneTreeMined.png) | [Restored](Measurements/ForestLumen/LumenSceneTreeUndo.png) |
| Reflection View | [Before](Measurements/Lumen/ReflectionsNoon.png) | [After](Measurements/ForestLumen/ReflectionsNoon.png) | [Intact](Measurements/ForestLumen/ReflectionsTree.png) | [Cut](Measurements/ForestLumen/ReflectionsTreeMined.png) | [Restored](Measurements/ForestLumen/ReflectionsTreeUndo.png) |
| Lit | [Before](Measurements/Lumen/LumenNoon.png) | [After](Measurements/ForestLumen/LumenNoon.png) | [Intact](Measurements/ForestLumen/LumenTree.png) | [Cut](Measurements/ForestLumen/LumenTreeMined.png) | [Restored](Measurements/ForestLumen/LumenTreeUndo.png) |

In the lit run, [369 intact trees](Measurements/ForestLumen/Tree.txt) shared 64 fields. Six damaged meshes brought the total to 70 fields and 11,436,108 bytes (10.91 MiB) of resident CPU mip data. This excludes surface cards and GPU allocations. [Mining one tree](Measurements/ForestLumen/TreeMined.txt) switched its field ID from 25 to 255 and added 139,320 bytes. [Undo](Measurements/ForestLumen/TreeUndo.txt) restored ID 25 and the original byte count. IDs are local to the run.

Shipping passed [walking and edits](Measurements/ForestLumen/edit.json) and the [forest check](Measurements/ForestLumen/forest.json). The tree probe recorded IDs 26 → 255 → 26 with software Lumen. The same sequence with `-SdfRaster` reported zero fields and zero resident mip bytes throughout.

## Hardware Lumen

The Windows game requests hardware Lumen for GI and reflections on devices with inline ray tracing. It keeps Surface Cache lighting, shadow maps, and the distance fields for the software path. Terrain uses one fast-build triangle acceleration structure per immutable mesh. Re-registering a proxy can reuse that structure. New meshes replace the affected geometry on edits. Tree variants use Unreal's shared static mesh ray tracing LODs.

Shipping, RTX 4090, D3D12 SM6, 1280 × 720 windowed, VSync off, no frame cap. Reproduce with `./Tools/TestLighting.ps1 -Configuration Shipping -CompareModes`. This is a single sequential run per mode. Click a mode for its workshop image.

| Mode | World ready ms | Frame median ms | Frame p95 ms | Edit median ms | Sampled peak MiB | Data |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| [Hardware Lumen](Measurements/HardwareLumen/HardwareNoon.png) | 1204 | 4.70 | 5.87 | 282.7 | 2267 | [Summary](Measurements/HardwareLumen/Hardwaresummary.json) |
| [Software Lumen](Measurements/HardwareLumen/SoftwareNoon.png) | 1489 | 4.11 | 5.80 | 279.8 | 2348 | [Summary](Measurements/HardwareLumen/Softwaresummary.json) |
| [Raster](Measurements/HardwareLumen/RasterNoon.png) | 1271 | 3.50 | 4.46 | 289.2 | 1860 | [Summary](Measurements/HardwareLumen/Rastersummary.json) |

Readiness runs from stream initialization through publication of the starting tiles. Frame samples cover repeated edits after the initial capture waits. Edit times include meshing and collision through publication for the first 16 alternating two-chunk cuts and undos. GPU memory is sampled per game process from Windows dedicated usage counters. These figures include other rendering allocations and can miss short peaks. Both fallback runs use the same ray tracing capable executable. Build time for individual acceleration structures is not isolated.

The [intact forest](Measurements/HardwareLumen/HardwareTree.txt) used 70 ray tracing meshes, including six private meshes. [Mining](Measurements/HardwareLumen/HardwareTreeMined.txt) raised this to 71 and [undo](Measurements/HardwareLumen/HardwareTreeUndo.txt) restored 70. The terrain counter recorded 180 proxies. It counts each proxy on its first submission over the entire test, including replacements. Software and raster submitted zero. Shipping also passed [walking and edits](Measurements/HardwareLumen/edit.json) and the camera sequence including the [cove](Measurements/HardwareLumen/Cove.png).

Development diagnostics tested the workshop pier, two tree crowns and the distant cliff. Raising surface cache depth bias from 10 to 20 cm reduced near-black samples on the sunlit slope from 909 to 12 out of 20,580. A larger tolerance can increase light leakage, especially across thin surfaces. The cliff test permits at most 1% near-black samples.

| View | Intact | Cut | Undo |
| --- | --- | --- | --- |
| Lumen Scene | [Workshop](Measurements/HardwareLumen/LumenSceneNoon.png) | [Cut](Measurements/HardwareLumen/LumenSceneCut.png) | [Undo](Measurements/HardwareLumen/LumenSceneUndo.png) |
| Reflection View | [Workshop](Measurements/HardwareLumen/ReflectionsNoon.png) | [Cut](Measurements/HardwareLumen/ReflectionsCut.png) | [Undo](Measurements/HardwareLumen/ReflectionsUndo.png) |
| Lumen Scene | [Tree](Measurements/HardwareLumen/LumenSceneTree.png) | [Mined](Measurements/HardwareLumen/LumenSceneTreeMined.png) | [Undo](Measurements/HardwareLumen/LumenSceneTreeUndo.png) |

## Milestone 06

[Bridge pool](Measurements/Water/BridgeWide.png) · [Arch](Measurements/Water/Bridge.png) · [Noon](Measurements/Water/Cove.png) · [Dusk](Measurements/Water/Dusk.png) · [Underwater](Measurements/Water/Below.png) · [Photo mode](Measurements/Water/Photo.png)

The shoreline uses the final terrain collision triangles to close grid edges. A six-neighbor flood from each spring finds connected air at and below the waterline. Interior runs share quads, and boundary polygons use the intersection positions. Native tests cover a thin sealed wall, a submerged passage, resealing, a buried source and a missing neighbor. A 20 cm grid can miss narrow passages. The vertical range is bounded to approximately four metres. Old saves retain the original terrain.

The Shipping [probe](Measurements/Water/basins.csv) starts with both pools loaded. Approaching the cove streams the bridge source out. Compare [before digging](Measurements/Water/Bank.png), [the cut](Measurements/Water/Cut.png), [undo](Measurements/Water/Undo.png) and [reload](Measurements/Water/Reload.png). The player entered and left underwater fog, and the focus target settled to within 5 cm before returning to edit mode. The [motion check](Measurements/Water/motion.json) compares pairs of frames in a fixed 590 × 300 area with the sun and clouds paused. Changes include temporal rendering noise. The [walking and edit fixture](Measurements/Water/edit.json) also passed.

The UE 5.9 Water plugin's custom mesh material inherits Water_Material. Its graph references water body and zone data, wave functions and foam targets. The terrain uses its own tile geometry and water level, so the project keeps the supplied [TestWater](Measurements/Water/MI_Water.png) as a comparison and uses a separate [enhanced instance](Measurements/Water/MI_Basin.png) with screen-space reflections, refraction and animated glints. This was a material dependency review. UE Water was not enabled or benchmarked. Screen-space reflections lose offscreen detail.

### Shipping comparison

RTX 4090, 1280 × 720, DX12 SM6, VSync off, uncapped. The [prior build](#hardware-lumen) and this run use the same repeated workshop edit sequence. Only the current build includes the connected basins and new atmosphere. Values are milliseconds except memory. Click the worst frame for its trace.

| Mode | Previous median | Current median | p95 | Worst | Edit median | Ready | Sampled peak MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [Hardware Lumen](Measurements/Water/HardwareNoon.png) | 4.70 | 4.59 | 5.69 | [8.33](Measurements/Water/Hardwareframes.csv) | [276.3](Measurements/Water/Hardwareedits.csv) | 1244 | [2366](Measurements/Water/Hardwaresummary.json) |
| [Software Lumen](Measurements/Water/SoftwareNoon.png) | 4.11 | 4.20 | 5.99 | [8.52](Measurements/Water/Softwareframes.csv) | [287.4](Measurements/Water/Softwareedits.csv) | 1473 | [2356](Measurements/Water/Softwaresummary.json) |
| [Raster](Measurements/Water/RasterNoon.png) | 3.50 | 3.41 | 4.44 | [6.32](Measurements/Water/Rasterframes.csv) | [282.2](Measurements/Water/Rasteredits.csv) | 1309 | [1804](Measurements/Water/Rastersummary.json) |

The [water visibility test](Measurements/Water/waterFrames.csv) holds a closer cove camera on hardware Lumen. Four blocks of 240 frames run visible, hidden, hidden, visible. Discarding the first 60 of each leaves 360 samples per state. With the surface visible the median was 3.783 ms and p95 was 4.423 ms. With it hidden the median was 3.640 ms and p95 was 4.742 ms. The median difference was +0.143 ms. The wet bank material and terrain remain active in both. This measures end-to-end frame times in a single sequence and cannot isolate GPU shader time or establish run-to-run variance.


## Release profiling

The [source tests](Measurements/Release/Reference/tests.log) passed 12/12 at [42e47c5](Measurements/Release/Reference/environment.json). The [raw benchmark directory](Measurements/Release/Reference) contains both orders of CPU16 and GPU64. The full remesh and border edit each use 40 samples per run. Streaming uses six. Each entry below gives the two reported GPU64 medians in milliseconds.

| Scene | Full remesh | Cross-border edit | Stream 64 blocks |
| --- | ---: | ---: | ---: |
| Hillside | 124.51 / 98.96 | 10.63 / 7.23 | 207.90 / 178.35 |
| Mountain | 122.73 / 113.78 | 4.68 / 6.11 | 121.75 / 149.63 |
| Mixed | 184.00 / 168.01 | 8.35 / 11.21 | 177.64 / 191.21 |

These runs also missed the historical rebuild times. The source measures different work from a UE wall cut that includes collision, lighting and publication. The border edit is especially sensitive to run order. An identical cross-engine replay and a separate cold shader-cache measurement remain open.

### Changes to edit processing

The runtime CUDA launcher records stage timing events and reads them together after refinement. It reuses completed half-edge sort buffers and reads one combined split count. Split budgets, flip convergence checks, kernels and the independent native oracle are unchanged. Adaptive collision triangles now share exact positions on the worker. Render vertices keep their original per-face normals and attributes. Small multi-chunk edits can cook the largest existing adaptive chunk while the next mesh is built. The old batch stays active until all replacements are ready.


### Build and regression coverage

The [clean build](Measurements/Release/Clean/build.txt) used an [export of 151 working files](Measurements/Release/Clean/inputs.sha256) in an empty project directory with the existing engine cache. It built the native DLL, editor and Shipping game and passed all four native suites. The clean package passed the CUDA sharing probe, matched the [12 streamed tiles](Measurements/Release/Clean/tiles.csv) against Generation/After2 for source residency and geometry counts and passed the [walking, edit and reload fixture](Measurements/Release/Clean/edit.json). These smoke tests overlapped compilation. The project has no committed checkout to test. The final packages also select Enhanced Input explicitly and use the UE 5.9 64-bit bit-count API. [Binary hashes](Measurements/Release/binaries.sha256) identify the Shipping build used for the sequential measurements.

Development diagnostics captured the workshop pier before the edit, after removal and after undo. Both views had 12 near-black samples out of 20,580 on the cliff and detected 240/240 gold and 239/240 green canopy samples.

| View | Intact | Cut | Undo |
| --- | --- | --- | --- |
| Lumen Scene | [121.38](Measurements/Release/LumenSceneNoon.png) | [8.21](Measurements/Release/LumenSceneCut.png) | [124.16](Measurements/Release/LumenSceneUndo.png) |
| Reflections | [121.09](Measurements/Release/ReflectionsNoon.png) | [8.22](Measurements/Release/ReflectionsCut.png) | [123.24](Measurements/Release/ReflectionsUndo.png) |

Numbers linked above are mean pier brightness. A separate 1080p Development replay captured CPU, GPU, frame, bookmark and loading events in `Saved/EditTests/20261212-195743-630/Replay.utrace`. The local trace overlaps a build and is excluded from performance results.

### Shipping wall edits

Same 1280 × 720 uncapped workshop sequence as [Milestone 06](#shipping-comparison), 16 wall cuts and undos per run. Each new column gives the earlier [partial suite](Measurements/Release/FirstPass/Lighting), then the two passes of the [complete suite](Measurements/Release/runs.json). The partial suite stopped after its wrapper missed the 1080p output directory. All three lighting runs used the same Shipping binaries. Times in milliseconds.

| Preset | Previous edit | Current edit medians | Frame medians | Frame p95 | Worst frames |
| --- | ---: | ---: | ---: | ---: | ---: |
| [Hardware Lumen](Measurements/Release/Lighting/Hardware/Noon.png) | 276.3 | [177.0](Measurements/Release/FirstPass/Lighting/Hardware/edits.csv) / [181.1](Measurements/Release/Lighting/Hardware/edits.csv) / [190.1](Measurements/Release/LightingRepeat/Hardware/edits.csv) | 3.79 / 4.05 / 5.56 | 5.17 / 5.87 / 7.20 | [6.86](Measurements/Release/FirstPass/Lighting/Hardware/frames.csv) / [10.09](Measurements/Release/Lighting/Hardware/frames.csv) / [8.88](Measurements/Release/LightingRepeat/Hardware/frames.csv) |
| [Software Lumen](Measurements/Release/Lighting/Software/Noon.png) | 287.4 | 187.5 / 175.0 / 194.5 | 3.74 / 3.71 / 4.89 | 5.34 / 6.69 / 7.73 | 7.12 / 7.50 / [11.35](Measurements/Release/LightingRepeat/Software/frames.csv) |
| [Raster](Measurements/Release/Lighting/Raster/Noon.png) | 282.2 | 175.8 / 167.7 / 183.1 | 2.78 / 3.36 / 3.67 | 3.96 / 5.10 / 5.56 | 4.88 / 10.62 / [13.99](Measurements/Release/LightingRepeat/Raster/frames.csv) |

Hardware edit time dropped 31–36%. Median meshing fell from 136 to 108–118 ms, while conversion rose from 15 to 22–31 ms. About 212,450 render vertices needed only 39,800 collision points. The longest individual cook per edit had a median of 28–38 ms including callback delay. It overlaps later mesh work. The CUDA event totals rose from 89 to 94–101 ms, so the wall-time improvement cannot be attributed to faster GPU kernels. The [previous seam cut](Measurements/Release/BeforeSeam.csv) took 184 ms at a 120 fps cap, compared with [158](Measurements/Release/FirstPass/Edit/edits.csv) and [176](Measurements/Release/Edit/edits.csv) ms. That sample is too small to establish a stable improvement.

Hardware peak sampled dedicated GPU memory ranged from 2,268 to 2,281 MiB. Frame time and p95 varied substantially across runs, with some results slower than Milestone 06. Hardware ray tracing build cost has yet to be isolated. The CUDA sharing probe passes, but ordinary tile geometry still travels through CPU buffers. The [repeat comparison](Measurements/Release/stream.json) matched all 12 tile counts with mean absolute channel difference 0.334/255.

### Native resolution replays

Shipping, D3D12, hardware Lumen, 100% resolution, FXAA, VSync off, uncapped. Each row links to the full frame trace. The test moves once per tick, so wall time varies with frame rate. Startup includes radius growth and the first loaded area. Each flight contains 600 movement ticks plus the wait for the world to settle. Tail estimates from short phases are descriptive.

| Output and phase | Frames | Median ms | p95 | p99 | Worst | GPU median ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [1080p startup](Measurements/Release/Replay1080/play.csv) | 397 | 4.61 | 9.20 | 17.42 | 128.04 | 2.90 |
| [1080p edits](Measurements/Release/Replay1080/play.csv) | 479 | 5.59 | 8.28 | 14.56 | 17.26 | 3.45 |
| [1080p flight](Measurements/Release/Replay1080/play.csv) | 736 | 4.11 | 5.70 | 7.11 | 11.80 | 3.24 |
| [1440p startup](Measurements/Release/Replay1440/play.csv) | 363 | 4.75 | 10.75 | 18.82 | 186.04 | 3.86 |
| [1440p edits](Measurements/Release/Replay1440/play.csv) | 561 | 5.63 | 7.91 | 11.62 | 13.51 | 4.72 |
| [1440p flight](Measurements/Release/Replay1440/play.csv) | 736 | 4.56 | 5.77 | 6.76 | 9.00 | 4.20 |

Both replays finished with nine live tiles. The measured queue peaked at three and working sets reached 2,553 and 2,630 MiB. The [1080p summary](Measurements/Release/Replay1080/summary.csv) and [1440p summary](Measurements/Release/Replay1440/summary.csv) include teleport and return. The slowest return frames were 26.92 and 19.82 ms.

| Median dispatch latency | Terrain collision | Terrain fence | Tree collision | Tree fence |
| --- | ---: | ---: | ---: | ---: |
| [1080p](Measurements/Release/Replay1080/presentation.csv) | 198.06 | 207.95 | 30.36 | 42.80 |
| [1440p](Measurements/Release/Replay1440/presentation.csv) | 235.85 | 242.64 | 25.62 | 38.85 |

The first 13 mesh publications include seam edits and wall cuts. The last four affect the tree. Values are milliseconds from scripted dispatch to collision publication or to observing a swapchain fence queued the next tick. These exclude time queued before dispatch and cannot establish physical input-to-display latency.

### Streaming and startup

The [empty control](Measurements/Release/Empty/summary.json) took 2.50 ms per frame at the median. The two 960 × 540 procedural runs submitted the first tile at [143.46](Measurements/Release/Stream/tiles.csv) and [109.51](Measurements/Release/StreamRepeat/tiles.csv) ms. Crossing took 61.77 and 60.45 ms. The [earlier run](Measurements/Generation/After2/summary.json) recorded 62.77 and 56.01 ms. The current first tile contains the same 637,088 vertices. Worker conversion rose from 10.02 to 31.10 and 16.62 ms. About 46 and 44 ms remain outside the named first-tile stages, which include neither every engine startup wait nor all scheduling gaps. This diagnostic path skips collision. Startup needs separate investigation.

With VSync, both radius-eight runs reached 49 visible sources in [578](Measurements/Release/Arrival1/frames.csv) and [564](Measurements/Release/Arrival2/frames.csv) ms, within the historical 600 ms total. First coverage took 200 and 218 ms, half coverage about 347 ms, and worst frames hit 96 and 121 ms. The first and halfway targets remain open. The [cove visibility test](Measurements/Release/Water/waterFrames.csv) recorded 4.74 ms with water visible and 4.24 ms hidden, a larger difference than the previous 0.14 ms. Further runs are needed to separate variance from water cost.


## Startup and ray tracing follow-up

### Where the first tick waited

In the [initial Development trace](Measurements/Startup/startup-before.csv), Slate waited on rendering for 205.7 ms while flushing its font cache during the first draw. The engine's first tick lasted 289.2 ms. The trace overlapped a build, so it served only to locate the wait. The game now asks Slate to handle any pending font flush at engine initialization, before the first scene. This uses the existing conditional flush and leaves subsequent font and culture changes to Slate.

| 1080p Development replay | First engine tick | Font flush | Worst startup tick in replay |
| --- | ---: | ---: | ---: |
| [Prefetch only](Measurements/Startup/BeforeFonts/startup-scopes.csv) | 208.59 ms | 76.13 ms during the tick | [89.33 ms](Measurements/Startup/BeforeFonts/summary.csv) |
| [Prefetch and early flush](Measurements/Startup/EarlyFonts/startup-scopes.csv) | 73.29 ms | 148.11 ms before the tick | [45.78 ms](Measurements/Startup/EarlyFonts/summary.csv) |

The 148 ms remains part of loading. The two traces illustrate sequencing and have different engine initialization times. The replay samples begin partway through the first engine tick. Neither first-tick duration nor time from terrain initialization measures process launch to physical display.

### Acceleration structure updates

The 1080p Development hardware Lumen replay ran the workshop edits, streaming flight, teleport and return. UE 5.9 wraps the geometry manager update and build requests in the RayTracingGeometry scope in DeferredShadingRenderer.cpp. [The export](Tools/TraceGeometry.ps1) pairs that scope on the RHI thread with its graphics queue event in submission order. [The analysis](Tools/SummarizeGeometry.py) checks the ordinal counts and classifies each pass using the enclosed D3D12 bottom-level acceleration structure (BLAS) build events. The GPU time includes all geometry manager work in that scope. It cannot isolate individual terrain or tree instances. The separate scene pass includes top-level structure work.

| [Updated build](Measurements/Startup/EarlyFonts/geometry.csv) | Events | Median ms | p95 ms | Worst ms |
| --- | ---: | ---: | ---: | ---: |
| GPU geometry pass with builds | 51 | 0.2594 | 0.7678 | 0.9848 |
| GPU geometry pass without builds | 1,758 | 0.0003 | 0.0008 | 0.0027 |
| GPU scene pass | 1,809 | 0.1278 | 0.1863 | 1.3210 |
| CPU D3D12 bottom-level build submission | 51 | 0.2512 | 0.6330 | 1.4570 |

See the [paired events](Measurements/Startup/EarlyFonts/batches.csv) and [raw scopes](Measurements/Startup/EarlyFonts/scopes.csv). The [preceding build](Measurements/Startup/BeforeFonts/geometry.csv) measured 0.2593 ms median and 1.0666 ms worst across 51 build passes. CPU and GPU timings overlap. These measurements were taken after hardware Lumen had become the default on compatible devices.

### Spawn tile and native buffers

An initial [prefetch-only experiment](Measurements/Startup/prefetch-times.csv) started the first terrain job during engine loading. The procedural submit fell from 124.56–128.36 ms to 1.17–1.36 ms from the start of terrain ticking. The 1440p workshop reached nine tiles in 1,031–1,178 ms instead of 1,280–1,288 ms. The first process run took 14.7 seconds, with all other procedural runs under 5 seconds. These initial runs preceded the early font flush and the native buffer change.

During play the game now borrows per-chunk mesh arrays from the session until worker conversion completes, avoiding the temporary tile-wide allocation and copy. The CPU mesher and its GPU-generated source data remain unchanged. All four native suites passed. The streaming test now verifies both the assembled mesh and the 16 local partitions against the serial CPU output for all 12 tiles. Independent collision cooks can publish while another tile is still meshing. A multi-chunk edit still publishes in one update.


### Shipping startup comparison

The [paired run index](Measurements/Startup/times.csv) records one binary on the RTX 4090. Both changes were off, on, on and off for each test. Values are averages of the two observations per setting in milliseconds. The engine may already have spent hundreds of milliseconds loading before terrain ticking begins.

| Measurement | Previous scheduling | Prefetch and early fonts |
| --- | ---: | ---: |
| Procedural first submission from terrain tick | 126.63 | 1.11 |
| Procedural worst recorded streaming frame | 20.24 | 45.00 |
| Procedural crossing after initial load | 59.74 | 62.18 |
| First forest coverage | 192.26 | 124.30 |
| All 49 forest sources | 566.01 | 481.00 |
| Worst forest frame | 118.91 | 39.84 |
| 1440p workshop ready after terrain ticking began | 1,239.62 | 1,044.75 |
| 1440p worst startup frame | 107.33 | 31.15 |
| Entire 1440p process including replay and exit | 13,946 | 14,153 |

The prefetched workshop job started 426–457 ms before terrain ticking and finished 112–114 ms before it. [Geometry counts](Measurements/Startup/geometry.json) match across the control and optimized runs. The procedural 960 × 540 benchmark recorded a slower early frame in both optimized runs. The two largest intervals were 51.16 and 38.83 ms, both the second measured end-of-frame interval, before crossing. That trace omits the first engine tick. It has a different timing boundary from the forest and workshop traces. Total process times did not improve in this sample.

### Packaged regression checks

All 11 [Shipping checks](Measurements/Startup/Shipping/runs.json) passed on the [recorded binaries](Measurements/Startup/Shipping/binaries.sha256). The two ordinary runs again matched [12 tile counts](Measurements/Startup/Shipping/stream.json). Hardware Lumen wall edits took [177.5](Measurements/Startup/Shipping/Lighting/Hardware/edits.csv) and [174.0](Measurements/Startup/Shipping/LightingRepeat/Hardware/edits.csv) ms at the median. The 1080p and 1440p mixed terrain sequences took 192.9 and 192.7 ms to publish. The worst frame in the [1080p editing phase](Measurements/Startup/Shipping/Replay1080/play.csv) rose to 33.74 ms. The [1440p flight](Measurements/Startup/Shipping/Replay1440/summary.csv) recorded a 4.71 ms median, 6.33 ms p95 and 13.45 ms worst. Run-to-run variation remains appreciable. These measurements establish neither a faster steady frame nor Vulkan parity.


### Font flush tradeoff

[Isolated Shipping runs](Measurements/Startup/fonts.csv) kept prefetch on and varied only the timing of the pending Slate flush. Across two 1440p runs per setting, early flushing lowered the average worst startup tick from 108.13 to 39.23 ms. Estimated time from process launch to workshop readiness increased from 2.53 to 2.66 seconds. The estimate uses the launcher process start and creation time of the startup report, then adds the in-game interval between first pickup and workshop readiness. It includes timestamp uncertainty and the short cost of staging the first tile. It does not measure physical display. For the forest test the equivalent estimate moved from 2.09 to 2.04 seconds. The first 960 × 540 submission estimate rose from 1.52 to 1.62 seconds.

The default prioritizes smoother gameplay startup. Use `-SdfNoEarlyFonts` to keep prefetch with Slate's previous flush order. These short samples indicate a tradeoff and do not establish universal launch-time savings. The next startup investigation should target the rendering work pending when Slate flushes.


## CUDA to D3D12 terrain transfer

The gameplay mesh now reaches UE through a CUDA-mapped D3D12 resource. Each accepted batch has a CUDA completion fence and a graphics queue retirement fence. An on-device copy moves the five streams into Unreal's immutable draw buffers, which also feed hardware ray tracing. The diagnostic 960 × 540 procedural benchmark remains on the host path. The old sharing probe only establishes four-byte interop. Results here use the interactive workshop instead.

The [native transfer test](Measurements/Transfer/native.txt) passed along with the other four suites. It checked the final D3D12 positions, triangle membership and material colors on a separate queue, including slot reuse, a discarded tile and partial updates. The [checked Shipping replay](Measurements/Transfer/Checked/transfer.csv) compared GPU column output against CPU vertices and local indices through walking, editing, crossing negative coordinates, teleporting and returning. All 81 batches passed. It deliberately read back 240 MB for comparison. No validation meshes were read back during timing runs.

Of 580 chunk submissions, CUDA generated 507 from source columns. The other 73 used CPU geometry for final packing. Across this replay, 293.1 MB went through the shared buffers. Host inputs included 207.1 MB of clipped or otherwise CPU-supplied mesh data. Cached chunk snapshots reduced source input to 31.2 MB versus [52.9 MB before caching](Measurements/Transfer/BeforeCache/transfer.csv) for the same sequence. The worker reads a four-byte count mismatch flag on each batch with GPU-generated columns. The source generator and adaptive mesher retain their existing readbacks. The CPU still meshes terrain for collision, water, distance fields and cave lighting.

### Matched 1440p comparison

Shipping, hardware Lumen, 2560 × 1440, VSync off. Both paths used the same executable and the same replay. Values are milliseconds. The edit median covers the first 13 terrain publications. The conversion column sums worker intervals across all 81 batches including CPU-side lighting preparation and tree conversion. GPU copy and rendering can continue after those intervals end.

| [Runs](Measurements/Transfer/results.csv) | Ready | Conversion total | Edit median | Flight median | Flight p95 | Worst flight |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [Host 1](Measurements/Transfer/Host1/play.csv) | 958 | 719 | 232.1 | 4.51 | 5.53 | 9.15 |
| [Direct 1](Measurements/Transfer/Direct1/play.csv) | 949 | 921 | 183.8 | 4.91 | 6.26 | 10.95 |
| [Direct 2](Measurements/Transfer/Direct2/play.csv) | 1,057 | 816 | 227.1 | 4.52 | 5.52 | 8.18 |
| [Host 2](Measurements/Transfer/Host2/play.csv) | 1,025 | 758 | 192.2 | 4.57 | 6.02 | 21.13 |

The [first](Measurements/Transfer/Direct1/transfer.csv) and [second](Measurements/Transfer/Direct2/transfer.csv) direct runs spent 154 and 151 ms in transfer preparation and submission. Neither used the fallback. The increase in total conversion cost and overlapping flight and edit times leave the end-to-end speedup unproven. The next targets are the duplicate CPU terrain work and the large adaptive upload. The [host](Measurements/Transfer/Host1/Workshop.png) and [direct](Measurements/Transfer/Direct1/Workshop.png) return views differed by 0.58/255 per channel on a [147,456-pixel sample](Measurements/Transfer/images.csv), close to the 0.57/255 difference within each path.


### Forest and lighting checks

The [intact workshop](Measurements/Transfer/LumenScene/Tree.txt) had 368 instances across 64 variants and seven private meshes. [Mining one tree](Measurements/Transfer/LumenScene/TreeMined.txt) replaced one instance with private geometry. [Undo](Measurements/Transfer/LumenScene/TreeUndo.txt) restored the previous counts. Each instance uses the mesh and LODs of its prefab variant. The tree batches use their existing render path.

Development diagnostics checked the workshop pier, cliff and both tree crowns. Each view recorded 12 near-black cliff samples out of 20,580 and detected 240/240 gold and 239/240 green canopy samples. The linked numbers are mean pier brightness.

| View | Before | Cut | Undo |
| --- | ---: | ---: | ---: |
| Lumen Scene | [108.78](Measurements/Transfer/LumenScene/Noon.png) | [8.25](Measurements/Transfer/LumenScene/Cut.png) | [122.98](Measurements/Transfer/LumenScene/Undo.png) |
| Reflection View | [107.95](Measurements/Transfer/Reflections/Noon.png) | [8.25](Measurements/Transfer/Reflections/Cut.png) | [113.65](Measurements/Transfer/Reflections/Undo.png) |

The [first Shipping run](Measurements/Transfer/Regression/runs.json) passed its gameplay checks. Its radius-eight forest test recorded [three host fallbacks](Measurements/Transfer/Regression/Arrival1/transfer.csv) per 21 batches because all three shared buffers were busy. The final native DLL adds two optional slots for batches up to 2 MiB each. Both [first](Measurements/Transfer/Burst1/transfer.csv) and [second](Measurements/Transfer/Burst2/transfer.csv) stress runs then transferred all 197 terrain partitions across 21 batches with no host mesh input. These runs overlapped diagnostics, so use them for transfer coverage only. The [final 1440p validation](Measurements/Transfer/Checked1440/transfer.csv) also passed all 81 batches. The earlier comparison and diagnostic results predate the overflow change. None of their lighting or paired edit runs exhausted the three primary slots.


### Final transfer build

All five native tests and all 11 [Shipping checks](Measurements/Transfer/Final/runs.json) passed with the [final binaries](Measurements/Transfer/Final/binaries.sha256). The gameplay traces recorded 561 batches without a fallback or validation mesh readback. The two forest runs reached 49 visible sources in [474 ms](Measurements/Transfer/Final/Arrival1/arrival.json) and [490 ms](Measurements/Transfer/Final/Arrival2/arrival.json). The [1440p replay](Measurements/Transfer/Final/Replay1440/summary.csv) measured 4.57 ms flight median, 5.33 ms p95 and 9.11 ms worst.

Hardware Lumen wall edit medians were [178.8](Measurements/Transfer/Final/Lighting/Hardware/summary.json) and [177.8](Measurements/Transfer/Final/LightingRepeat/Hardware/summary.json) ms. Sampled peak dedicated GPU memory rose to 2,714–2,721 MiB from 2,280–2,344 MiB in the [previous package](Measurements/Startup/Shipping). This is process-level accounting, including the CUDA allocations and graphics resources. It does not isolate physical residency of shared buffers. Use `-SdfHostMesh` for the original CPU renderer upload when comparing memory or diagnosing driver issues.

## Adaptive terrain clipping

CUDA now clips adaptive triangles and emits seam skirts before packing the render mesh for D3D12. The runtime generator uses the pinned CPU algorithm. The test executable still compiles the original engine. Each adaptive partition retains a device buffer until the transfer stream finishes reading it. One contiguous readback supplies CPU consumers, with a second pass if the initial capacity estimate is short. This can copy unused capacity. Neither the gameplay readback nor the extra validation clipper input is included in the validation byte counter.

The [checked Shipping replay](Measurements/AdaptiveClip/Check/transfer.csv) ran both clippers on the same exported triangles and compared indices, attributes and tile offsets before packing. All 81 batches passed, including 73 adaptive and 507 ordinary partitions. All five native suites passed, including a forced capacity retry and D3D12 readback. All 63 imported files matched the pinned commit.

The [two runs per build](Measurements/AdaptiveClip/results.csv) used the same Shipping game at 2560 × 1440 with the [previous and final DLLs](Measurements/AdaptiveClip/binaries.sha256). The baseline runs bracketed the first implementation. Both final runs followed the batched readback change. Timings exclude validation runs. Edits use the first 13 terrain actions in each replay.

| Metric | Previous runs | CUDA clipping runs |
| --- | ---: | ---: |
| Host mesh upload per replay, decimal MB | 207.08 / 207.09 | 0 / 0 |
| Total transfer preparation and submission, ms | 164.4 / 150.2 | 136.6 / 138.9 |
| Adaptive mesh median, ms | 169.4 / 170.2 | 175.5 / 176.5 |
| Edit through collision median, ms | 228.1 / 228.3 | 235.6 / 234.0 |
| Flight frame median, ms | 4.66 / 4.59 | 4.50 / 4.59 |
| Flight frame p95, ms | 5.94 / 5.50 | 5.19 / 5.28 |

No batch fell back. Each replay still sent 31.16 MB of source updates. The [initial](Measurements/AdaptiveClip/Separate1/edits.csv) [implementation](Measurements/AdaptiveClip/Separate2/edits.csv) waited separately for sizes, vertices and indices and recorded adaptive medians of 179.0 and 181.0 ms. The final version saves upload bandwidth but still costs about 3% more time through collision than the previous build. The next profiling target is the CPU copy and synchronization inside adaptive meshing.

The [return views](Measurements/AdaptiveClip/images.csv) differed across builds by 0.50–0.55 levels per channel out of 255, comparable with repeat runs. The [collision probe](Measurements/AdaptiveClip/After1/edit.json) landed and recovered its original height after undo. Shipping lighting passed [cut](Measurements/AdaptiveClip/Lighting/Cut.png) and [undo](Measurements/AdaptiveClip/Lighting/Undo.png). Tree mining changed [368 instances](Measurements/AdaptiveClip/Lighting/Tree.txt) to [367](Measurements/AdaptiveClip/Lighting/TreeMined.txt) and [undo](Measurements/AdaptiveClip/Lighting/TreeUndo.txt) restored 368.

## Adaptive launcher synchronization

The runtime now combines cell and quad counts, defers the edge and export count reads until emission finishes and checks flip pass convergence on CUDA. The CPU collects flip totals with the next split count or when needed for convergence and final statistics. The refinement budget and collision readback are unchanged.

[Nsight Systems 2026.5.2](Measurements/AdaptiveSync/nsight.csv) recorded one native TransferTests run per DLL with CUDA tracing enabled. Across five adaptive chunks the synchronous device-to-host copies of 12 bytes or less fell from 165 to 65, and explicit CUDA event waits fell from 25 to 5. Both runs launched 40 edge and 80 flip evaluations. Small copy API time rose from 44.1 to 49.2 ms in the standalone trace. These calls wait on preceding GPU work. Their duration does not measure transfer cost in isolation. Stage timing boundaries also changed, so use the packaged wall times for comparison.

[Shipping replays](Measurements/AdaptiveSync/results.csv) used 2560 × 1440 with two runs per [DLL](Measurements/AdaptiveSync/binaries.sha256). The baseline reuses the preceding adaptive clipping measurements. Each edit latency median covers the first 13 terrain actions through collision registration. Frame statistics cover the entire edit phase including tree edits.

| Metric in ms | Previous runs | Batched runs |
| --- | ---: | ---: |
| Adaptive mesh median | 175.5 / 176.5 | 111.9 / 113.1 |
| Edit through collision median | 235.6 / 234.0 | 176.2 / 176.1 |
| Edit frame median | 5.39 / 5.25 | 5.12 / 5.09 |
| Edit frame p95 | 7.66 / 7.37 | 9.32 / 9.43 |
| Flight frame median | 4.50 / 4.59 | 4.56 / 4.64 |

Edit latency improved about 25%. Frame pacing during edits regressed. [Frames exceeding 8.33 ms](Measurements/AdaptiveSync/edit-frame-counts.csv) rose from 12–13 to 66–68 per replay. No edit frame exceeded 16.67 ms. Investigate graphics queue contention during longer uninterrupted CUDA batches before further increasing batch size.

All six native suites passed, including the original topology and accuracy tests repeated with the runtime launchers. The [checked replay](Measurements/AdaptiveSync/Check/transfer.csv) passed all 81 batches with 73 adaptive and 507 ordinary partitions and no host mesh upload. [Collision and undo](Measurements/AdaptiveSync/Check/edit.json) passed. [Workshop image differences](Measurements/AdaptiveSync/images.csv) averaged 0.49–0.54 levels per channel out of 255 across builds. The Shipping lighting test passed [cut](Measurements/AdaptiveSync/Lighting/Cut.png), [undo](Measurements/AdaptiveSync/Lighting/Undo.png) and [tree restoration](Measurements/AdaptiveSync/Lighting/TreeUndo.txt).

## Adaptive edit frame pacing

The runtime waits on the worker's CUDA stream between the first two flip passes at 45,000 edges or more. Smaller meshes retain the batched schedule. This keeps the same split limits, flip votes, convergence checks and geometry. The threshold is empirical for this RTX 4090. Set `SDF_EDIT_PACING=0` before launch for the previous schedule.

The [exploratory runs](Measurements/AdaptivePacing/trials.csv) each used one Shipping replay at 1440p. A stream query alone barely changed the number of frames over the 120 Hz budget. Waiting after both flip passes improved p95 but increased median edit completion time to 201 ms. Waiting after the first pass was a compromise. The scalar trials also specialized distance evaluation and reordered two rejection checks. Their results did not justify keeping those changes.

The [final comparison](Measurements/AdaptivePacing/results.csv) used one [DLL](Measurements/AdaptivePacing/binaries.sha256) with pacing off, on, on and off in sequence. Before means off and After means on. Each row below pools two replays per setting. Frame times cover steps 1–19, including tree edits. Edit latency covers 26 terrain actions through collision registration. Validation runs are separate.

| Resolution | Pacing | Edit latency median | Edit frame p95 | Frames over 8.33 ms | Worst edit frame |
| --- | --- | ---: | ---: | ---: | ---: |
| 1440p | Off | 173.6 ms | 9.53 ms | 124 / 872 (14.2%) | 13.68 ms |
| 1440p | On | 184.0 ms | 8.92 ms | 70 / 931 (7.5%) | 22.46 ms |
| 1080p | Off | 167.4 ms | 8.05 ms | 35 / 1,005 (3.5%) | 12.73 ms |
| 1080p | On | 178.4 ms | 7.39 ms | 22 / 1,043 (2.1%) | 14.09 ms |

The [1080p comparison](Measurements/AdaptivePacing/1080/results.csv) also recorded fewer frames outside the 120 Hz budget. Both resolutions had slightly higher p99 and worst frames with pacing. The [22.46 ms frame](Measurements/AdaptivePacing/After1/play.csv) occurred at step 13 with a recorded GPU time of 5.14 ms. Its cause is unresolved. Repeat using `./Tools/CompareTransfer.ps1 -EditPacing -Height 1440` or replace 1440 with 1080.

All six native suites passed. The [checked replay](Measurements/AdaptivePacing/Check/transfer.csv) covered 580 partitions across 81 batches with zero host geometry uploads. [Collision](Measurements/AdaptivePacing/Check/edit.json), [wall cuts](Measurements/AdaptivePacing/Lighting/Cut.png), [undo](Measurements/AdaptivePacing/Lighting/Undo.png) and [tree restoration](Measurements/AdaptivePacing/Lighting/TreeUndo.txt) passed. The [workshop images](Measurements/AdaptivePacing/images.csv) differed across schedules by 0.53–0.57 levels per channel out of 255.

## Collision and water publication

Adaptive chunks already contain welded points. A worker now builds the Chaos triangle mesh directly from those points while the terrain worker prepares lighting and basin intersections. It preserves winding, degenerate triangle filtering, material slot zero and the original face indices. The game thread attaches a completed shape before registering the new component. Ordinary terrain and UV hit queries keep the engine cook. Each affected chunk stores grid crossings for the two fixed basin locations it intersects. The game thread merges the current crossings in tile order and flood fills the result. The cache trades extra memory and worker time for shorter swaps.

The [checked Shipping replay](Measurements/Collision/Check/edits.csv) built both shapes for the same input, comparing every triangle's ordered positions and source face. It compared cached cell flags, shoreline fractions, the source floor and its orientation against full rescans. It also passed [walk, seam, cut and undo checks](Measurements/Collision/Check/edit.json) and [CUDA transfer verification](Measurements/Collision/Check/transfer.csv). The [water probe](Measurements/Collision/Water/basins.csv) went from 2,737 wet cove cells to 2,813 after cutting, back to 2,737 on undo and 2,813 on reload. [Water motion](Measurements/Collision/Water/motion.json), [lighting](Measurements/Collision/Lighting/result.txt) and [tree restoration](Measurements/Collision/Lighting/TreeUndo.txt) passed. All six native tests passed, including a merge test for tied floors and overlapping rim crossings.

The [initial measurements](Measurements/Collision/initial.csv) include a timing error in `longest_cook_ms` for worker builds. They counted time until the game thread polled the result, which can include unrelated partitions. The [water-only](Measurements/Collision/WaterOnly/edits.csv) and [collision-only](Measurements/Collision/ChaosOnly/edits.csv) controls used this same [initial build](Measurements/Collision/initial.sha256). Their median swap times were 2.21 and 8.68 ms respectively. The final build records worker completion time directly. Standard cook times include Unreal's game-thread callback delay, so the two cook durations do not isolate CPU execution alone.

The [final comparison](Measurements/Collision/results.csv) used the same [Shipping binary](Measurements/Collision/binaries.sha256) for both paths. The four 2560 × 1440 replays ran standard, optimized, optimized and standard. Medians below pool the first 13 terrain edits from each of two replays per path. Frame statistics cover steps 1–19, including tree edits. Water refresh is part of swap time. Cook and mesh work can overlap.

| Metric | Standard | Optimized |
| --- | ---: | ---: |
| Longest cook per edit, median | 24.38 ms | 11.09 ms |
| Worker conversion, median | 25.20 ms | 30.41 ms |
| Water refresh, median | 7.26 ms | 0.66 ms |
| Game-thread swap, median | 8.38 ms | 1.94 ms |
| Dispatch through collision, median | 182.25 ms | 177.91 ms |
| Edit frame p95 | 8.53 ms | 8.26 ms |
| Worst edit frame | 11.73 ms | 9.80 ms |
| Edit frames over 10 ms | 13 / 937 | 0 / 879 |

The [slowest standard frame](Measurements/Collision/Before1/play.csv) spent 9.78 ms swapping components, including 8.45 ms refreshing water. The [slowest optimized frame](Measurements/Collision/After2/play.csv) recorded no swap or collision submission. The prior 22.46 ms hitch at step 13 did not reproduce on either path. The four step 13 maxima ranged from 8.06 to 9.48 ms. These short replays cannot establish the cause of that earlier frame or rule out future spikes. The [fixed camera](Measurements/Collision/images.csv) changed by 0.54–0.55 levels per channel out of 255 between paths, within repeat variation. The [Development 1080p collision check](Measurements/Collision/Development/edit.json) also passed. Repeat with `./Tools/CompareCollision.ps1 -Height 1440`.

## Adaptive box evaluation

The [runtime evaluator](Native/RefineShapes.inl) uses the original box and rounded box distance helpers directly for unit-scale shapes without displacement, shells or extra rounding. It skips identity rotations and retains the original inverse rotation for oriented boxes. Ordered blending, voxel edits, refinement thresholds, split budgets and GPU pacing are unchanged.

An earlier version also specialized spheres, cylinders and toruses. The [GPU comparison](Native/RefineShapeTests.cu) found unequal distances on rotated and fractionally positioned examples. Those shapes now use the general evaluator. The [seven native tests](Measurements/AdaptiveKernels/native.txt) passed, including exact agreement on 3,407,872 point samples and zero topology errors on the workshop, tower and ultra-fine cases. Atomic reductions still allow triangle variation across builds. The five scene comparisons stayed within the reference repeatability tolerance.

The [Nsight Systems traces](Measurements/AdaptiveKernels/nsight.csv) sum five kernels across the native transfer test on the RTX 4090. Each row is a single exploratory run. The sum fell from 42.86 to 40.50 ms. Edge flips and edge evaluation still took 14.10 and 11.90 ms. Deferring projection and reusing flip scores (Trial) reached 39.79 ms but shifted much of the work to split application and required extra state. Compacting selected edges took 44.20 ms. Smaller blocks and a shared shape cache failed to improve the broader shape experiment. Only the box specialization is enabled.

The [first four replays](Measurements/AdaptiveKernels/results.csv) ran original, optimized, optimized and original. The [next four](Measurements/AdaptiveKernels/repeat.csv) reversed that order. Each used the same 2560 × 1440 Shipping executable with one of [two native DLLs](Measurements/AdaptiveKernels/binaries.sha256). Edit measurements pool the first 13 terrain actions per run, 52 per path. The engine stage total sums recorded CUDA stage times. Adaptive wall time also includes host work and pacing. Frame statistics cover steps 1–19 including tree edits.

| Metric | Original | Boxes optimized |
| --- | ---: | ---: |
| Engine stage total per edit, median | 88.07 ms | 86.90 ms |
| Adaptive wall time per edit, median | 110.31 ms | 108.27 ms |
| Dispatch through collision, median | 161.43 ms | 163.01 ms |
| Dispatch through collision, mean | 171.39 ms | 169.46 ms |
| Dispatch through collision, p95 | 213.79 ms | 231.32 ms |
| Edit frame p95 | 10.08 ms | 9.94 ms |
| Edit frames over 8.33 ms | 350 / 1,442 | 309 / 1,453 |
| Edit frames over 10 ms | 81 / 1,442 | 68 / 1,453 |
| Worst edit frame | 14.36 ms | 55.30 ms |

The modest change in adaptive time did not produce a clear end-to-end improvement. A [55.30 ms frame](Measurements/AdaptiveKernels/After2/play.csv) at step 1 recorded 4.31 ms of GPU time and no component swap, water refresh or collision submission. The cause is unresolved. It did not recur in the reversed sequence. The optimized repeats peaked at [10.24 ms](Measurements/AdaptiveKernels/After3/play.csv) and [11.83 ms](Measurements/AdaptiveKernels/After4/play.csv) during editing. The next latency target is the [serial loop over adaptive partitions](Native/Tile.cpp), which shares a single CUDA scratch allocation.

The separate [checked replay](Measurements/AdaptiveKernels/Check/transfer.csv) verified 81 batches containing 580 partitions, including 73 adaptive partitions. It used validation readbacks and zero host geometry uploads. All eight timed runs had zero transfer fallbacks and zero host geometry uploads. [Collision and water checks](Measurements/AdaptiveKernels/Check/edits.csv) covered 39 worker cooks. [Landing and undo](Measurements/AdaptiveKernels/Check/edit.json), [lighting and wall cuts](Measurements/AdaptiveKernels/Lighting/result.txt) and [tree restoration](Measurements/AdaptiveKernels/Lighting/TreeUndo.txt) passed. The [first four workshop captures](Measurements/AdaptiveKernels/images.csv) differed by 0.53–0.55 channel levels out of 255 across paths and 0.56–0.57 between repeats.

## Parallel adaptive chunks

The [native scheduler](Native/Tile.cpp) uses at most two refinement engines for one tile. It applies terrain edits before sharing the read-only landscape and halo. Workers have separate CUDA streams, mesh buffers, scan storage and readback arrays. Results stay in partition order. The second engine requires concurrent kernel support, at least 2 GiB free at first use, a coarse cell size of at least 0.20 blocks and disabled Flexi polishing. An allocation failure during paired refinement drops the second engine and retries serially. The test system had ample free VRAM, so the low-memory recovery branch remains unverified.

In an early [Nsight Systems comparison](Measurements/AdaptiveWorkers/nsight.csv) of the native transfer test, both modes launched 1,025 kernels on the adaptive streams. Their first-to-last span fell from 93.88 to 79.28 ms, including gaps between chunks. Two streams had kernels running simultaneously for 20.47 ms. Peak live CUDA device allocations increased from 382.63 to 726.46 MiB by matching traced device allocations and frees by address. The difference of 343.83 MiB is specific to this scene. Those totals exclude graphics resources and other allocations outside the CUDA trace.

The original [Unreal dispatch loop](Plugins/SdfTerrain/Source/SdfTerrain/TerrainStream.cpp) split small edits to start one collision cook early. That left only single-chunk jobs during replay edits. The new queue submits each tile's edited partitions together. Unreal converts their geometry in parallel and waits for every affected collision shape before publishing. The comparison measures the combined effects of batching, concurrent refinement and conversion.

The [first series](Measurements/AdaptiveWorkers/results.csv) ran serial, paired, paired and serial. The [second series](Measurements/AdaptiveWorkers/repeat.csv) reversed the order. All eight 2560 × 1440 Shipping runs used the same [binaries](Measurements/AdaptiveWorkers/binaries.sha256) on the RTX 4090. The serial control sets `SDF_ADAPTIVE_WORKERS=1` to restore the split queue. Each replay transferred 580 partitions including 73 adaptive ones. The paired path reduced submissions from 81 to 59. It used both engines for [23 batches](Measurements/AdaptiveWorkers/After1/transfer.csv), including 17 partial tiles. Every timed run had zero transfer fallbacks and zero host geometry uploads.

| Metric | One worker, split edits | Two workers, grouped edits |
| --- | ---: | ---: |
| Adaptive wall time, median | 109.05 ms | 80.59 ms |
| Conversion, median | 29.54 ms | 23.20 ms |
| Dispatch through collision, median | 158.06 ms | 121.09 ms |
| Dispatch through collision, p95 | 209.32 ms | 136.78 ms |
| Dispatch through render fence, median | 172.96 ms | 137.90 ms |
| Edit frame p95 | 10.00 ms | 10.75 ms |
| Edit frames over 10 ms | 73 / 1,448 | 125 / 968 |
| Worst edit frame | 18.02 ms | 13.91 ms |

The first 13 terrain edits per run give 52 observations per path. All 52 paired edits completed sooner than their corresponding serial edits by run number and action. CUDA stage timings overlap across streams, so `kernel_ms` sums concurrent intervals and can exceed elapsed `adaptive_ms`. The [render fence](Measurements/AdaptiveWorkers/After1/presentation.csv) measures a later point than collision completion and does not measure display scanout. Frame statistics pool steps 1–19 including tree edits. The paired runs spent fewer frames editing overall, but a larger share exceeded 10 ms. The next tuning target is frame pacing while both streams compete with rendering.

All [seven native suites](Measurements/AdaptiveWorkers/native.txt) passed. The scene test rebuilt three neighboring adaptive chunks together for each geometry comparison. The native transfer and streaming tests passed three repeats in both [serial](Measurements/AdaptiveWorkers/workerStress1.log) and [paired](Measurements/AdaptiveWorkers/workerStress2.log) modes. The separate [checked replay](Measurements/AdaptiveWorkers/Check/transfer.csv) validated clipping and transfer, [39 collision builds and water crossings](Measurements/AdaptiveWorkers/Check/edits.csv), and [landing and undo](Measurements/AdaptiveWorkers/Check/edit.json). The [lighting probe](Measurements/AdaptiveWorkers/Lighting/result.txt) passed and [tree restoration](Measurements/AdaptiveWorkers/Lighting/TreeUndo.txt) returned to 368 instances and 71 ray tracing meshes. The [Development check at 1080p](Measurements/AdaptiveWorkers/Development/edit.json) also passed with [23 paired batches](Measurements/AdaptiveWorkers/Development/transfer.csv). The [first four fixed-camera images](Measurements/AdaptiveWorkers/images.csv) differed by 0.51–0.58 levels per channel out of 255 between paths. Repeat with `./Tools/CompareAdaptiveWorkers.ps1` and `./Tools/CompareAdaptiveWorkers.ps1 -Reverse`.

## Frame pacing with parallel workers

In the [previous parallel runs](Measurements/AdaptiveWorkers/results.csv) and [reversed repeats](Measurements/AdaptiveWorkers/repeat.csv), 125 of 968 edit frames exceeded 10 ms. Median GPU time on those frames was 9.04 ms. None recorded a collision submission or component swap. This suggested reducing the amount of CUDA work queued while Unreal renders.

The [refinement launcher](Native/RuntimeRefine.inl) keeps the original flip-pass wait for meshes with at least 45,000 edges. During a paired build each worker also waits for its own stream after vertex solving, then requests a 1 ms pause before submitting the next round. Rounds that need a counter readback for convergence or a budget limit skip the extra pause. The last round skips it too. The workers never wait for each other. Serial builds and the original oracle keep their previous schedules. The kernel order, mesh resolution, thresholds and budgets are unchanged.

The [initial trials](Measurements/ParallelPacing/trials.csv) used a bit mask. A value of 1 extended flip pacing to smaller meshes, 2 waited after the second flip pass, and 4 waited at the round boundary. The combined values add those options. A [repeated comparison](Measurements/ParallelPacing/RoundOnly/summary.csv) of the original schedule and option 4 alone found essentially unchanged frame p95 at 10.47 and 10.50 ms. [Pause trials](Measurements/ParallelPacing/pauses.csv) then varied the interval between 1 ms sleeps. Zero means the original schedule. The every-round variant performed most consistently across repeats.

In native Nsight Systems traces, a [standard Windows sleep](Measurements/ParallelPacing/sleep.csv) delayed the next CUDA submission by a median of 13.18 ms. The final version uses a high-resolution waitable timer scoped to one chunk. If creation or arming fails the stream wait still applies. Across [28 gaps](Measurements/ParallelPacing/intervals.csv) between a stream wait returning and the next round's event creation, the median fell to 1.38 ms and the maximum to 1.68 ms. The trace labels pairNs1, pacedNs1 and timerNs1 denote stream wait only, ordinary sleep and high-resolution timer respectively.

The [native transfer test](Measurements/ParallelPacing/nsight.csv) still ran 1,025 kernels on two adaptive streams with 726.46 MiB of peak live CUDA allocations. The first-to-last kernel span increased from 78.22 to 102.12 ms. The streams overlapped for 15.20 ms with pacing. This standalone test has no concurrent Unreal rendering.

The [first series](Measurements/ParallelPacing/results.csv) and [reverse order](Measurements/ParallelPacing/repeat.csv) used the same [Shipping executable and DLL](Measurements/ParallelPacing/binaries.sha256) with two workers active throughout. The control retained the previous flip pacing. The new schedule added stream waits and high-resolution timers between continuing rounds. Each replay used 2560 × 1440 on the RTX 4090. The [pooled results](Measurements/ParallelPacing/summary.csv) cover steps 1–19 for frames and the first 13 terrain edits per run for latency, or 52 actions per path.

| Metric | Original parallel | Paced parallel |
| --- | ---: | ---: |
| Median edit frame | 5.45 ms | 5.59 ms |
| Edit frame p95 | 10.58 ms | 9.31 ms |
| Edit frame p99 | 11.50 ms | 10.19 ms |
| Worst edit frame | 13.13 ms | 11.86 ms |
| GPU frame p95 | 9.28 ms | 7.99 ms |
| Frames over 8.33 ms | 227 / 1,001 (22.7%) | 132 / 1,150 (11.5%) |
| Frames over 10 ms | 94 / 1,001 (9.4%) | 17 / 1,150 (1.5%) |
| Adaptive wall time, median | 82.64 ms | 95.10 ms |
| Dispatch through collision, median | 122.02 ms | 131.14 ms |
| Dispatch through collision, p95 | 135.74 ms | 153.44 ms |
| Dispatch through render fence, median | 136.71 ms | 146.46 ms |

Frame p95 fell in each of the four comparisons by run number. These replays show fewer slow frames at the cost of longer edits. The larger frame count with pacing partly reflects that additional time. Some frames still exceed the 120 Hz budget. Each replay covered 580 partitions in 59 batches. Two workers handled 17 partial tiles and six full tiles. None fell back to host geometry upload. Run `./Tools/CompareAdaptiveWorkers.ps1 -PairPacing` and repeat with `-Reverse`. Set `SDF_PAIR_PACING=0` to restore the control. The existing `SDF_EDIT_PACING=0` switch disables both scheduling waits.


All [seven native tests](Measurements/ParallelPacing/native.txt) passed. Separate checked replays verified [Shipping transfers at 1440p](Measurements/ParallelPacing/Check/transfer.csv) and [Development transfers at 1080p](Measurements/ParallelPacing/Development/transfer.csv). Both covered 580 partitions and 39 collision builds and passed the [landing and undo](Measurements/ParallelPacing/Check/edit.json), [water and collision](Measurements/ParallelPacing/Check/edits.csv) checks. [Lighting](Measurements/ParallelPacing/Lighting/result.txt) and [tree restoration](Measurements/ParallelPacing/Lighting/TreeUndo.txt) passed. The [first four workshop captures](Measurements/ParallelPacing/images.csv) differed by 0.56–0.58 levels per channel out of 255 across schedules, compared with 0.54 between repeats.

## GPU frame time feedback

Unreal reads the last reported GPU frame duration on the game thread after the initial tile job creates the native session. Each world has its own [controller](Native/GpuPacing.h). The game thread publishes the delay and timestamp together. Both CUDA workers read it after their existing stream waits. This keeps the render thread out of the synchronization path. GPU frame time measures elapsed GPU work and can lag the current workload.

The controller uses the slower of the two latest valid frames. Up to 5.5 ms it skips the timer. Between 5.5 and 7 ms it increases the requested delay linearly. At 7 ms or more it requests the original 1 ms, leaving some headroom below the 8.33 ms budget. One heavy frame is enough to restore the delay. Two lighter frames are needed to reduce it. A missing, invalid or more than 100 ms old sample uses the full delay. Standalone native jobs and startup also default to the fixed delay until valid feedback arrives. Serial jobs do not add a delay.

The [exploratory Shipping replays](Measurements/GpuPacing/trials.csv) tested fixed pacing (0), a 4–6 ms response range (1), a 5.5–7 ms range (2), a 350 microsecond minimum with the first range (3) and two initial rounds at full delay with the first range (4). The 5.5–7 ms range produced shorter requested pauses than the 4–6 ms range at both resolutions. It is enabled by default. The recorded pauses describe requested time. Windows timer wake-up and CUDA stream waits can add more time.

The final comparisons used the same [Shipping executable and DLL](Measurements/GpuPacing/binaries.sha256) on the RTX 4090. Both modes kept two workers, stream waits and the same mesh quality. The first series at [1440p](Measurements/GpuPacing/results.csv) and [1080p](Measurements/GpuPacing/1080/results.csv) ran fixed, adaptive, adaptive and fixed. The second series at [1440p](Measurements/GpuPacing/repeat.csv) and [1080p](Measurements/GpuPacing/1080/repeat.csv) reversed the sequence. The summaries for [1440p](Measurements/GpuPacing/summary.csv) and [1080p](Measurements/GpuPacing/1080/summary.csv) pool four runs per mode at each resolution. Frame statistics cover steps 1–19 including tree edits. Latency covers the first 13 terrain actions per run, 52 per mode per resolution. Each group recorded 856 worker pause decisions.

| Metric | 1440p fixed | 1440p adaptive | 1080p fixed | 1080p adaptive |
| --- | ---: | ---: | ---: | ---: |
| Mean requested pause | 1,000 µs | 579 µs | 1,000 µs | 247 µs |
| Adaptive meshing, median | 97.52 ms | 96.06 ms | 91.54 ms | 87.34 ms |
| Dispatch through collision, median | 135.64 ms | 132.95 ms | 127.27 ms | 125.00 ms |
| Dispatch through collision, p95 | 158.46 ms | 153.58 ms | 146.73 ms | 138.91 ms |
| Dispatch through render fence, median | 149.14 ms | 147.06 ms | 137.66 ms | 136.36 ms |
| Edit frame p95 | 8.46 ms | 8.90 ms | 7.06 ms | 7.70 ms |
| Edit frame p99 | 9.66 ms | 9.94 ms | 7.89 ms | 8.49 ms |
| Frames over 8.33 ms | 80 / 1,206 | 101 / 1,155 | 5 / 1,359 | 22 / 1,235 |
| Frames over 10 ms | 7 | 9 | 0 | 0 |

Adaptive pacing reduced median edit latency in all eight comparisons by run number. Each also had a higher frame p95. Fixed pacing remains the smoother choice for these replays, especially for a 120 Hz target. The measured latency improvement is small compared with the drop in requested pauses because work overlaps and the CUDA stream waits remain in place.

The [feedback audit](Measurements/GpuPacing/feedback.csv) checked every recorded edit-frame target against the two most recent GPU samples, allowing for rounding in the CSV. In the adaptive runs, 372 of 856 decisions at 1440p and 76 at 1080p fell in sampling intervals where every request was 1 ms. Some intervals combined requests at different targets. Each replay covered 580 partitions across 59 batches with 23 paired batches. There were no transfer fallbacks or host geometry uploads. Use `./Tools/CompareAdaptiveWorkers.ps1 -GpuPacing` with optional `-Height 1080` and repeat with `-Reverse`. Set `SDF_GPU_PACING=0` before launch to restore fixed pauses.

All [eight native suites](Measurements/GpuPacing/native.txt) passed, including the [controller test](Native/PacingTests.cpp) and 3,407,872 GPU distance comparisons. The separate checked replays at [1440p Shipping](Measurements/GpuPacing/Check/transfer.csv) and [1080p Development](Measurements/GpuPacing/Development/transfer.csv) passed transfer validation, [collision and water checks](Measurements/GpuPacing/Check/edits.csv) and [landing and undo](Measurements/GpuPacing/Check/edit.json). Each exercised 39 worker collision builds. [Lighting](Measurements/GpuPacing/Lighting/result.txt) and [tree restoration](Measurements/GpuPacing/Lighting/TreeUndo.txt) passed. Fixed-camera differences across schedules were 0.54–0.61 levels per channel out of 255 at [1440p](Measurements/GpuPacing/images.csv) and 0.57–0.58 at [1080p](Measurements/GpuPacing/1080/images.csv).

## Incremental terrain remeshing

The [session history](Native/Remesh.cpp) stores up to 36 recent adaptive chunk versions, capped at 192 MiB of retained CUDA buffers. Workers can also hold temporary allocations and references during a build. On a miss with less than 512 MiB free the session drops retained entries and rebuilds. The cache is limited to partitioned GPU jobs at coarse spacing of at least 0.20 blocks without Flexi polishing. Full metrics and the standalone reference path bypass it.

An exact match compares the chunk's terrain and halo, material and finish data, ordered shapes and voxel operations, vertical bounds and refinement settings. It reuses the CUDA triangle export before clipping. Each consumer still clips the mesh, updates trees and tile offsets, generates collision and submits render geometry. The [transfer test](Native/TransferTests.cpp) makes a boundary cut and compares the restored vertices and indices byte for byte on undo, redo and a repeat request.

For a single appended union, subtraction or voxel operation, the [coarse solver](Native/CellReuse.cuh) can reuse unaffected positions, normals and materials. Each eligible single-sheet cell stores a radius covering the distance from the lattice corner to every query plus the absolute field value there. That includes projection trials and gradient probes. A new shape must clear this radius plus its blend distance and a conservative margin to pass the evaluator's distance rejection test at every sample. Voxel operations use their own 1.25-block margin. Reuse requires a matching coordinate, terrain, lattice origin, settings and ordered input prefix. Collisions in the lookup table cost a missed reuse opportunity. Surface marking, the manifold decider, connectivity, adaptive refinement and export still run across the chunk on a new edit. Earlier insertions, changed heightfields and ambiguous cases fall back to fresh solves.

In the [checked 1440p Shipping run](Measurements/Incremental/Check/reuse.csv), 20 adaptive requests used full builds, 13 used partial builds and 40 matched a previous export. Of 157,495 coarse vertices in the partial builds, 143,964 (91.4%) qualified for reuse. Recomputing those candidates gave zero bit differences in position, normal or material. The [1080p Development run](Measurements/Incremental/Development/reuse.csv) exercised normal reuse with transfer and collision checks. Peak sampled history was about 145 MiB. The exact hit count includes returning to streamed areas.

### 1440p Shipping replay

The RTX 4090 ran [four replays](Measurements/Incremental/results.csv) and [four in reverse order](Measurements/Incremental/repeat.csv) on the [same binaries](Measurements/Incremental/binaries.sha256) using two eligible workers and GPU pacing. Only `SDF_INCREMENTAL` changed. Checks and tracing were off during timing. The [action breakdown](Measurements/Incremental/actions.csv) uses the first 13 terrain commands per run, including seven undo, redo or load commands. Latency ends at collision replacement. Each history action matched all requested adaptive exports.

| Median time to collision replacement | Samples per mode | Full rebuild | Incremental |
|---|---:|---:|---:|
| All terrain edits | 52 | 134.5 ms | 55.7 ms |
| Undo, redo and load | 28 | 131.8 ms | 42.0 ms |
| All new edits | 24 | 138.1 ms | 113.2 ms |
| Mine and place | 12 | 135.5 ms | 110.4 ms |
| Cut and add | 12 | 144.9 ms | 145.8 ms |

The replay favors history reuse. Mean latency across all terrain edits fell from 128.5 to 79.9 ms, while the 95th percentile barely moved from 151.5 to 150.4 ms. Mine and place also benefited from matching an unchanged neighboring partition. For cuts and additions, the median summed kernel time fell from 98.4 to 96.6 ms, but elapsed adaptive time rose from 104.7 to 108.4 ms. Caching adds allocations and copies on misses. The current implementation does not speed up fresh brush strokes end to end. The [next experiment](#incremental-adaptive-refinement) reuses adaptive refinement work outside changed regions while preserving shared edges and split decisions.

In the [pooled frame data](Measurements/Incremental/summary.csv) for steps 1–19, edit-frame p95 fell from 10.14 to 9.29 ms. Frames over 10 ms fell from 64 of 1,100 to 18 of 788. The worst observed frame rose from 12.63 to 13.29 ms. Different run lengths reflect earlier edit completion. Every timing run completed 59 transfers covering 580 partitions without a fallback or a host geometry upload. Cross-mode camera comparisons averaged 0.35 to 0.58 levels per channel out of 255 in the [first](Measurements/Incremental/images.csv) and [reverse](Measurements/Incremental/repeat-images.csv) series.

[All eight native tests](Measurements/Incremental/native.txt) passed. The [single-worker transfer test](Measurements/Incremental/serial.csv) and the tile parity test with reuse disabled also passed. The separate [Shipping transfer check](Measurements/Incremental/Check/transfer.csv) and [Development transfer check](Measurements/Incremental/Development/transfer.csv) each covered 39 worker collision builds. [Landing and undo](Measurements/Incremental/Check/edit.json), [lighting](Measurements/Incremental/Lighting/result.txt) and [tree restoration](Measurements/Incremental/Lighting/TreeUndo.txt) passed. The native and packaged DLLs have the same SHA-256 digest. See the [runtime notes](README.md#incremental-terrain-remeshing) for reproduction commands.

## Incremental adaptive refinement

The [CUDA launcher](Native/RuntimeRefine.inl) now separates the cost of deciding which edges to split from the cost of projecting a new vertex. [Runtime generation](Native/GenerateLaunchers.py) derives both kernels from the pinned source. All 63 reference files remain unchanged.

- In the first round, a single appended operation can reuse the error, split parameter and flags of an ordered edge. Both single-sheet endpoints must match solved cells from the same preceding chunk version. The [score lookup](Native/Refinement.cuh) also checks a radius covering every field sample, including seam bisection. Reversing the endpoints or losing a slot to a collision causes a fresh evaluation. Vertex motion in later rounds requires fresh scores.
- The full centroid checks, triangle votes, prefix scan and chunk budget still decide which edges split. Only the winners need projection, orientation tests and fallback projection. They use current incident faces and finish before topology changes. Four lanes share each tetrahedral gradient, one sample per lane, and combine the samples in the original order. Each warp handles eight selected edges.
- Each round starts with a full flip pass. Flipping a diagonal invalidates that edge and the four surrounding edges. Subsequent passes reevaluate these, positive gains and candidates that the duplicate-edge test blocked. Other zero gains stay zero because local geometry, materials and normals have not changed. The global edge hash, triangle votes and vertex conflict checks still run.
- Each stored version can use 1.25 MiB for scores within the existing 192 MiB session limit. Compaction and verification reuse idle extraction buffers. Jobs without history storage keep the full evaluator.

### Replay comparison

[Four 1440p runs](Measurements/AdaptiveRefinement/results.csv) and [four in reverse order](Measurements/AdaptiveRefinement/repeat.csv) compared the previous and updated refinement schedules on the RTX 4090 with the [same Shipping executable and DLL](Measurements/AdaptiveRefinement/binaries.sha256). Both modes retained coarse and export reuse, two workers and GPU pacing. Only `SDF_INCREMENTAL_REFINE` changed. Counters and verification were disabled during timing. The [action breakdown](Measurements/AdaptiveRefinement/actions.csv) groups the first 13 terrain edits per run. Each group of 52 includes 28 undo, redo or load actions that bypass refinement in both modes.

| Mean time for cuts and additions, 12 per mode | Previous | Incremental |
|---|---:|---:|
| Summed CUDA stage spans | 96.67 ms | 88.19 ms |
| Adaptive batch elapsed | 103.16 ms | 95.03 ms |
| Edit to collision replacement | 138.65 ms | 133.66 ms |
| Edit to render fence | 152.84 ms | 148.30 ms |

[Individual brush timings](Measurements/AdaptiveRefinement/brush.csv) include two cuts and one addition per run. Each of the three commands improved on average. Mean adaptive time fell 7.9% and mean end-to-end collision latency fell 3.6%. The median for these brush edits went from 150.57 to 145.08 ms. Run-to-run variation was substantial. The improvement in adaptive time did not consistently translate into shorter edits across the replay.

| Edit to collision replacement | Samples per mode | Previous median | Incremental median | Previous mean | Incremental mean |
|---|---:|---:|---:|---:|---:|
| All terrain edits | 52 | 58.71 ms | 60.97 ms | 82.67 ms | 82.49 ms |
| New edits | 24 | 110.83 ms | 115.75 ms | 124.82 ms | 122.59 ms |
| Mine and place | 12 | 106.11 ms | 111.59 ms | 110.99 ms | 111.52 ms |
| Undo, redo and load | 28 | 45.93 ms | 46.47 ms | 46.55 ms | 48.12 ms |

In the [pooled results](Measurements/AdaptiveRefinement/summary.csv), terrain edit p95 went from 164.18 to 153.81 ms. Frame p95 during steps 1–19 went from 9.32 to 9.23 ms. Frames over 10 ms increased from 17 of 805 to 22 of 793. There is no clear frame pacing gain. Each replay covered 59 transfers and 580 partitions with no fallback or host mesh upload. Cross-mode fixed-camera samples differed by 0.55–0.57 levels per channel out of 255 across the [first](Measurements/AdaptiveRefinement/images.csv) and [reverse](Measurements/AdaptiveRefinement/repeat-images.csv) runs.

### Isolated seam cut

The [native timing tool](Tools/MeasureRefinement.ps1) starts a new session per sample, builds the workshop, cuts through a tile border and measures the east tile. Both modes keep coarse reuse. The measurements exclude Unreal and pacing waits. Each row uses six samples per mode in alternating blocks of four.

| Worker count | Median adaptive time before | After | Summed stage time before | After |
|---|---:|---:|---:|---:|
| [One](Measurements/AdaptiveRefinement/cuts1.csv) | 35.07 ms | 32.81 ms | 24.16 ms | 22.09 ms |
| [Two](Measurements/AdaptiveRefinement/cuts2.csv) | 28.47 ms | 28.73 ms | 26.90 ms | 23.29 ms |

Stage spans on different streams overlap. Paired wall time was essentially flat even with the shorter summed spans. During the repeated fixture runs, an unchanged ordinary tile occasionally uploaded source data again before any adaptive work. [Column comparison](Native/Geometry.cu) now compares all fields explicitly, excluding compiler padding. All 24 fresh sessions passed afterward.

Nsight Systems captured one complete single-worker transfer fixture per mode, including seven fresh or partial adaptive builds. Summed CUDA kernel time dropped from [77.45 ms](Measurements/AdaptiveRefinement/kernels0.csv) to [70.94 ms](Measurements/AdaptiveRefinement/kernels1.csv). Edge evaluation went from 18.68 ms to 12.01 ms including scoring, gathering and projection. Flip scoring itself rose from 21.50 to 22.79 ms. The second pass still has to finish the most expensive surviving candidates. The next profiling target is latency in those field queries.

The [first prototype](Measurements/Refinement/kernels1.csv) spent 12.87 ms projecting the sparse winners, often in a single thread block. Distributing the work across warps and sharing gradient probes reduced this to 4.98 ms in the final trace. A separate trial of grouped gradient evaluation for flip scores failed the bit comparison and was discarded. The shipped flip evaluator retains the original per-thread arithmetic.

### Correctness and reproduction

[Eight native suites](Measurements/AdaptiveRefinement/native.txt) passed. The [1440p Shipping audit](Measurements/AdaptiveRefinement/Check/reuse.csv) evaluated the reference and optimized paths on the same live mesh before topology changes. There were zero differences in coarse vertex data, edge errors, selected split positions and flags, or subsequent flip gains. The [audit counts](Measurements/AdaptiveRefinement/audit.csv) cover 20 full builds, 13 partial builds and 40 exact export hits.

| Work in the Shipping replay | Eligible | Reused or skipped |
|---|---:|---:|
| First-round edge scores on partial builds | 466,067 | 321,712 (69.0%) |
| Split projections across all rounds | 10,470,723 | 10,429,512 (99.6%) |
| Follow-up flip scores | 10,617,396 | 10,115,132 (95.3%) |

These counts describe avoided calculations in normal play. Validation runs the full evaluation as a separate check. The [1080p Development replay](Measurements/AdaptiveRefinement/Development/reuse.csv) exercised normal reuse with counters. Peak sampled history was 186.3 MiB, up from about 145 MiB. [Shipping](Measurements/AdaptiveRefinement/Check/transfer.csv) and [Development](Measurements/AdaptiveRefinement/Development/transfer.csv) passed direct transfer, collision and water checks with 39 worker cooks each. [Landing and undo](Measurements/AdaptiveRefinement/Check/edit.json), [lighting](Measurements/AdaptiveRefinement/Lighting/result.txt) and [tree restoration](Measurements/AdaptiveRefinement/Lighting/TreeUndo.txt) passed.

See [runtime switches and test commands](README.md#incremental-terrain-remeshing). To reproduce the isolated measurements after a native build, run `./Tools/MeasureRefinement.ps1 -Workers 1` and repeat with `-Workers 2`. The output directory contains the raw logs and a CSV with 0 for the previous schedule and 1 for incremental refinement.

## Cross-engine workshop audit

The original CUDA field evaluator is already in the port. The [runtime generator](Native/GenerateLaunchers.py) reads the pinned [SDF evaluator](Native/Reference/src/sdf/SDFEval.cuh) and adds the verified box specialization and incremental refinement paths. All 63 imported files matched revision `42e47c5e3f129c525bd6b1292bd790d416a7a8da`. On this workload the large latency increase appears when the same DLL runs alongside the game. The earlier 2.22–2.64 ms Vulkan boundary result measured an ordinary terrain edit. It does not represent a four-chunk adaptive workshop cut.

### What matched

The [fixture](Tools/Parity/README.md) captures the 53-shape [workshop](Measurements/Parity/step0.sdf) with prefab trees. It uses nine 64-block tiles, 144 inner chunks and a one-chunk halo for 196 generated chunks. The original editor and runtime executed the same [13 actions](Measurements/Parity/actions.csv) including two cuts, one addition, two mining operations, one placement and seven history actions. The original editor independently selected the same dirty chunks for every fresh action. History uses the recorded [tile masks](Measurements/Parity/tiles.csv) to avoid comparing different invalidation scopes. All paths load the same full-precision [first-cut snapshot](Measurements/Parity/step1.sdf).

The private UE capture, original Vulkan fixture and standalone native replay matched [188 terrain records and 56 adaptive inputs](Measurements/Parity/inputs.csv) byte for byte. These include 44 edited chunk records and 39 edited adaptive inputs. Ordered shapes, voxel operations, field arrays, vertical bounds and all refinement parameters matched. The fresh actions covered 22 chunks including 19 adaptive chunks per run. No warm edit generated new source chunks. Parallel CUDA reductions can still produce slightly different triangles.

The December 13, 2026 timing runs used an RTX 4090, driver 621.40, CUDA 12.8, Win64 Release and UE 5.9 Shipping. The [packaged and standalone DLL hashes](Measurements/Parity/timing/binaries.txt) matched. Four rounds alternated the [execution order](Measurements/Parity/timing/order.txt). The renderers ran at 2560 × 1440 uncapped. Validation and profiler runs are separate. Each fresh-edit mean weights the six commands equally across 24 observations. History covers 28 observations. These samples describe this fixture on one machine.

### Where the time goes

[Adaptive mesh wall time](Measurements/Parity/timing/summary.csv) includes preparation, GPU waits, adaptive work and clipping. The brush and voxel columns separate new work from cached history. All values are milliseconds per command.

| Execution path | Brush | Mine or place | History | All fresh | [Range of four fresh means](Measurements/Parity/timing/runs.csv) |
|---|---:|---:|---:|---:|---:|
| Original Vulkan | 44.25 | 39.45 | 41.09 | 41.85 | 40.66–43.31 |
| Standalone DLL, one worker, reuse off | 41.17 | 35.58 | 36.95 | 38.37 | 36.75–40.23 |
| Standalone DLL, one worker, reuse on | 41.14 | 19.58 | 5.38 | 30.36 | 30.23–30.51 |
| Standalone DLL, two workers | 32.27 | 18.50 | 4.94 | 25.38 | 24.11–26.67 |
| Shipping, two workers, edit pacing off | 85.51 | 71.53 | 8.08 | 78.52 | 76.51–81.24 |
| Shipping, two workers, normal pacing | 97.79 | 79.84 | 9.06 | 88.81 | 87.20–90.54 |

The [Nsight Systems kernel trace](Measurements/Parity/kernels.csv) measures GPU work separately from host waits. In one single-worker replay per mode, total CUDA kernel time per fresh edit was 27.90 ms in Vulkan, 27.98 ms in the port without reuse and 17.96 ms with reuse. Flip evaluation took 8.12, 8.00 and 5.96 ms respectively. Edge evaluation took 7.31 and 7.24 ms on the full paths. The incremental path spent 1.63 ms scoring edges and 1.35 ms projecting splits. These kernels include field queries and other work. The traces do not isolate the cost of a single distance query. Summed stage spans in the regular CSVs include waits and can overlap across workers.

In the [Shipping samples](Measurements/Parity/timing/steps.csv), collision became ready after 124.50 ms on average. The mean time budget was 89.20 ms for meshing including 88.81 adaptive, 2.61 ms inside the CUDA-to-D3D12 transfer call, 18.97 ms for the remainder of conversion including worker collision and forest work, 2.16 ms for the swap and 11.55 ms for other work and waits. The longest individual worker cook averaged 12.25 ms. This overlaps conversion. The 51.38 ms cook window also overlaps later tiles. Adding either number again would double count. All 372 checked tile transfers in the twelve packaged runs succeeded with zero host mesh upload and zero validation readback. Collision still needs CPU geometry.

The swapchain fence was observed 13.22 ms after collision, or 137.72 ms from the command. The [Vulkan fixture](Tools/Parity/Vulkan.cpp) took 52.23 ms through a completed frame, including 1.44 ms of resident tile work, 6.32 ms of mesh submission and 2.49 ms drawing and waiting for the first frame. Vulkan updates ordinary GPU tiles at tile granularity and waits for idle between edits. Unreal keeps rendering and publishes replacement Chaos collision. The camera, lighting, synchronization and collision responsibilities differ. Neither endpoint measures physical display latency. The comparable quantity is the matched adaptive mesh wall time. Full visual and gameplay parity remains open.

### Rendering and scheduling controls

Moving from the isolated pair to uncapped Shipping with pacing off added 53.14 ms of adaptive wall time. Normal edit pacing added another 10.29 ms. With pacing, collision readiness took longer and [frame p95](Measurements/Parity/timing/frames.csv) fell from 8.59 to 7.78 ms during steps 1–14. The median reported GPU frame was 4.46 ms in the normal run.

In a separate [two-pair control](Measurements/Parity/control/summary.csv) with pacing disabled, limiting Shipping to 60 FPS cut adaptive time from 77.57 to 39.08 ms. Collision improved from 113.55 to 97.26 ms. The delay from collision to observed fence grew from 13.45 to 31.59 ms, leaving the full fence measurement at 127.00 versus 128.85 ms. The frame rate materially affects meshing. The cap also changes CPU scheduling and polling cadence, so this experiment cannot attribute the entire difference to GPU contention. A useful next test is to schedule render and CUDA work together while tracking collision publication and the fence at the same frame rate. Keep the existing game defaults for that comparison.

### Initial source generation

For the initial 196 chunks the original benchmark polling loop spent 52.59 ms in source preparation versus 122.41 ms in the isolated two-worker DLL. Initial adaptive wall time was 213.94 versus 193.46 ms. These exclude prefab catalog preparation, application startup and first presentation. The packaged replay has no separate uninstrumented source timer.

The [polling control](Measurements/Parity/poll.csv) rebuilt two private copies of the DLL with the same objects. Changing only the one-millisecond sleep in [populate](Native/Tile.cpp) to the reference benchmark's thread yield brought mean source time from 132.86 to 52.99 ms across four runs per mode. Yielding repeatedly can consume a CPU core. A completion signal or bounded wait is worth testing for streaming. This finding applies to initial generation and does not explain warm edits.

[Reproduction commands and column definitions](Tools/Parity/README.md) accompany the measurements. Production code, frame limits and pacing settings are unchanged.

## CUDA and Unreal scheduling

The [workshop audit](#cross-engine-workshop-audit) found two different delays. Initial source batches waited on a Windows polling timer. Warm edits generated no new source chunks, but rendering competed with adaptive CUDA work. The changes below keep the original geometry, material evaluation, resolution and lighting settings.

### Waiting for source data

The runtime now records a blocking event on the source stream immediately after its last device-to-host copy. The submitting worker sleeps until that event completes. Other streams can continue. The [runtime hook](Native/CMakeLists.txt) leaves the imported asynchronous source job implementation intact. Set `SDF_SOURCE_WAIT=0` to restore the old loop.

Across four [standalone runs per mode](Measurements/Scheduling/poll.csv), preparing the initial 196 chunks averaged 132.47 ms with the old sleep, 54.93 ms with repeated thread yields and 54.68 ms with the event. These figures exclude Unreal. The packaged game has different timer behavior, CPU load and GPU contention. Its source timing is reported separately.

### Coordinating the frame and worker schedules

[Unreal](Source/SdfCraft/SdfGameEngine.cpp) samples the active batch at the normal frame boundary. [TerrainStream](Plugins/SdfTerrain/Source/SdfTerrain/TerrainStream.cpp) requests 128 FPS only for fresh edits during adaptive meshing. The engine preserves a lower user limit. The native batch closes on normal return or exception. The next frame then uses the usual rate, including during collision preparation and publication.

[Paired workers](Native/RuntimeRefine.inl) skip the extra inter-round stream wait and timer only after Unreal takes over pacing for that batch and both recent GPU frames fit within 8.33 ms. Missing data, a heavy frame, a sample over 100 ms old or fixed worker pacing restores the old pauses. The large flip-pass synchronization, convergence checks and split counts stay in place. The [native tests](Measurements/Scheduling/native.txt) cover the handoff, expiry, restoration and isolation between batches.

The [first trial](Measurements/Scheduling/initial-summary.csv) applied 144 FPS during meshing and left all CUDA pauses in place. Frame p99 improved from 9.70 to 8.36 ms but the mean observed fence time stayed around 138.5 ms. The [single-run experiments](Measurements/Scheduling/pilots.csv) used normal pacing, disabled all optional waits (full), or kept only the flip-pass break (flip). The 128 FPS flip trial gave enough frame time to leave the large-pass precaution in place. The final policy adds GPU feedback to that trial.

### 1440p Shipping results

Four pairs of uncapped 2560 × 1440 replays alternated [run order](Measurements/Scheduling/order.txt) on the RTX 4090 with driver 621.40. Both modes used the same [Shipping executable](Measurements/Scheduling/game.sha256) and [production DLL](Measurements/Scheduling/dll.sha256). The comparison switches both the source wait and the frame scheduling together. No source chunks were generated during the measured edits. The [replay checker](Tools/Parity/scheduling.py) validates the original workshop actions, dirty masks and adaptive worker counts.

| [Measurement](Measurements/Scheduling/summary.csv) | Previous | Coordinated |
|---|---:|---:|
| Initial source preparation for 196 chunks | 87.04 ms | 84.41 ms |
| Forest ready | 714.60 ms | 719.12 ms |
| Fresh edit adaptive meshing | 87.05 ms | 78.98 ms |
| Fresh edit to collision | 123.17 ms | 111.91 ms |
| Fresh edit to observed swapchain fence | 136.90 ms | 126.17 ms |
| Editing frame p95 | 8.43 ms | 7.93 ms |
| Editing frame p99 | 10.15 ms | 8.22 ms |
| Editing frames over 8.33 ms | 41 of 745 | 3 of 691 |
| Editing frames over 10 ms | 8 of 745 | 0 of 691 |

Fresh edit values average 24 commands per mode, covering cuts, additions, mining and placement. Collision improved by 9.1% and the observed fence by 7.8%. The fence improved in [all four pairs](Measurements/Scheduling/runs.csv), by 5.98 to 15.46 ms. It includes the delay until the next game-thread observation. There is still a substantial gap to the Vulkan fixture, which waits for GPU idle and has different rendering and collision responsibilities.

Frame percentiles pool game tick intervals for steps 1–14 including history. The pooled p95 was sensitive to one slower baseline run. The individual p95 increased by 0.10–0.52 ms in three pairs. The individual p99 and worst edit frame decreased in every pair. The frame limit applied on 259 frames. Across the six fresh edit steps per replay, the workers requested 15 inter-round waits instead of 316, with 14.66 versus 152.77 ms in summed timer requests. Waits on parallel workers overlap. The source improvement in Shipping was much smaller than in isolation and forest arrival showed no improvement.

The private capture on this build matched all 188 terrain records and 56 adaptive inputs against Vulkan and standalone CUDA. Its [digest](Measurements/Scheduling/inputs.sha256) matches the [archived hashes](Measurements/Parity/inputs.csv). The [checked Shipping replay](Measurements/Scheduling/Check/edits.csv) compared 39 worker collision cooks with the engine cooker. All [59 direct transfers](Measurements/Scheduling/Check/transfer.csv) covered 580 partitions with zero host mesh upload. [Landing and undo](Measurements/Scheduling/Check/edit.json) passed. [Incremental validation](Measurements/Scheduling/Check/reuse.csv) checked 13 partial builds and 40 exact hits. A [separate 120 FPS run](Measurements/Scheduling/Cap120/play.csv) recorded zero temporary overrides. The [1080p Development replay](Measurements/Scheduling/Development/edit.json) passed the same transfer, cook, landing and incremental checks. Both packages contain the measured DLL.

Reproduce the measurements using [the scheduling commands](README.md#cuda-and-unreal-scheduling) and [standalone source comparison](Tools/Parity/README.md). For correctness, run `./Tools/TestEdits.ps1 -Configuration Shipping -Height 1440 -Replay -CheckTransfer -CheckCook -CheckRemesh`. Use a separate invocation with `-MaxFPS 120` and no validation flags for the user limit test.

## Pipelined terrain editing and collision publication

The [edit worker](Plugins/SdfTerrain/Source/SdfTerrain/TerrainStream.cpp) runs the command and up to two dirty tile builds in order on one native session. Previously the next game tick dispatched each build. For two tiles an owned snapshot lets Unreal start the first tile's conversion, welding, Chaos preparation, water and lighting while the session builds the second. The [shared buffer allocator](Native/Geometry.cu) excludes the first pending slot from the second transfer. This protects a completed CUDA upload that the game thread has yet to submit to D3D12.

The game thread queues the copies and stages both tiles together. All replacement collision shapes must be ready before the existing components are replaced in one tick. Tiles that leave the neighbourhood during the edit are discarded. Serial-worker mode and edits affecting more than two tiles keep the previous dispatch path. The first snapshot has a 32 MiB limit. Above it, the worker converts both tiles sequentially. [Reproduction instructions](README.md#pipelined-terrain-editing) include the switch for testing the prior dispatch path.

### 1440p comparison

Four pairs of 2560 × 1440 Shipping replays on the RTX 4090 alternated [execution order](Measurements/Pipeline/order.txt) with the same [game](Measurements/Pipeline/game.sha256), [native DLL](Measurements/Pipeline/dll.sha256), GPU feedback, 128 FPS edit limit and source completion event. Only `SDF_EDIT_PIPELINE` changed. Both paths used two adaptive workers where available. [The checker](Tools/Parity/scheduling.py) verifies the archived commands, dirty masks, distinct pending GPU slots, worker cooks, collision times and observed presentation fences.

| [Mean time per command](Measurements/Pipeline/pipeline.csv) | Previous | Pipelined |
|---|---:|---:|
| Fresh edit to collision | 114.53 ms | 97.77 ms |
| Fresh edit to observed swapchain fence | 130.28 ms | 111.74 ms |
| Cut or addition to collision | 121.49 ms | 105.65 ms |
| Mine or place to collision | 107.57 ms | 89.88 ms |
| Undo, redo or load to collision | 43.53 ms | 31.88 ms |
| Undo, redo or load to observed fence | 57.60 ms | 46.06 ms |

The fresh edit measurements cover 24 commands per mode. The 20 two-tile commands improved from 120.51 to 100.73 ms to collision. The four single-tile cuts changed from 84.62 to 82.97 ms. Overall, collision was ready 14.6% sooner, and the observed fence improved by 14.2%. The fence improved in [all four pairs](Measurements/Pipeline/runs.csv) by 15.95–20.35 ms. The game polls this fence after publication. It does not measure physical display latency.

All 36 two-tile edits overlapped CPU conversion with the second native build. For the 20 fresh two-tile edits, this overlap averaged 10.72 ms and the host snapshot cost 1.82 ms. For the 16 two-tile history operations, overlap averaged 5.23 ms. The intervals include host work and waits. The conversion sum includes the copy, and part of conversion coincides with meshing. The cook window begins at game-thread pickup, so moving more work before pickup shortens that window even if the individual cooks take the same time.

The [pooled frame measurements](Measurements/Pipeline/summary.csv) cover steps 1–14. The median tick interval rose from 5.36 to 5.98 ms. Frame p95 rose from 7.95 to 8.09 ms and p99 from 8.18 to 8.33 ms. Individual p95 increased in all four pairs. Five frames exceeded 8.33 ms in each mode, out of 705 previous and 560 pipelined frames. Neither recorded an edit frame over 10 ms. The edit window is shorter with the pipeline and contains a larger proportion of frames under the temporary limit. There is still a gap to the standalone Vulkan workload.

### Publication checks

All [eight native suites](Measurements/Pipeline/native.txt) passed. The [transfer test](Native/TransferTests.cpp) holds two completed buffers without submitting either and forces the allocator to wrap. The private Shipping capture, standalone CUDA and original Vulkan replay matched all 188 terrain and 56 field records. The [digest](Measurements/Pipeline/inputs.sha256) also matches the earlier [workshop inputs](Measurements/Parity/inputs.csv).

The separate [Shipping validation](Measurements/Pipeline/Check/edits.csv) compared 39 adaptive cooks against Chaos, checked [59 direct transfers](Measurements/Pipeline/Check/transfer.csv) covering 580 partitions and passed [landing and undo](Measurements/Pipeline/Check/edit.json). [Remeshing checks](Measurements/Pipeline/Check/reuse.csv) covered partial builds and cached history. The [host transfer and standard cooker](Measurements/Pipeline/Host/edits.csv) retained all 22 chained tile builds. [Single-worker dispatch](Measurements/Pipeline/Serial/edits.csv) used the original path throughout. The [1080p Development validation](Measurements/Pipeline/Development/edits.csv) passed the same GPU, cook, remeshing and landing checks as Shipping. The [tree test](Measurements/Pipeline/Tree/result.txt) restored the initial field after [mining](Measurements/Pipeline/Tree/TreeMined.txt) and [undo](Measurements/Pipeline/Tree/TreeUndo.txt).

Reproduce the performance runs with `./Tools/CompareScheduling.ps1 -Pipeline`. Run `./Tools/TestEdits.ps1 -Configuration Shipping -Height 1440 -Replay -CheckTransfer -CheckCook -CheckRemesh` separately for correctness. Use `-HostMesh -StandardCook` in place of those three checks for the host path. Set `SDF_ADAPTIVE_WORKERS=1` before an ordinary replay for serial dispatch. Run `./Tools/TestLighting.ps1 -Configuration Shipping -TreeProbe` for tree restoration.

## Adaptive CUDA transfers

The [Shipping comparison](Measurements/Contention/summary.csv) ran four pairs of the 2560 × 1440 workshop on the RTX 4090. The [order](Measurements/Contention/order.txt) alternates which mode runs first. Both sides used the same [game](Measurements/Contention/game.sha256), [DLL](Measurements/Contention/dll.sha256), graphics settings, 128 FPS edit limit, source waits, collision pipeline and adaptive mesh settings. The control sets `SDF_BATCH_SUBMISSION=0`. The default enables all three changes together. This experiment measures their combined effect.

| Measurement | Previous | Batched |
|---|---:|---:|
| Adaptive work per fresh edit | 76.60 ms | 64.26 ms |
| Fresh edit to collision | 97.93 ms | 86.70 ms |
| Fresh edit to observed presentation fence | 111.96 ms | 102.43 ms |
| History command to observed fence | 47.83 ms | 47.07 ms |
| Frame interval median | 6.31 ms | 5.91 ms |
| Frame interval p95 | 8.03 ms | 8.12 ms |
| Frame interval p99 | 8.30 ms | 8.37 ms |
| Frames over 8.33 ms | 5 of 562 | 8 of 510 |
| Frames over 10 ms | 0 | 0 |

Across 24 fresh edits per mode, adaptive time fell 16.1%, collision latency fell 11.5% and the observed fence arrived 8.5% sooner. [All four pairs](Measurements/Contention/runs.csv) improved fence time by 6.66–12.62 ms. This is a game-side fence observation. Physical display latency was not measured. [Single-tile and two-tile results](Measurements/Contention/pipeline.csv) both improved. Conversion overlapped the second build on all 20 fresh two-tile edits per mode.

Frame intervals cover steps 1–14. The median improved while tail intervals rose slightly. The slowest frame rose from 9.19 to 9.66 ms. For the fresh edit steps only, Unreal's reported GPU frame p95 fell from 8.11 to 7.79 ms and p99 rose from 9.40 to 10.07 ms. GPU samples lag submission and are distinct from tick intervals. These runs show a shorter edit window with some remaining frame time spikes.

### Transfer trace

The [Nsight Systems comparison](Measurements/Contention/trace.csv) uses separate profiled replays. It covers the 44 partitions between the ninth startup tile and the end of the 13 terrain commands. Both traces contain 16 scouts, 128 refinement rounds and 39 adaptive clip jobs including cached geometry. Worker durations sum CUDA API calls across threads. They include previous work queued on each stream, can overlap and cannot be added to estimate elapsed latency.

* [Scene upload](Native/SceneUpload.h) replaced 86 blocking calls with 16 asynchronous copies. Summed API time fell from 76.2 to 1.2 ms. Each worker owns its staging area. The scout's existing count read completes the upload before reuse.
* [History publication](Native/Remesh.cpp) waits for the first successful blocking clip or fallback export readback before exposing the device copy to another worker. This removes one explicit synchronization per new export. Other stream waits still depend on graphics timing.
* [Clipping](Native/Clip.cu) previously reserved 2,048 extra vertex and index pairs for skirts. Every adaptive partition in this trace exceeded the allowance. Adding another 5% of the input count reduced clip kernels from 117 to 78 and full readbacks from 78 to 39. Traffic fell from 216.5 to 111.8 MB. The 128 MiB cap and exact-size retry remain.

The largest measured outstanding wait is the 128 reads of 12-byte refinement counters. After batching, workers spent 234 ms summed inside these calls while the copies themselves occupied 0.24 ms. These reads include time waiting for the preceding kernels and GPU scheduling. Moving more split-budget and convergence decisions onto the GPU is a candidate for a separate experiment. The standalone Vulkan performance gap remains open.

Run `./Tools/CompareScheduling.ps1 -Contention` for the unprofiled comparison. For separate CUDA traces, run the Shipping executable under Nsight Systems with `--trace=cuda,nvtx --sample=none --cpuctxsw=none` and game arguments `-d3d12 -windowed -ForceRes -ResX=2560 -ResY=1440 -NoVSync -nosplash -unattended -nosound -SdfReplay -SdfEditTest=<absolute-output-directory>`. Use a separate directory per mode. Export both reports as SQLite and run `python Tools/Parity/contention.py before.sqlite after.sqlite trace.csv`.

### Adaptive transfer validation

All [nine native suites](Measurements/Contention/native.txt) passed. The [scene upload test](Native/SceneUploadTests.cu) checks alignment, payload bytes, worker storage reuse, empty edit lists and rejection of oversized voxel or primitive arrays. The separate transfer suite forces the exact-size clip retry and compares against CPU clipping. All 63 imported reference files matched the pinned source revision. The private Shipping capture, standalone CUDA and Vulkan agreed byte-for-byte on 188 terrain records and 56 field records. Their [input digest](Measurements/Contention/inputs.sha256) matches the [archived workshop](Measurements/Parity/inputs.csv).

The [Shipping check](Measurements/Contention/Check/edits.csv) covered 39 adaptive collision cooks and [59 transfers](Measurements/Contention/Check/transfer.csv) across 580 partitions. [Incremental checks](Measurements/Contention/Check/reuse.csv) recorded no cell, edge score, projection or flip errors. The [host mesh and standard cooker](Measurements/Contention/Host/edit.json), [single worker](Measurements/Contention/Serial/edit.json), [tree restoration](Measurements/Contention/Tree/result.txt) and [1080p Development check](Measurements/Contention/Development/edit.json) passed. The validation replays include extra work and are excluded from the performance comparison.

## GPU-driven adaptive refinement

The runtime now enables GPU-controlled rounds by default for incremental builds with at most two flip passes. `SDF_GPU_ROUNDS=0` restores host decisions. The [paired comparison](Measurements/GpuRounds/summary.csv) used one [Shipping executable](Measurements/GpuRounds/game.sha256) and [CUDA DLL](Measurements/GpuRounds/dll.sha256) at 2560 × 1440 on the RTX 4090. Both paths used batched transfers, the edit pipeline, the temporary 128 FPS limit and the same terrain, lighting and refinement settings.

### Results over eight pairs

Two four-pair runs alternated control and GPU order, with the second set renumbered 5–8 in the [combined archive](Measurements/GpuRounds/order.txt). Each mode covered 48 fresh edits. Frame statistics use pooled intervals for steps 1–14. The comparison is against the host branch in the same DLL. Earlier builds have different launchers and their timings are separate experiments.

| Measurement | Host control | GPU control |
|---|---:|---:|
| Adaptive work per fresh edit | 62.68 ms | 61.18 ms |
| Fresh edit to collision | 85.26 ms | 84.05 ms |
| Fresh edit to observed presentation fence | 100.98 ms | 99.14 ms |
| History command to observed fence | 47.16 ms | 48.68 ms |
| Frame interval median | 5.98 ms | 5.81 ms |
| Frame interval p95 | 8.36 ms | 8.22 ms |
| Frame interval p99 | 9.70 ms | 9.72 ms |
| Frames over 8.33 ms | 51 of 989 | 44 of 994 |
| Frames over 10 ms | 9 | 5 |

Adaptive time fell 2.4% on average and improved in six of [eight pairs](Measurements/GpuRounds/runs.csv). Mean collision and observed fence times fell 1.4% and 1.8%, each improving in five pairs. The fence measures game-side observation after publication. The [single-tile and paired-tile groups](Measurements/GpuRounds/pipeline.csv) both showed shorter average fresh edits. History took 1.51 ms longer on average, despite exact hits skipping refinement. The differences are small compared with run-to-run variation. There is no consistent frame p99 improvement and the Vulkan gap remains substantial.

The [first trial](Measurements/GpuRounds/Stride/summary.csv) used grid-stride loops across the scalar kernels. Adaptive time increased from 66.42 to 68.89 ms. [Extra blocks](Measurements/GpuRounds/Padded/summary.csv) reduced the serial tail, but p99 rose from 8.43 to 10.05 ms and that trial's control was slower than the previous build. Both trials are excluded from the final comparison. The selected implementation restores direct indexing for the scalar kernels and paces short groups of rounds.

Run `./Tools/CompareScheduling.ps1 -GpuRounds -Rounds 8` to repeat the unprofiled comparison. The script checks the workshop sequence, adaptive masks, worker counts, pipeline, direct transfers, collision publication and temporary frame limit.

### How the GPU controls refinement

[DeviceRounds](Native/DeviceRounds.cuh) stores live edge, triangle and vertex counts in each worker's idle half-edge sort buffer. The vote scan still determines split order. A single GPU thread reads its last live entry and limits the split count by the triangle budget and all three allocation capacities. The next kernels project and apply those splits before the counts advance. Each round sums the completed flip passes. No splits and no flips means convergence. A round with flips alone continues.

The [runtime launcher](Native/RuntimeRefine.inl) still submits kernels and handles graphics pacing. The [generated CUDA kernels](Native/GenerateLaunchers.py) read live sizes and skip geometry work after convergence. Dispatches already queued can still clear scratch, scan or run their guards. At a checkpoint the worker reads a 32-byte progress record. Small meshes normally check every two rounds. A large mesh retains the break after its first flip pass, using the latest known edge count. Paired workers also check when Unreal lacks recent frame headroom. The last read supplies exact counts and totals for collapse and export.

Each split adds three edges. The initial grid allows roughly 50% edge growth, bounded by the actual remaining capacity. Before a split would overflow that grid the GPU suspends the round without changing topology. The worker widens the grid once to the full allowed size, preserves scores and centroid boosts, then resumes at the votes. `SDF_TEST_ROUND_GROW=1` forces an initial allowance of zero for validation. The four-lane projection kernel processes additional candidates in whole warp strides. Neither launch sizing nor pacing changes resolution, split thresholds, iteration limits or triangle budgets.

### Readback and kernel measurements

Two separate [Nsight Systems traces](Measurements/GpuRounds/trace.csv) cover 16 rebuilt chunks, 128 refinement rounds and 39 adaptive clip jobs. Both paths evaluated the same number of rounds. The [kernel counts](Measurements/GpuRounds/kernels.csv) include guarded launches that skip geometry work.

| CUDA activity | Host control | GPU control |
|---|---:|---:|
| 12-byte split and flip reads | 128 | 0 |
| 4-byte reads including extraction and export | 76 | 48 |
| 32-byte progress reads | 0 | 59 |
| Worker time inside those three groups | 319.28 ms | 239.98 ms |
| Explicit per-thread stream synchronizations | 41 | 32 |
| Worker time in those synchronizations | 55.27 ms | 98.86 ms |

The 48 remaining four-byte reads cover the active block, edge and export counts for 16 chunks. Excluding those, refinement went from 156 count reads to 59 progress reads, a 62% reduction. Some waiting moved to the remaining stream synchronizations. The largest summed GPU kernel time was edge flip evaluation at 49.62 and 63.69 ms respectively. These times include scheduling effects during rendering. Worker and kernel intervals overlap and are summed across threads or streams. They cannot be added to predict elapsed edit time.

For CUDA profiling use the [workshop trace instructions](#transfer-trace) with `SDF_GPU_ROUNDS=0` and then `SDF_GPU_ROUNDS=1`, leaving batched uploads enabled. Run `python Tools/Parity/contention.py before.sqlite after.sqlite trace.csv kernels.csv` to extract both tables.

### GPU round validation

All [ten native suites](Measurements/GpuRounds/native.txt) passed. [Device round tests](Native/DeviceRoundTests.cu) cover a growing mesh, a flip-only round, convergence, queued work after convergence, allocation limits and odd triangle budgets. The D3D12 transfer suite forces a grid expansion as well as a clip retry.

The first full forced-growth replay found three projection flag differences. An already queued validation copy overwrote the original projected crease flags while the grid was suspended. The [guarded snapshot](Native/Refinement.cuh) now preserves those flags. This change affects only verification. The [timed DLL](Measurements/GpuRounds/dll.sha256) predates the validation fix. The [installed DLL](Measurements/GpuRounds/validated.sha256) passed the [forced retry](Measurements/GpuRounds/Grow/reuse.csv) with 41,208 checked projections and the [ordinary check](Measurements/GpuRounds/Check/reuse.csv) with 41,165. Both reported zero errors for cells, scores, projections and flips.

Each checked Shipping replay covered [39 adaptive cooks](Measurements/GpuRounds/Check/edits.csv) and [59 direct transfers](Measurements/GpuRounds/Check/transfer.csv) over 580 partitions. [Standard collision with host geometry](Measurements/GpuRounds/Host/edit.json), [serial dispatch](Measurements/GpuRounds/Serial/edit.json), [tree restoration](Measurements/GpuRounds/Tree/result.txt) and [1080p Development](Measurements/GpuRounds/Development/edit.json) also passed. Use `./Tools/TestEdits.ps1 -Configuration Shipping -Height 1440 -Replay -CheckRemesh -CheckCook -CheckTransfer` with and without `SDF_TEST_ROUND_GROW=1` to exercise both paths.

All 63 imported reference files matched the pinned commit. The [input digest](Measurements/GpuRounds/inputs.sha256) matches the [archived inputs](Measurements/Parity/inputs.csv) across Unreal, standalone CUDA and Vulkan for 188 terrain and 56 field records. This comparison covers inputs. Atomic operations can change mesh output order across runs.

## Adaptive edge flip evaluation

The default remains scalar scoring. To try parallel follow-up scoring set `SDF_WARP_FLIPS=1` before launching. The opt-in also lets paired workers skip the large-mesh wait after the first flip pass on even-numbered rounds (counting from zero) when Unreal is pacing the edit and two recent GPU samples show headroom. The original waits remain when the signal is missing or stale, when graphics is busy and for single-worker builds. The [launcher](Native/RuntimeRefine.inl) keeps the existing count checkpoints and all mesh quality settings.

### Shipping results

The [six alternating pairs](Measurements/Flips/summary.csv) compare the scalar control to the warp evaluator with the revised schedule. Both use the same [game](Measurements/Flips/game.sha256), [CUDA DLL](Measurements/Flips/dll.sha256), GPU round decisions, batched transfers, edit pipeline, 128 FPS edit limit and 2560 × 1440 output on the RTX 4090. The measurements cover 36 fresh edits per mode. Pooled frame statistics use workshop steps 1–14.

| Measurement | Scalar | Warp and revised waits |
|---|---:|---:|
| Adaptive work per fresh edit | 62.93 ms | 67.84 ms |
| Fresh edit to collision | 85.89 ms | 91.03 ms |
| Fresh edit to observed presentation fence | 102.14 ms | 105.59 ms |
| History command to observed fence | 50.21 ms | 48.71 ms |
| Median frame interval | 6.10 ms | 6.18 ms |
| Frame interval p95 | 8.73 ms | 8.13 ms |
| Frame interval p99 | 10.86 ms | 9.09 ms |
| Frames over 8.33 ms | 52 of 740 | 17 of 790 |
| Frames over 10 ms | 14 | 4 |

The warp mode improved frame p95 and p99 in five of [six pairs](Measurements/Flips/runs.csv), while collision took longer in every pair. The [30 two-tile edits](Measurements/Flips/pipeline.csv) averaged 95.37 ms to collision against 87.83 ms for the control. The six single-tile edits averaged 69.31 against 76.18 ms. This small subgroup showed the opposite result in the [first experiment](Measurements/Flips/Separate/pipeline.csv). The presentation fence is a game-side observation. These results do not establish physical display latency or an overall gameplay speedup.

### Where time went

Each refinement round first evaluates the live edges. If that pass changes the mesh, the next pass rechecks a compact list of affected edges, positive gains and possible duplicate diagonals. On the original [1440p Shipping trace](Measurements/Flips/Separate/kernels.csv), the full and compact scalar evaluators took 29.83 and 29.37 ms respectively across 128 launches apiece. A thread handling one surviving edge can perform 22 sequential field queries, even when most of the GPU has already finished.

The [new evaluator](Native/FlipSamples.cuh) gives one compact edge to a warp of 32 CUDA threads. It rejects severe slivers before sampling. Sixteen lanes evaluate the four tetrahedral gradients. Six more cover the two diagonal midpoints and four triangle centroids. The warp shares those distances and lane zero writes the gain and duplicate marker. The [generator](Native/GenerateLaunchers.py) takes the topology checks, material rules and final gain calculation from the same source as the scalar evaluator. The dense first pass remains scalar. The GPU list can exceed the launch grid, so each warp advances by the grid width until its candidates are exhausted.

In the separate [initial trial](Measurements/Flips/Separate/summary.csv) this reduced the follow-up kernel total from 29.37 to 3.76 ms and combined flip evaluation from 59.20 to 31.96 ms. Yet adaptive time in eight unprofiled pairs increased from 64.61 to 66.68 ms. The observed presentation fence took 109.64 ms against 105.50 ms in the control. [Summed time in progress reads](Measurements/Flips/Separate/trace.csv) increased from 170.11 to 221.06 ms in those traces. These calls wait on prior work. Worker and GPU times overlap and include scheduling effects, so the figures do not directly predict elapsed latency.

### Isolated replay

With rendering and pacing disabled the [six native pairs](Measurements/Flips/Native/runs.csv) averaged 22.47 ms per fresh edit on the scalar path and 21.97 ms with cooperative scoring. The new path was faster in four pairs. Each process used the same two-worker configuration, scene inputs and edit sequence. Run `./Tools/Parity/build.cmd native` and then `./Tools/Parity/FlipBench.ps1 -Directory <audit-directory> -Rounds 6` using a workshop audit containing `auditUE/tiles.csv` and `auditUE/step1.sdf`.

### Edge flip validation

The [installed DLL](Measurements/Flips/validated.sha256) switches the new mode to opt-in after the timing runs. The [final package traces](Measurements/Flips/kernels.csv) confirm that an unset switch leaves 128 dense and 128 compact scalar launches. Enabling the mode reduced the follow-up total from 33.95 to 5.87 ms across those 128 passes. The unchanged dense pass varied from 27.26 to 37.10 ms, bringing combined flip time from 61.21 to 42.97 ms. [Stream synchronizations](Measurements/Flips/trace.csv) fell from 32 to 23, while progress reads increased from 60 to 67. These are separate profiled runs of the same workshop edit window, excluded from the paired game measurements.

All [eleven native suites](Measurements/Flips/native.txt) passed. The new [stress test](Native/FlipTests.cu) links both production kernels. It reverses the candidate list and exercises multiple candidates per warp, material seams, invalid edges, blocked diagonals and zero previous flips. The [65,544 comparisons](Measurements/Flips/stress.txt) matched score bits and invalidation flags.

In the [checked Shipping replay](Measurements/Flips/Check/reuse.csv) the compact list contained 502,037 of 10,617,753 possible follow-up edges (4.73%). The runtime compared optimized gains against scalar evaluation on the same live mesh before voting. It found zero differences, including for reused gains. The [forced grid expansion](Measurements/Flips/Grow/reuse.csv) also passed.

The [default Shipping path](Measurements/Flips/Default/edit.json), [single worker](Measurements/Flips/Serial/reuse.csv), [host geometry with standard cooking](Measurements/Flips/Host/edit.json), [tree restoration](Measurements/Flips/Tree/result.txt) and [1080p Development replay](Measurements/Flips/Development/reuse.csv) passed. Shipping checked [39 adaptive cooks](Measurements/Flips/Check/edits.csv) and [59 direct transfers](Measurements/Flips/Check/transfer.csv) covering 580 partitions. The [cross-engine digest](Measurements/Flips/inputs.sha256) matched the archived 188 terrain and 56 field inputs from Unreal, standalone CUDA and Vulkan. All 63 imported reference files matched the pinned commit.

Run `./Tools/CompareScheduling.ps1 -Flips -Rounds 6` for the Shipping comparison. Use the [trace procedure](#transfer-trace) with `SDF_WARP_FLIPS` unset and then set to `1`, keeping GPU rounds and batched transfers enabled. Run `python Tools/Parity/contention.py before.sqlite after.sqlite trace.csv kernels.csv`. The block width column separates dense and compact scalar calls.

## CUDA submission and graphics queue synchronization

The default now uses CUDA Graphs for small adaptive meshes and allows two rounds per worker between progress checks during play. I selected it for faster fresh edits. Frames at the slow end of the distribution were slightly longer. The gap to standalone meshing remains open.

The 2560 × 1440 Shipping workshop ran on the RTX 4090 with scalar flip scoring, GPU round control, two workers, pipelined edits and a 128 FPS limit during active edits. Each pair used the same game and DLL with queued submission off and on, alternating order by pair. Times below are milliseconds. Collision and the swapchain fence are measured from edit dispatch. The fence is sampled by the game thread and does not measure physical display latency. Frame percentiles cover the edit sequence including history actions.

| Two-round comparison | Previous | Queued |
|---|---:|---:|
| Fresh adaptive work | 62.11 | 58.21 |
| Fresh collision ready | 88.18 | 82.42 |
| Fresh presentation fence | 105.85 | 100.59 |
| History presentation fence | 54.36 | 52.22 |
| Frame p95 | 9.31 | 9.41 |
| Frame p99 | 10.71 | 10.96 |
| Worst frame | 13.02 | 12.06 |

### Submission and buffer reuse

Each [worker](Native/RuntimeRefine.inl) seeds the first round with ordinary kernel launches. For a small grid, it captures the next round in a [CUDA Graph](Native/RoundGraph.cuh) on its own per-thread stream. The graph lives for one mesh. The changing split budget, counts and convergence state stay in device memory. With pacing enabled, a mesh at or above 45,000 edges uses explicit launches so that graphics still has a break between flip passes. A grid expansion retires graph replay for the rest of that job. The host controller and the incremental verification path keep their individual stage timings. Queued GPU refinement reports one elapsed span, which can include pacing delays. Do not treat the sum of overlapping worker spans as GPU busy time.

The [geometry stream](Native/Geometry.cu) records a timing-disabled event after staging all clipped vertices and indices. Each [clip worker](Native/Clip.cu) can count and scan the next partition before making its stream wait for the previous read of that partition. A growing allocation must finish the read before freeing storage. The session has one ordered transfer stream, so later records cover all earlier reads. Verification and mixed host copies retain the blocking path. Error cleanup drains unfinished reads.

Unreal still waits for the odd CUDA fence value before copying the shared resource and signals the following even value after its last copy. Held leases stay out of the reuse pool. This change removes a CPU synchronization before packing and keeps the ownership exchange between APIs intact.

### Queue depth trials

With only aggregate timing and the stream dependency enabled, [four alternating pairs](Measurements/Submission/Events/summary.csv) showed 1.16 ms less adaptive work per fresh edit. The fence was effectively unchanged at 99.25 versus 99.43 ms and frame p99 increased from 9.72 to 10.73 ms. In the [separate profile](Measurements/Submission/Events/trace.csv) explicit transfer stream synchronizations fell from 27 to 5. The remaining five verify the ordinary geometry column counts. The new path issued 34 stream waits on the workers. Four growing allocations still used a host event wait.

Allowing two small rounds per worker with graph replay improved [fresh presentation](Measurements/Submission/TwoRounds/summary.csv) from 105.85 to 100.59 ms in aggregate, winning [four of six pairs](Measurements/Submission/TwoRounds/runs.csv). Adaptive time fell from 62.11 to 58.21 ms and collision from 88.18 to 82.42 ms. The [two-tile edits](Measurements/Submission/TwoRounds/pipeline.csv) accounted for the gain. Frame p95 and p99 went from 9.31 and 10.71 ms to 9.41 and 10.96 ms. Both modes had 20 frames above 10 ms. These trials ran at different times. Use the control in each block for comparisons.

Requiring a progress check after every small round also improved [fresh collision and presentation](Measurements/Submission/OneRound/summary.csv) across six pairs. Collision fell from 85.55 to 82.26 ms and the fence from 102.11 to 98.72 ms. Frame p99 increased from 10.27 to 10.51 ms and the worst frame reached 16.30 ms. Both graph trials improved the fence in four pairs. The two-round setting showed a larger gain against its own control with a similar p99 cost. This is a tuning choice based on short runs on one machine.

### Installed build trace

The [installed DLL](Measurements/Submission/validated.sha256) exposes the queue-depth switch and defaults to two rounds. The timings above use the binary recorded in each comparison folder. Separate Nsight Systems captures of the installed build used the [previous schedule](Measurements/Submission/ControlTrace/edit.json) and [unset defaults](Measurements/Submission/FinalTrace/edit.json). The CUDA trace covers 44 partitions across 13 actions, with 16 fresh jobs and 39 adaptive readbacks.

* Both runs executed [3,328 refinement kernels](Measurements/Submission/rounds.csv) over 128 rounds. Twelve graphs each ran seven times, for 84 rounds. Worker calls to `cudaLaunchKernel` dropped from 4,012 to 2,140, including the calls used for capture. The new path also issued 84 graph launches. Timing event creation fell from 1,120 to 128.
* The [API trace](Measurements/Submission/trace.csv) shows 27 explicit transfer stream synchronizations falling to five. The new path issued 33 worker stream waits and five additional host event waits. Both runs issued 22 external signals and 20 external waits. The 32 mid-flip breaks on large meshes stayed in place.
* Across streams, the sum of gaps between kernels within a round fell from 113.57 to 54.40 ms. Summed kernel spans increased from 204.33 to 237.72 ms, and gaps before rounds increased from 61.92 to 73.31 ms. Intervals can overlap across workers. These gaps include other GPU operations and scheduling delays. The combined DX12 trace stalled at startup and the Windows trace provided no separate graphics queue timeline. The data cannot isolate time blocked on graphics or attribute the gains to a specific D3D12 call.

Run `./Tools/CompareScheduling.ps1 -Submission -Rounds 6` to reproduce the unprofiled test. Use `-GraphRounds 0` or `-GraphRounds 1` for the other trials. For profiles, follow the [transfer trace procedure](#transfer-trace) with `--cuda-graph-trace=node` and `SDF_QUEUE_SUBMISSION=0` for the control, then clear the setting for the default. Run `python Tools/Parity/contention.py before.sqlite after.sqlite trace.csv kernels.csv rounds.csv`. The optional round report expects the fixed GPU workshop with eight rounds per job and no grid restart.

### Submission validation

All [12 native tests](Measurements/Submission/native.txt) passed. The [queued D3D12 test](Native/TransferTests.cpp) skips the staging verification readback and checks positions, materials and triangles from the graphics copy. It also covers pending and dropped leases, a seam cut, undo and redo.

The [Shipping graph replay](Measurements/Submission/Queued/edit.json) passed with [39 adaptive collision cooks](Measurements/Submission/Queued/edits.csv) and [59 verified transfers](Measurements/Submission/Queued/transfer.csv) covering 580 partitions. Transfer verification synchronizes staging to compare its contents. The unprofiled comparisons and the queued native test use the asynchronous path. The [incremental audit](Measurements/Submission/Check/reuse.csv) runs the individual kernels to check intermediate values and recorded no mismatches. [Forced grid growth](Measurements/Submission/Grow/edit.json), [one worker](Measurements/Submission/Serial/edit.json), [host geometry and cooking](Measurements/Submission/Host/edit.json), [tree restoration](Measurements/Submission/Tree/result.txt) and [1080p Development](Measurements/Submission/Development/edit.json) also passed.

The [cross-engine input digest](Measurements/Submission/inputs.sha256) matched all 188 terrain records and 56 field inputs from Unreal, standalone CUDA and Vulkan against the archive. All 63 imported reference files matched commit 42e47c5e3f129c525bd6b1292bd790d416a7a8da.

## Asynchronous refinement progress and readback

**Archived experiment.** The optional CUDA readback path and its launch switches have been removed. The timings, algorithms and validation below describe the experimental build. See [technical debt](TECHNICAL_DEBT.md) for the current decision.

In this experiment, asynchronous readback was opt-in. Both modes keep GPU round control, two-round CUDA Graph scheduling, scalar flips, paired workers, pipelined edits and the 128 FPS edit limit. The RTX 4090 ran [six alternating pairs](Measurements/Readback/runs.csv) at 2560 × 1440 in the same [Shipping binary](Measurements/Readback/game.sha256) with the same [benchmark DLL](Measurements/Readback/dll.sha256). All twelve replays passed. The benchmark contains 36 fresh edits per mode.

| [Workshop timings](Measurements/Readback/summary.csv) in ms | Blocking | Asynchronous |
|---|---:|---:|
| Adaptive work per fresh edit | 56.60 | 56.13 |
| Collision ready | 78.95 | 78.55 |
| Presentation fence | 96.08 | 95.59 |
| History fence | 49.59 | 48.74 |
| Frame p95 | 8.70 | 8.86 |
| Frame p99 | 10.45 | 10.23 |
| Worst frame | 11.11 | 45.60 |

The presentation fence improved in four pairs, averaging 0.49 ms sooner. Pair differences ranged from 7.46 ms sooner to 8.23 ms later. Frames over 10 ms fell from 14 of 684 to 10 of 668. The [longest frame](Measurements/Readback/After5/play.csv) occurred during step 5. Its recorded GPU sample was 3.88 ms, which is insufficient to identify a cause. The small average gain and variable frame cost do not establish a reliable improvement. The installed build defaults to blocking reads.

### Worker scheduling

Full-tile builds retain synchronous readback. Partial rebuilds can run up to two adaptive workers per session. Each experimental worker allocates an 8 MiB pinned host buffer and two timing-disabled CUDA events on demand. The same memory serves progress and geometry in disjoint phases. Allocation pressure or a clip larger than the cap uses the previous blocking copy. An exception drains the worker stream before any retry on a different thread.

For eligible small meshes the experimental launcher queues a 32-byte progress snapshot after each round. While the first copy is pending the CPU can submit a second round. It waits for the older event before reading that slot or submitting a third round. The newest record drains the pipeline on the final round, when graphics requires a pause, when the mesh reaches the large-grid threshold, or when a snapshot reports convergence or grid growth. The existing device guards protect topology if a successor was already queued. Growth replays the split with a wider scan and disables graph reuse. Large meshes retain the mid-flip pacing break.

Experimental clip readback queues one transfer for the header, vertices and indices. The CPU reserves vector capacity while the GPU emits and copies the result. Only the completed header determines output sizes. An undersized prediction still retries with the exact scanned size. History publication and collision use the completed copy.

### Transfer pressure

The first four-pair run was excluded. The [third asynchronous replay](Measurements/Readback/Initial/After3/transfer.csv) reported status `-6` during the fifth edit, an undo. Gameplay succeeded through the host fallback, which violated the direct-transfer benchmark. All three primary slots were unavailable and that tile did not fit the 2 MiB overflow limit. The [transfer pool](Native/Geometry.cu) now allows the two existing spill buffers to grow to 8 MiB each on demand. Both modes in the rerun use this change. Held leases and incomplete graphics fences still prevent reuse. The worker retains the host fallback if every eligible slot is occupied.

A second experiment enabled asynchronous copies for all builds. One [startup check](Measurements/Readback/Startup/edit.json) returned `landed=false`. The check combines the initial landing, grounded movement across the terrace seam and final height. The replay lacks the final player position and movement mode needed to distinguish them. The edit heights and transfer statuses were normal. The cause remains undetermined. That incomplete block was excluded. The installed version limits the change to partial terrain rebuilds and preserves the previous full-tile path. Neither gameplay checks nor comparison thresholds were relaxed.

Four timed asynchronous replays used the first spill buffer. In [After3](Measurements/Readback/After3/transfer.csv) it carried a 5,140,868-byte tile during undo. Each of the twelve successful replays completed all 59 transfers covering 580 partitions with zero host mesh uploads.

### Asynchronous readback trace

The [CUDA API comparison](Measurements/Readback/trace.csv) covers 16 fresh jobs, 128 refinement rounds and 39 clip transfers per mode in separate profiled replays of the benchmark DLL. Workers spent 166.03 ms in 66 blocking progress reads. The asynchronous path submitted 114 copies in 4.19 ms and spent another 147.75 ms waiting on the matching events. Rolling snapshots increase the copy count. The [event report](Measurements/Readback/waits.csv) matched 72 copies to waits with intervening launches. Twelve earlier copies retired through a later event on the same stream. Of the 39 clip copies, blocking calls took 74.37 ms in aggregate. Asynchronous calls took 2.00 ms with 44.20 ms of associated waits. GPU copy duration for that payload fell from 28.08 to 10.83 ms.

The report matches each record and wait by CUDA event generation. A blank wait indicates no direct wait on that generation. An intervening submission proves launch order only. These measurements sum work across threads and can overlap. They exclude allocation costs, event recording and other synchronization. Use the unprofiled comparison for end-to-end latency.

The original capture used the [transfer trace procedure](#transfer-trace) with CUDA graph node tracing. The [offline analyzer](Tools/Parity/contention.py) can still read the corresponding Nsight Systems SQLite exports.

### Readback validation

The [validation DLL](Measurements/Readback/validated.sha256) made asynchronous readback opt-in after the measured comparison. Both packages used that DLL at the time. All [12 native tests](Measurements/Readback/native.txt) passed. The experimental worker test checked successive field versions, isolated slots and oversized fallback. The [transfer test](Native/TransferTests.cpp) holds the three primary slots, fills the remaining two and verifies that a completely held ring refuses another transfer.

The [default Shipping replay](Measurements/Readback/Default/edit.json) and the [opt-in replay](Measurements/Readback/Queued/edit.json) passed. With transfer checks enabled, the launcher compares the latest completed progress snapshot to a direct read of the same device state before it can continue. The [incremental audit](Measurements/Readback/Check/reuse.csv) reported zero mismatches. [Grid expansion](Measurements/Readback/Grow/edit.json), [serial meshing](Measurements/Readback/Serial/edit.json), [host transfers and cooking](Measurements/Readback/Host/edit.json), [tree restoration](Measurements/Readback/Tree/result.txt) and [1080p Development](Measurements/Readback/Development/edit.json) passed.

The [audit digest](Measurements/Readback/inputs.sha256) matched 188 terrain and 56 field records from Unreal, native CUDA, Vulkan and the archive. The 63 pinned source files were unchanged.

## Unreal Insights edit profiling

[Explore the traces](Measurements/Insights/index.html) or inspect the [per-run metrics](Measurements/Insights/runs.csv). The strongest recurring frame stall was the game thread synchronizing with rendering. For fresh edits, most of the dispatch-to-collision interval was inside the worker. The two costs overlap because Unreal keeps submitting frames while building terrain.

The [capture list](Measurements/Insights/captures.csv) covers 18 packaged Development replays at 2560 × 1440 on the RTX 4090. Ten traced replays cover 130 terrain edits and 959 edit frames. Eight untraced runs provide controls. All passed gameplay and command, partition, lease and worker-cook checks. The [Development executable and CUDA DLL](Measurements/Insights/binaries.sha256) were identical across the runs. Only Development was restaged with the timing markers. The traces did not reproduce the earlier 45.6 ms Shipping frame. The longest edit frame here was 21.77 ms in an untraced run, so its cause is also unknown.

### Where the time goes

The [default trace means](Measurements/Insights/latency.csv) come from three captures, with 18 fresh edits and 21 history operations. These consecutive intervals use the event timestamps in milliseconds.

| Elapsed stage | Fresh | History |
|---|---:|---:|
| Dispatch to worker start | 0.03 | 0.07 |
| Worker start to return | 74.60 | 29.98 |
| Worker return to game-thread pickup | 3.37 | 4.17 |
| Pickup to start of publication, including polls | 4.27 | 4.10 |
| Publication to collision ready | 2.59 | 2.28 |
| Collision ready to observed swapchain fence | 23.49 | 22.56 |
| Total | 108.35 | 63.16 |

Inside the fresh worker interval, calls into the native mesher took 57.20 ms including 55.15 ms of adaptive work. The conversion tasks covered 26.70 ms with 13.49 ms overlapping the next native build. The longest Chaos cook per edit averaged 16.95 ms. The average remaining cook time after pickup was only 0.31 ms. Adding those durations would count work more than once. The fence starts on the tick after publication and is sampled on subsequent ticks. It includes scheduling and observation delay and cannot measure physical display latency.

### Slow frame evidence

Of 281 [default edit frames](Measurements/Insights/stalls.csv), 64 exceeded 10 ms. Those averaged 11.69 ms with 8.75 ms in `Sync_RenderingThread`. Within the same sample intervals the render thread spent 3.50 ms in `WaitForVisibilityTasks`, and workers spent 3.82 ms waiting for GPU occlusion queries. The three waits coincided for 2.34 ms on average, compared with 0.25 ms on frames at or below 10 ms. Game-thread terrain publication covered just 0.06 ms per slow frame. This overlap identifies a recurring wait chain. It does not prove that a specific CUDA kernel delayed an occlusion query.

The [longest traced frame](Measurements/Insights/Default1/stalls.csv), sample 213, lasted 15.94 ms. Game-thread render sync covered 13.67 ms and the three waits coincided for 4.69 ms. Neither Chaos cooking nor mesh publication intersected that sample. The [separate graphics track](Measurements/Insights/Default1/graphics.csv) lists inclusive GPU timer spans for the export window. GPU samples can lag the CPU, and nested GPU timers should not be added.

### Diagnostic comparisons

The [untraced control means](Measurements/Insights/summary.csv) use two alternating pairs per comparison. `Bare` identifies untraced Development runs. Frame percentiles use pooled frames from steps 1 through 14 including the save at step 2. Stage means use the six fresh edits in each replay.

| Untraced Development | Collision ms | Fence ms | Frame p95 ms | Frame p99 ms |
|---|---:|---:|---:|---:|
| Default readback | 80.54 | 100.94 | 11.28 | 12.23 |
| Asynchronous readback | 79.92 | 101.36 | 11.06 | 13.05 |
| One query frame | 86.70 | 111.19 | 13.49 | 16.35 |
| Two query frames | 87.86 | 108.20 | 11.06 | 11.98 |

In the three traced readback pairs, the asynchronous path reached the fence in 100.00 ms against 108.34 ms. The untraced pairs did not reproduce that gain. The optional path has since been retired.

In two traced pairs, increasing `r.NumBufferedOcclusionQueries` from 1 to 2 reduced the average query wait per edit frame from 2.03 to 0.62 ms and render visibility waits from 1.78 to 0.59 ms. The fresh fence increased from 102.34 to 112.35 ms, while the untraced comparison went the other way. The engine log confirmed the requested setting in each diagnostic run. The samples are short, and the controls varied between blocks. Compare each mode with its paired control. The data cannot isolate a fixed tracing overhead. Two query frames use older visibility information, which can cause visible errors on camera moves. No rendering defaults changed.

The [visibility comparison](#occlusion-query-buffering-and-visibility-synchronization) follows up on the query buffering trial. For lower edit latency, measure the remaining conversion work on the last tile and the time from collision publication to fence observation separately.

### Reproduction and checks

The [comparison runner](Tools/ProfileEdits.ps1) records all games before launching [headless Insights exports](Tools/TraceEdits.ps1). The current runner supports `-Comparison Occlusion`. The readback trial is archived. This archive combines both comparisons and includes an extra traced readback pair. [Analysis](Tools/Parity/insights.py) aligns each frame sample with its preceding marker, checks frame and edit intervals against the gameplay CSVs within 0.25 ms, and validates the 13 terrain commands against the pinned workshop. It computes the union of simultaneous spans for each timer, then intersects the three CPU wait tracks. The detailed export starts 100 ms before the first dispatch and ends 100 ms after the final terrain fence. [Report generation](Tools/Parity/insights_report.py) retains the original frame, edit, transfer and presentation CSVs alongside the derived metrics. The full local `Replay.utrace` files and large timing exports remain in the recorded capture directories.

## Occlusion query buffering and visibility synchronization

### Query depth with terrain occlusion enabled

The [Shipping results](Measurements/Occlusion/Shipping/summary.csv) cover six alternating pairs at 2560 × 1440. One frame uses the engine defaults. Two frames also set `r.Occlusion.ResetHoldsBufferedFrames=1`. UE 5.9's `SceneVisibility.cpp` ignores pre-reset queries for the extra frame after large camera moves and camera cuts. The comparison tests both settings as a unit. Normal movement can still reuse an older result. The [two initial pairs](Measurements/Occlusion/BuildOverlap/summary.csv) overlapped a Development build and were replaced as complete pairs before computing these figures.

| Shipping metric in ms | One frame | Two frames |
|---|---:|---:|
| Fresh adaptive work | 55.44 | 56.35 |
| Fresh dispatch to collision | 74.57 | 75.45 |
| Collision to observed fence | 14.33 | 16.85 |
| Fresh dispatch to observed fence | 88.90 | 92.30 |
| History dispatch to observed fence | 41.40 | 42.21 |
| Terrain frame median | 5.28 | 5.38 |
| Terrain frame p99 | 9.05 | 8.32 |
| Flight p99 including settling | 6.36 | 6.17 |
| Teleport p99 | 6.16 | 5.64 |
| Return p99 | 7.28 | 6.93 |
| Teleport from zero to nine live tiles | 166.54 | 164.49 |
| Return from zero to nine live tiles | 275.60 | 271.83 |

Two frames lowered terrain frame p99 in five of six [pairs](Measurements/Occlusion/Shipping/two_minus_one.csv) but delayed fresh fence observation in five of six. Frames above 8.33 ms fell from 18/674 to 6/682. Only one and two terrain frames respectively exceeded 10 ms. Each replay checked the pinned commands, masks and publication sequence, with 59 successful transfers covering 580 partitions and zero host mesh bytes. Terrain samples include the save in step 2. Forest edits are separate. Returning to nine live tiles measures streaming recovery, not whether those tiles drew correctly.

### Visibility waits in Unreal Insights

The [Development captures](Measurements/Occlusion/Insights/index.html) used two alternating traced pairs and two untraced pairs with terrain queries enabled. Across 194 and 215 traced terrain frames respectively, [worker occlusion waits](Measurements/Occlusion/Insights/stalls.csv) fell from 2.26 to 1.52 ms per frame. Render visibility waits fell from 2.09 to 1.43 ms and game-thread render sync from 4.75 to 3.91 ms. The simultaneous portion of the three waits was 0.89 and 0.93 ms. Adding these overlapping durations would overstate the potential saving.

All 24 traced fresh edits observed completion on the second poll. Publication to the next frame sample averaged 4.89 and 4.71 ms. That sample begins the swapchain fence. The interval from there to observation averaged 14.46 and 13.89 ms. The [traced fresh fence](Measurements/Occlusion/Insights/summary.csv) averaged 98.62 and 98.27 ms versus 98.35 and 99.81 ms untraced. These traces show no consistent change in poll count or fresh latency. They cannot explain a specific Shipping frame or measure physical display latency.

### Terrain disappearing behind the workshop

[Compare the original frames](Measurements/Occlusion/Visibility/index.html) through the arch and to the right of the building. During the 15 m sideways move, previously occluded partitions revealed sky instead of ground. The camera-cut guard did not cover this movement. The trees continued to draw above the gap. Turning off all queries removed it. Skipping occlusion queries only for [custom terrain proxies](Plugins/SdfTerrain/Source/SdfTerrain/SdfTileComponent.cpp) also removed it. Frustum culling, depth tests, instancing and hardware Lumen remain in place.

The replay captured 40 views twice at each depth and twice with hardware queries disabled, both [before](Measurements/Occlusion/Visibility/Before/visibility.csv) and [after](Measurements/Occlusion/Visibility/After/visibility.csv) the change. Each set includes four edit publications, tunnel and watchtower cuts, the workshop return, 21 moving views and a settled view after the distant trip. The 720p captures disable motion blur and anti-aliasing. Screenshot readbacks can change scheduling. No screenshot sequence contributes to timing results.

The [pixel check](Tools/CompareVisibility.ps1) counts a pixel when both repeats differ from both queries-off references by more than 96 summed absolute RGB levels, and each pair agrees within 30 levels. Counts include lighting and foliage differences. The extra mode-specific columns require agreement across all four outside captures. In the one-frame View095, the first count fell from 71,031 to 73 pixels. In the two-frame View096 it fell from 90,876 to 40. The strongest remaining two-frame cluster in View095 is a shrub on the left edge by the bridge. The one-frame capture includes it. Tests cover this camera path and cannot rule out artifacts at other speeds or in other scenes.

### Cost and decision

Keep one buffered query frame. The default now excludes terrain partitions from occlusion queries so a previously hidden patch cannot remove the ground. Independent tree and prefab components retain their queries. Two-frame buffering remains available with `-SdfOcclusionFrames=2`. The older terrain behavior is available with `-SdfTileQueries`.

[Four further Shipping pairs](Measurements/Occlusion/Terrain/summary.csv) compared the same executable at one frame. Compare these numbers within this block because the control timing changed between sessions.

| 1440p in ms | Terrain queries on | Terrain queries skipped |
|---|---:|---:|
| Fresh dispatch to collision | 78.42 | 79.16 |
| Fresh dispatch to observed fence | 95.12 | 97.14 |
| Terrain frame p99 | 10.06 | 11.16 |
| Flight median | 4.67 | 4.71 |
| Flight GPU median | 4.18 | 4.20 |
| Flight p99 | 6.81 | 7.05 |
| Teleport p99 | 6.89 | 6.86 |
| Return p99 | 8.64 | 8.18 |

Flight p99 increased in all four [pairs](Measurements/Occlusion/Terrain/protected_minus_queried.csv). The fresh fence differences ranged from −8.81 to +15.10 ms. Terrain frames above 10 ms increased from 5/453 to 14/446. The fix favors continuous terrain at the cost of submitting more geometry, particularly from behind occluders. Test conservative terrain query bounds or a camera-motion guard next. Require the hillside to remain visible on the same replay before restoring any terrain queries.

Use the [replay commands](README.md#occlusion-query-buffering) with the [comparison runner](Tools/CompareOcclusion.ps1) and [paired analysis](Tools/Parity/occlusion.py). To reproduce the initial diagnostic use `-TileQueries` with the normal depth comparison, visual replay and Insights runner. Early captures predate the `tileQueries` JSON field and used terrain queries throughout.

A final [Development replay](Measurements/Occlusion/DefaultDevelopment/edit.json) without query flags confirmed [one frame, scene queries enabled and terrain queries skipped](Measurements/Occlusion/DefaultDevelopment/occlusion.json).

## Workshop save and return

[Compare the 24 captures](Measurements/Journey/index.html) · [Shipping summary](Measurements/Journey/summary.json) · [All state comparisons](Measurements/Journey/comparison.csv) · [Image differences](Measurements/Journey/views.csv)

Both fresh Shipping journeys passed in four separate game processes. Each pair ran the [playthrough](Measurements/Journey/Run1/Create/result.txt), saved at 17:45, exited and [reloaded](Measurements/Journey/Run1/Reload/result.txt) the same temporary slot. The second process flew 200 m east, checked that the workshop, bridge, cove, tree and torch resources had unloaded, then returned. Both v4 saves had the same SHA-256 digest and neither changed during reload.

| Gameplay check | Observed in Shipping |
| --- | --- |
| Movement and collision | Grounded walks crossed the 64 m tile boundary at X = 0 and the 16 m chunk boundary at X = 16. A third walk passed through the new arch. |
| Editing | A cut lowered both sides of the tile seam by about 1.68 m. Undo restored both sides and redo cut both again. Three successive mining hits deepened the pit. Paint changed the terrace finish from 0 to 1. |
| Lighting | Removing the first torch's support changed its light from 13 to 0. Undo restored 13. Opening and closing the workshop roof changed skylight from 10 to 15 and back to 10. Both mounted torches survived reload and return. |
| Forest | The PrefabsV1 tree at (45, −314) with placement seed 3736337876 became a damaged replacement. Its neighbor at (36, −320) stayed instanced. |
| Water | Digging a covered passage left the water disconnected. Cutting the cove bank increased surface coverage from 2,737 to 2,813 cells. The bridge basin had 1,844 cells. The passage at (−37, −215, 42) stayed dry below the 42.4 m waterline. |

The original tunnel view looks into an open cut. The replay uses the workshop roof for the light shaft and digs a second, covered passage by the cove. The extra [underground view](Measurements/Journey/Run1/Reload/DryTunnel.png) shows its wall torch. Positions above use Unreal axes in metres with Z up.

Each snapshot has 72 values, including pick distance, collision distance, material and finish along 14 rays. Comparing each save with its reload and return, then comparing the two fresh saves, gave 360 checks. All passed. Only collision distances varied, in 26 comparisons by at most 0.17 mm. The allowed change is 2 cm for picks, 3 cm for collision, 1 mm for torch positions, 0.001 hours for the clock and four cells per basin. Other values must match exactly. Each ray also checks that the native pick and physical collision agree within 20 cm. Setting one returned torch channel to zero in a disposable copy correctly reported one failure with its stage, wall position and expected power.

The six fixed cameras capture at 1280 × 720 at save and after return. Mean absolute channel differences across the 12 pairs ranged from 0.282 to 3.6344 on a 0–255 scale. The cove had the largest fraction of pixels changing by more than 32 levels on average, 2.85%. Water, torch particles and lighting can vary between frames. The viewer records image changes for inspection separately from the state checks.

Run `./Tools/TestJourney.ps1` with the packaged game. The script exercises character movement and tool commands directly and leaves physical key and mouse bindings untested. It uses fresh slots under `Saved/Journey`. Keep this replay separate from frame timing. A [Development journey](Measurements/Journey/Development/summary.json) passed 144 comparisons. The [12 native tests](Measurements/Journey/native.txt) and the [ordinary 1440p Shipping replay](Measurements/Journey/EditControl/edit.json) with `-CheckTransfer -CheckCook` also passed.

## Streaming and rendering checks

[Compare the captures](Measurements/StreamingChecks/index.html) · [Development results](Measurements/StreamingChecks/summary.json) · [Shipping results](Measurements/StreamingChecks/Shipping/summary.json) · [Reproduction commands](README.md#streaming-and-rendering-checks)

### Streaming across negative coordinates

The [replay](Plugins/SdfTerrain/Source/SdfTerrain/StreamAudit.inl) drives three cycles per process. A four-command burst cuts across X = −64, undoes, redoes and saves. Another undo and load check both sides. The player teleports to the exact corner (−256, −320) before pickup of the next undo. The return interrupts the destination build, shrinks the radius from one to zero and then restores it. The window changes from 1280 × 720 to 960 × 540 and back. The final exit leaves one worker active or awaiting pickup and another command queued.

At a tile corner four centers can be equidistant. The player tile now wins that tie. In each [direct run](Measurements/StreamingChecks/Direct/events.csv), [host run](Measurements/StreamingChecks/Host/events.csv) and [recovery run](Measurements/StreamingChecks/Recovery/events.csv), six urgent dispatches chose the correct center. Six obsolete edit results and three streaming results were discarded. Thirty tiles were evicted. Each cycle restored nine complete tiles with 16 cooked partitions each. Fifteen two-tile edits published per run, with the two probes returning within 3 cm of the expected depths. Direct transfers reused slots on 61 of 69 batches. All three paths produced the same save digest.

An early test at (−64.05, −306.5) picked a leaf 2.32 m above collision. Prefab leaves can be mined but do not block the player. The replay chooses the first pair of unobstructed terrain rays before cutting. Here that was Y = −304.5. This preserves the independent check of native picking against Chaos without comparing two different surfaces.

The [WARP test](Measurements/StreamingChecks/adapter.txt) used a real D3D12 software adapter with no matching CUDA LUID. Startup can now select an available CUDA device for compute even when sharing is unavailable. The native transfer rejected WARP with code −2, returned no lease and left 1,920 host indices available in the first partition. The same session transferred on the matching device. The game avoids repeated sharing attempts after this mismatch. The separate packaged host run forces host upload. This does not exercise a physical dual-GPU laptop. [All native tests passed](Measurements/StreamingChecks/native.txt).

### Mesh lifetime

Retired components now release mesh data after destruction. A queued proxy retains its own shared reference until the renderer removes it. The stress test waits for render commands and checks weak references at each return. [First return](Measurements/StreamingChecks/Direct/result.txt) released 212 prior meshes, followed by 164 and 164. No retired mesh remained referenced at these checkpoints. Only this diagnostic forces a flush after each return.

| Development process | Working set before the change, MiB | Working set after the change, MiB |
| --- | --- | --- |
| Direct, with transfer and cook checks | 2194 → 2351 → 2501 | 1995 → 2056 → 2114 |
| Host upload | 2596 → 2820 → 3043 | 2435 → 2504 → 2564 |
| Direct relaunch | 2168 → 2319 → 2471 | 2038 → 2096 → 2151 |

Compare [earlier samples](Measurements/StreamingChecks/BeforeMemory/summary.json) with [final samples](Measurements/StreamingChecks/summary.json). These short diagnostics differ in render flushes and background workload. They demonstrate release of retired data. The remaining increase warrants a [long-session check](TECHNICAL_DEBT.md#streaming-memory-over-long-sessions) before drawing conclusions about memory stability.

### Render passes and motion

The [camera replay](Plugins/SdfTerrain/Source/SdfTerrain/MotionAudit.inl) separates cuts at a fixed pose from a 32-tick dolly with no edits. It samples the workshop pier, mines the prefab crown and checks the current instance or replacement and light field through undo and reload. The first ready frame and a frame after 100 ticks are separate captures. The dolly samples nine poses. Timed benchmarks exclude these runs.

A downward camera showed sky-colored streaks through the grass in software Lumen Scene and Reflection View. Padded bounds had placed the outer sampling column beyond the clipped terrain. That column missed the vertical crossings and blended positive distances into solid ground. [The fix](Plugins/SdfTerrain/Source/SdfTerrain/SdfLumen.cpp) puts the edge samples on the 16 m planes and continues their signed distance through the horizontal filter border. Card padding, vertical extents and two-sided foliage keep their original treatment.

The four overhead poses had [2,740–2,749 sky-colored pixels each](Measurements/StreamingChecks/Before/deltas.csv) across the two software diagnostics. All eight [corrected views](Measurements/StreamingChecks/deltas.csv) had zero. This test counts pixels with blue more than 25 levels above green and 35 above red in a view entirely backed by terrain. Thirty-two such pixels fail the check. It is specific to this camera.

The [pixel checks](Tools/CompareStreamingViews.ps1) use a 30 × 60 pier region and a 260 × 260 crown region. Depth must change on a cut and return within 0.01 mean channel levels after undo and reload relative to the corresponding original and edited frames. Velocity should remain near neutral for static replacements and respond to camera motion. Dynamic shadows and tree shadows are checked against disabled controls. Lumen Scene and Reflection View use the Development console. SceneDepth and Velocity use the editor game. The normal modes include hardware Lumen, software Lumen and raster. Motion blur and anti-aliasing are disabled for diagnostic captures.

The [independent visibility replay](Measurements/StreamingChecks/visibility.csv) compares six runs of 40 frames. It used the [Shipping executable](Measurements/StreamingChecks/visibility-binaries.txt) before the software distance-field correction. With one buffered frame the largest repeatable difference from query-disabled controls was 107 pixels in a 32 × 32 block. With two frames it reached 629 on View095, where a shrub was late. Keep the normal one-frame setting and terrain query exemption. The final packages also compare nine moving poses to a fresh query-disabled control. Image noise is recorded separately from state failures.

### Saved views and lighting

The Vulkan capture and Unreal replay both read a copy of the original [journey slot](Tools/Parity/fixtures/workshop-v4.sdf). Unreal initially applied an extra aspect correction to the converted horizontal FOV. The matched views and radius-eight arrival now explicitly maintain horizontal FOV. The matched replay projects a point 35° above the view axis to the top of the 1280 × 720 viewport. The normal play cameras are unchanged. The [arrival control](Measurements/StreamingChecks/Shipping/arrival.json) still counted 49 visible sources in 21 tiles.

The workshop roof, arched opening, tower tip, bridge edge, tunnel cuts and nearby forest anchors line up in the [nine pairs](Measurements/StreamingChecks/index.html). No open terrain seam was visible in those gameplay views. The source renderer shows its HUD, daylight and dry basins. Unreal restores the paused dusk clock, both torches and connected basin water. Fog, foliage shading, Lumen and surface blending differ. Procedural, classic, baked and generated packs retain distinct patterns. These are visual comparisons with different shading and terrain coverage, so the test does not require identical pixels.

The [moving water camera](Measurements/StreamingChecks/Hardware/frames.csv) crosses the 42.4 m waterline twice with focus moving from 2.4 m toward 14 m on ascent. The dusk camera checks support removal, restoration and the final return to darkness. Both [fresh Shipping journeys](Measurements/StreamingChecks/Shipping/Journey/summary.json) passed all 360 comparisons with the same save digest as Phase 1. The archived viewer includes selected original PNGs. [Development](Measurements/StreamingChecks/captures.sha256) and [Shipping](Measurements/StreamingChecks/Shipping/captures.sha256) manifests identify every frame.

## Phase 3 performance comparison

[Open the interactive report](Measurements/Performance/index.html) · [Raw runs](Measurements/Performance/raw.zip) · [Reproduction protocol](Tools/Parity/PERFORMANCE.md) · [Gameplay and build checks](Measurements/Performance/verification.zip)

**Parity is open.** On the i9-12900K and RTX 4090 with driver 621.40 and 95.7 GiB of RAM, the packaged game spends more time drawing the ordinary scene. Edits stall fewer frames. A faster rebuild does not make up for the time spent flying and rendering the world. This is a same-machine comparison against revision `42e47c5`. Historical timings remain separate.

### Two rounds of native play

Each row shows both processes in round order. The second round reverses backend order. Each process runs 5,628 shared camera steps and 64 edits, including a return after teleport. Each pass drains pending work at phase boundaries. Frame counts include any extra ticks while an edit or tile is pending. Uncapped route totals measure time for a fixed number of logical steps. All frame columns use ms.

| Output and renderer | Median | p95 | p99 | Worst | Frames > 33.3 ms | Route seconds |
|---|---:|---:|---:|---:|---:|---:|
| 1080p Vulkan | 0.36 / 0.39 | 1.04 / 0.98 | 47.72 / 47.72 | 248 / 232 | 72 / 72 | 12.12 / 11.84 |
| 1080p UE raster | 2.41 / 2.23 | 4.02 / 3.55 | 7.76 / 7.80 | 22 / 18 | 0 / 0 | 16.21 / 14.82 |
| 1080p UE enhanced | 3.63 / 3.66 | 5.27 / 5.72 | 7.84 / 7.93 | 20 / 28 | 0 / 0 | 22.94 / 23.38 |
| 1440p Vulkan | 0.48 / 0.48 | 1.29 / 1.21 | 47.35 / 47.97 | 259 / 232 | 72 / 73 | 12.92 / 12.67 |
| 1440p UE raster | 2.79 / 2.78 | 3.82 / 3.79 | 7.76 / 7.63 | 48 / 49 | 1 / 1 | 17.72 / 17.57 |
| 1440p UE enhanced | 4.49 / 4.40 | 6.14 / 5.67 | 8.03 / 7.86 | 21 / 23 | 0 / 0 | 27.62 / 26.91 |

The [Vulkan](Measurements/Performance/Vulkan-1440.png), [raster](Measurements/Performance/Raster-1440.png) and [enhanced](Measurements/Performance/Enhanced-1440.png) captures use the same framing and native resolution. Save contents agreed on the initial workshop and all 32 actions in the untimed audit, allowing for the source serializer's floating-point precision. All 71,223 timed frames resolve to identical logical pose sequences. The shared square footprint, scene and inputs control geometry. Materials, light transport, shadows, water and physics still differ. Hardware Lumen and FXAA apply to enhanced only. No upscaling or generated frames were used.

The first attempt at 1440p used a decorated Vulkan window. The client area was only 2560 × 1421. Those runs are excluded. The new runner uses a hidden borderless window and verifies the framebuffer extent. The report checks the PNG dimensions, action sequence and settled tile counts for both renderers.

### 1440p edit endpoints and resources

Vulkan's first endpoint is submission of the edited frame. Its second is device idle. UE measures collision publication and then a swapchain fence observed on a later game tick. Neither endpoint is physical display time. The Vulkan harness adds an idle wait on each edited frame. The source has no Chaos collision publication. Hardware timings are delayed and cover Vulkan scene time or UE RHI frame time, which have different scopes.

| Renderer | First p50 | First p95 | Second p50 | Second p95 | GPU p50 | CPU cores | RAM MiB | VRAM MiB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Vulkan | 59.6 / 54.7 | 234.8 / 228.4 | 59.9 / 54.8 | 234.9 / 228.6 | 0.18 / 0.18 | 0.78 / 0.84 | 642 / 626 | 1435 / 1420 |
| UE raster | 26.4 / 26.8 | 47.5 / 49.3 | 32.9 / 33.3 | 53.0 / 55.9 | 2.49 / 2.51 | 6.31 / 6.12 | 2595 / 2596 | 3334 / 3334 |
| UE enhanced | 30.8 / 28.6 | 55.1 / 50.2 | 42.8 / 39.6 | 65.8 / 60.7 | 4.04 / 4.02 | 5.98 / 6.23 | 2573 / 2557 | 4018 / 4022 |

CPU cores are average process CPU seconds per observed second including launch and exit. RAM and dedicated GPU memory are sampled peaks. All UE play transfers reported success with zero validation and host mesh bytes. CPU collision geometry remains necessary. The maximum observed UE queue was two pending work items. Vulkan records source worker occupancy. Per-process traffic, edit stages and frame windows around all twelve worst hitches are in the report.

### Original terrain controls

The sibling Release directory still contained lighting objects from a different renderer revision. Its tests and initial measurements were set aside. The table uses a private CMake Release build of the current source, matching the hash checked by the original 40-repetition script. UE's synchronous control ran before the neighboring tile scheduling change. That change only affects the asynchronous streamer. All values are ms, reported as the two run medians.

| Scene and renderer | Load | Full rebuild | Boundary edit | Stream 64 | Steady |
|---|---:|---:|---:|---:|---:|
| Hillside Vulkan | 467 / 460 | 106 / 116 | 7.85 / 9.65 | 223 / 183 | 2.05 / 2.14 |
| Hillside UE | 458 / 461 | 41 / 37 | 9.80 / 7.69 | 138 / 136 | 3.17 / 3.24 |
| Mountain Vulkan | 390 / 383 | 122 / 117 | 5.77 / 5.78 | 133 / 151 | 2.56 / 2.47 |
| Mountain UE | 363 / 365 | 43 / 33 | 6.57 / 5.30 | 97 / 95 | 3.19 / 3.16 |
| Mixed Vulkan | 540 / 561 | 185 / 184 | 8.72 / 8.71 | 175 / 174 | 2.16 / 2.06 |
| Mixed UE | 501 / 531 | 92 / 96 | 7.50 / 7.06 | 134 / 133 | 2.92 / 2.68 |

The standalone CPU16/GPU64 script is archived separately and ran both orders. Its Vulkan GPU64 mountain border edits took 3.99 / 4.16 ms. That makes the overlap in the paired runs insufficient evidence of parity. Keep boundary edits open alongside the steady frame gap. The native and private reference suites each passed 12 tests.

The procedural-tree test rebuilds all partitions. Incremental history is off inside this control. The mixed scene spent about 49–50 ms in adaptive CUDA kernels on a forced rebuild, with incremental reuse disabled. Four simultaneous tile submissions exceed the three direct transfer slots, so the fourth tile used host fallback. This cost stays in the results. UE spent 1.1–1.3 ms in the delayed GPU frame timer during steady rendering. Wall time also includes submission, the tick boundary and a required GPU drain. The six streaming samples and single load per process cannot establish tail behavior.

### Radius eight and scheduling

The original scheduler could start only one neighbor per game tick. The new scheduler gives one worker two neighbors in priority order. It can start the second while the first waits for game-thread pickup. It keeps center priority and serial access to the terrain session. Transfer, host fallback and recovery stress checks passed. The separate cross-process save journey passed 144 comparisons.

| Same Shipping executable, VSync | Round 1 | Round 2 | Round 3 | Round 4 |
|---|---:|---:|---:|---:|
| Single tile to full coverage | 470 | 509 | 448 | 434 |
| Read-ahead to full coverage | 426 | 442 | 393 | 409 |
| Single tile worst tick | 24 | 86 | 21 | 21 |
| Read-ahead worst tick | 38 | 51 | 24 | 23 |

Read-ahead saved 25–67 ms in all four pairs. The worst tick varied in both directions. In the separate Vulkan comparison at 1280 × 720, both sides reached 49 visible sources across 21 tiles. Launches 2–4 gave these warm ranges in ms.

| Backend | Catalog | First terrain | First forest | Half | All | Worst tick | Launch to all |
|---|---:|---:|---:|---:|---:|---:|---:|
| Vulkan | 223–230 | 18.6–18.7 | 18.6–18.7 | 47–52 | 287–317 | 45–48 | 1485–1605 |
| UE | 50–57 | 41–46 | 89–116 | 169–205 | 402–420 | 23–41 | 2018–2049 |

Vulkan reads the baked catalog. UE generates it in parallel during launch. Launch timings include overlapping work. The first run of the newly linked Vulkan arrival executable took 16.36 s before streaming. It is recorded under the pre-change arrival series. Its cause was not isolated. The first process of the final series reached all sources in 292 ms for Vulkan and 429 ms for UE after streaming started. Requested VSync, differing fence endpoints and hidden windows limit direct comparison.

A separate isolated UE profile began with an empty pipeline cache. First use and repeat reached full coverage in 2.21 / 2.11 s from launch. The game created a 10,798-byte SM6 pipeline cache. The first attempt at this control stalled after pickup on an earlier build. Review found a race in which the second worker submission could reuse the first tile’s slot before the game thread claimed it. The worker now excludes that slot as it does in chained edits. The stall did not recur in the repeat. Its exact cause remains unconfirmed. The pipeline-cache control retains cooked shaders and the OS and driver caches, so a truly cold shader measurement remains open.

### Where the frame time went

The [first 1440p raster hitch](Measurements/Performance/hitches/Raster-1440-1.csv) and the [second](Measurements/Performance/hitches/Raster-1440-2.csv) both occurred at step 3 during spawn. The queue was empty at both samples. Publication accounted for only 2.43 / 2.50 ms of the 47.94 / 48.95 ms ticks. The delayed GPU counter had no sample yet. The four Vulkan maxima coincided with edits, including a [259 ms seam undo](Measurements/Performance/hitches/Vulkan-1440-1.csv). Keep the startup stall and the sustained frame cost separate.

In the separate final [Development profiles](Measurements/Performance/profiles.json), both worst ticks occurred at step 4. Raster took 16.99 ms, with 14.94 ms of game-thread render synchronization and 10.75 ms of render-thread task wait during visibility launch. Enhanced took 25.42 ms with 23.47 ms and 16.26 ms respectively. The waits overlap. Neither capture reproduced the full Shipping stall, so assigning the remaining time to a specific worker would be speculative.

The daylight window covers 100 frame intervals in each preset. Median graphics frame time was 3.15 ms raster and 4.99 ms enhanced. Base pass and shadow depths accounted for about 0.56 and 0.51 ms in raster, 0.59 and 0.59 ms in enhanced. Deferred lighting increased from 0.14 to 0.75 ms. Enhanced compute recorded 1.76 ms in Lumen screen-probe gathering and 0.90 ms in Lumen scene lighting. Graphics and compute overlap. These inclusive timers cannot be summed to predict an optimization. The [Insights exports](Measurements/Performance/profiles.zip) include the hitch window across workers, a separate sun sweep, CUDA edit event durations and binary hashes. Shipping results exclude tracing.

### Nine returns and natural garbage collection

A separate 1440p enhanced Development process completed 288 edits, 25,326 commanded steps and 26,739 frames in 156.54 seconds. All [nine returns](Measurements/Performance/memory.json) had nine tiles and 377 trees. The first automatic collection at 61.1 s took the return checkpoints from 2,989 to 2,421 MiB and 44,763 to 41,301 UObject slots in use. The second at 122.2 s took them from 3,077 to 2,241 MiB and 45,717 to 41,739 slots. These are neighboring checkpoints several seconds apart. The final working set was 2,458 MiB compared with 2,568 MiB on return one. The closest GPU memory samples ranged from 4,022 to 4,062 MiB. The initial negative last-GC timestamp indicates collection before streaming started.

This [memory run](Measurements/Performance/memory.zip) shows reclamation after normal collections and does not establish stability over hours. Continue tracking per-cycle UObject churn and sampled GPU memory. No forced collection, collision readback changes or visibility settings were needed.

## Steady rendering and forest arrival

The [paired report](Measurements/Steady/index.html) compares the previous and updated paths in one UE 5.9 Shipping executable on the RTX 4090. The [raw measurements](Measurements/Steady/raw.zip) include the commands, hashes, startup records, frame traces, transfer statuses and audit saves. Use the [reproduction commands](Tools/Parity/PERFORMANCE.md#rendering-and-forest-comparison) to repeat it. These are new runs. The earlier Phase 3 results remain available separately.

### Forest coverage

The scheduler keeps the collision-critical center first. Missing tiles with at least one requested chunk intersecting the current camera frustum come next, nearest first. All other requested tiles still stream. The test uses 1280 × 720 with VSync requested and the radius-eight reference camera. Values are medians of four processes in ms. The first five times start with streaming.

| Path | Terrain | First trees | Half | All 49 visible | All 21 ready | Launch to visible |
|---|---:|---:|---:|---:|---:|---:|
| Vulkan | 19.0 | 19.0 | 48.8 | 290.3 | 490.3 | 1550 |
| UE previous | 42.5 | 92.0 | 183.6 | 408.7 | 390.8 | 2017 |
| UE updated rendering, distance order | 43.0 | 94.9 | 176.2 | 399.9 | 368.0 | 2014 |
| UE updated rendering and view priority | 42.8 | 84.4 | 147.4 | 240.7 | 348.7 | 1837 |

View priority brought all visible sources in at 233–246 ms versus 405–421 ms previously. The distance-only control took 392–400 ms on repeats and 637 ms on first use, including a 253 ms tick. The updated path also finished the entire footprint in 346–354 ms versus 376–405 ms previously. The same 21 UE tile coordinates produced 491 instances and 70 batches on every launch. The new order needed 520 generated source chunks including halos versus 564 before. When all shared transfer slots were busy, 3 of 84 updated tile uploads used the host fallback, compared with 1 of 84 previously and 4 of 84 in the distance control.

UE records publication for ready and observes swapchain fences for visible trees. Vulkan records submission. The last offscreen tile can finish on either side of the last visible fence. These hidden-window tests put UE ahead for the full visible streaming interval. Vulkan retains the lead for first and halfway coverage and for time from process launch. No physical display timing was captured.

The prefetched UE center worker finished 219–269 ms before the streaming clock started. The game picked it up 16–18 ms after start, published the first collision-ready tile at 41–44 ms and observed the first tree fence at 81–89 ms. The remaining gap includes game-thread pickup, collision, component publication and rendering. Source generation had already finished for that tile.

### Rendering and flight

Prefab worlds use opaque ground and masked tree instances. The ground graph shares the cave light sample across material outputs. The tree graph skips the terrain shading and light atlas while retaining canopy cutouts, color packs and daylight. Procedural worlds retain the shared masked graph. Immutable terrain proxies use static draw batches in raster as well as Lumen. Each replaced partition receives a new proxy. The test measures the combined change with view priority.

Each row shows the median of two opposite-order processes. Each process ran 2,814 steps and 32 edits at native resolution. Still uses the final 180 frames, after return to the nine-tile workshop at noon with no queued or staged work. The GPU column uses each renderer’s frame counter. The other columns use elapsed frame intervals in ms, except route time in seconds. The full route includes asynchronous holds and spawn hitches.

| Preset | Still GPU | Still frame | Flight frame | Flight p95 | Route frame | Route p95 | Route seconds |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1440p Vulkan | 0.17 | 0.30 | 0.72 | 1.13 | 0.47 | 1.36 | 6.62 |
| 1440p raster previous | 2.35 | 2.71 | 2.97 | 3.80 | 2.87 | 4.49 | 9.52 |
| 1440p raster updated | 1.99 | 2.37 | 2.77 | 3.63 | 2.59 | 4.10 | 8.57 |
| 1440p hardware Lumen previous | 3.87 | 4.74 | 4.73 | 5.83 | 4.72 | 6.74 | 14.82 |
| 1440p hardware Lumen updated | 3.58 | 4.54 | 4.62 | 5.79 | 4.46 | 6.48 | 14.13 |
| 1080p Vulkan | 0.12 | 0.27 | 0.49 | 0.86 | 0.38 | 1.29 | 6.62 |
| 1080p raster previous | 1.73 | 2.49 | 2.55 | 3.44 | 2.59 | 4.40 | 8.77 |
| 1080p raster updated | 1.49 | 2.06 | 2.32 | 3.25 | 2.23 | 3.74 | 7.61 |
| 1080p hardware Lumen previous | 2.89 | 4.22 | 4.24 | 5.61 | 4.32 | 6.52 | 13.75 |
| 1080p hardware Lumen updated | 2.73 | 3.72 | 4.17 | 5.46 | 4.14 | 6.32 | 13.21 |

The settled GPU time dropped in all eight pairs. Raster improved 15.6% at 1440p and 13.8% at 1080p. Hardware Lumen improved 7.5% and 5.6% respectively. Flight also improved in both 1440p pairs. At 1080p with Lumen it moved from 4.17 to 3.67 ms in round one and 4.32 to 4.68 ms in round two. That second route took 14.70 s versus 14.40 s previously. Two rounds leave considerable uncertainty. Vulkan still renders the workshop much faster with its own lighting model and has larger edit stalls.

The 1080p previous raster path repeated the step-three stall at 37.5 and [51.4 ms](Measurements/Steady/hitches/RasterOld-1080-2.csv). Updated raster peaked at 16.95–20.72 ms across both sizes. The first 1440p enhanced run had a [172 ms step-five hitch](Measurements/Steady/hitches/Enhanced-1440-1.csv) after the initial publish. The [repeat](Measurements/Steady/hitches/Enhanced-1440-2.csv) peaked at 21.28 ms. The new materials were already cooked. These timings cannot determine how much first-use pipeline creation or other startup work contributed. Keep cold-start investigation open.

All 33 serialized states matched the reference in the independent audit. All 16 UE timing processes finished with 377 trees and 9 damaged trees. Each recorded 91 successful transfers with zero host mesh uploads or validation bytes. The eight previous and updated capture pairs differed by 0.085–0.633 levels per RGB channel on average out of 255. At most 0.39% of pixels changed by more than 32 levels averaged across channels. These comparisons cover the final workshop view. Water animation and temporal history can vary between processes.

### Separate Development profiles and release checks

Four 1440p Insights captures used the same Development executable and DLL. The [previous settings](Measurements/Steady/Previous/profiles.zip) and [updated settings](Measurements/Steady/profiles.zip) each have one capture per preset. The following medians in ms cover the sampled daylight sweep. The [previous](Measurements/Steady/Previous/profiles.json) and [updated](Measurements/Steady/profiles.json) exports also retain the longest frame’s overlapping tasks.

| Preset | Base pass | Shadow depths | Whole graphics interval |
|---|---:|---:|---:|
| Raster previous | 0.564 | 0.528 | 3.57 |
| Raster updated | 0.347 | 0.495 | 3.94 |
| Hardware Lumen previous | 0.587 | 0.627 | 5.90 |
| Hardware Lumen updated | 0.380 | 0.605 | 6.47 |

The base pass fell by about 0.21 ms in each preset. The whole traced graphics interval increased in both presets. Volumetric cloud shadow intervals on graphics increased by about 0.16 ms in raster and 0.44 ms in enhanced. These are overlapping timers from single captures, so causality is unresolved. In both untraced Shipping runs the 1440p daylight sweep improved. Median GPU time was 1.94–1.96 ms versus 2.22–2.23 ms in raster and 3.47–3.51 ms versus 3.77–3.81 ms in enhanced.

The updated enhanced Development run hit 122 ms at step two. Pipeline creation for the tree base pass and Lumen card capture overlapped about 121 ms of that interval. The trace also records pipeline cache misses for sky capture and volumetric cloud work. Game-thread task waits overlapped 101 ms and render-thread waits about 96 ms. Check first-use pipeline readiness before changing streaming or collision. These overlaps do not establish the cause of the separate Shipping hitch.

The Shipping release suite passed eight cases with 157 captures, including transfer and collision validation, host fallback, recovery, motion and both Lumen modes. A two-process workshop journey passed 144 comparisons with zero differences. The report validates both checks against the timing executable and DLL hashes.

## First-frame preparation and startup latency

The [startup comparison](Measurements/FirstFrame/index.html) measures a separate launch for each sample on the same i9-12900K and RTX 4090. The [raw archive](Measurements/FirstFrame/raw.zip) retains the process records, transfer status, frame intervals, commands, environment and Development trace exports. The [protocol](Tools/Parity/PERFORMANCE.md#first-frame-preparation) describes how to repeat the experiment.

The packaged game now requests the two prefab-world materials after engine initialization. It requests high-priority pipeline states for the movable terrain and tree vertex factories. It keeps the materials alive through handoff to the world. There is no polling loop or render flush. The early material load is synchronous, costing a median 17.5 ms. Submitting the requests took a median 0.032 ms. The median lead over streaming was 222 ms.

The launch worker now prepares collision for every populated center partition. It welds equal points for physics only and starts the existing Chaos jobs during prefetch. The game thread still owns registration and publishes after collision is ready. Normal streaming, subsequent edits, CPU readback and the standard-cooker override are unchanged.

### Matched launches with fresh user profiles

The [first experiment](Measurements/FirstFrame/pilot.csv) used medium priority and left collision unchanged. Both requests were still pending at the first terrain tick on all 12 early starts. Median launch to first fence was roughly unchanged with Lumen and slower in raster. The [final comparison](Measurements/FirstFrame/launch.csv) uses one new executable for all three modes. It separates normal startup, prefetched collision alone and prefetched collision plus high-priority pipeline preparation. Both material events were complete at the first terrain tick in all 12 combined runs. All 16 center collision jobs had been submitted, compared with four in the workshop control and zero in the forest control.

Each row shows medians from four processes in ms. Mode and scene order reverse on alternate rounds. Each process has a new UE user profile with no prior user pipeline cache. OS and driver caches persist. Ready is the first sampled tick with the tile in the workshop or the publication time in the forest. First fence is observed after publication. Both start at streaming. Launch to fence also includes setup. Peak shows the median of the longest tick in each process.

| Scene | Mode | Ready | First fence | Launch to fence | Peak |
|---|---|---:|---:|---:|---:|
| 1440p hardware Lumen | Previous | 82.1 | 113.3 | 1821 | 27.8 |
| | Collision only | 38.7 | 95.8 | 1773 | 30.6 |
| | Both | 20.2 | 79.5 | 1728 | 36.8 |
| 1440p raster | Previous | 78.2 | 102.4 | 1741 | 21.7 |
| | Collision only | 41.3 | 86.7 | 1788 | 31.2 |
| | Both | 22.5 | 72.8 | 1738 | 33.2 |
| 720p forest | Previous | 45.9 | 110.9 | 1733 | 36.3 |
| | Collision only | 22.2 | 87.5 | 1714 | 40.7 |
| | Both | 5.4 | 45.5 | 1597 | 26.7 |

The combined changes improved launch to first fence in every fresh-profile Lumen and forest pair. Raster improved in three pairs but regressed by 266 ms in the last one, leaving medians nearly tied. Lumen reached the first fence on step three with the combined path. Peak ticks increased in each Lumen pair, ranging from 31.8 to 47.6 ms. The previous raster path included a 131 ms hitch, and the combined raster path peaked at 54.7 ms. These fence observations cannot measure physical display.

The forest reached half coverage in 133 ms versus 163 ms and all visible sources in 223 ms versus 266 ms. Launch to all visible sources moved from 1881 to 1763 ms. Each process reached 49 visible sources across 21 tiles with 491 instances in 70 batches. Three of the 84 combined forest uploads used the host fallback, compared with one previously. The workshop checks used the same 90 spawn poses, one tile and 50 trees. Across eight previous and updated screenshot pairs the average absolute RGB channel difference stayed below 0.23 of 255. The full Shipping streaming suite passed eight cases with 157 captures. The cross-process save journey passed 144 comparisons with zero differences.

We also ran [two rounds with the usual game profile](Measurements/FirstFrame/repeat.csv) on the same Shipping executable. Median time from process launch to first fence moved from 1819 to 1777 ms with hardware Lumen, 1733 to 1618 ms with raster and 1873 to 1761 ms in the forest. With Lumen the collision-only median was 1728 ms. Total launch varies enough that the two rounds cannot isolate the effect of priority on engine setup. Peak Lumen ticks increased from a median 22.0 to 30.8 ms. Keep the changes for the earlier collision and first terrain results, and continue measuring frame pacing separately.

### Timing Insights

We traced one separate 1440p Development launch per mode. The [exported timings](Measurements/FirstFrame/raw.zip) show seven tree-material pipeline creation tasks on the PSO precompile pool in each capture. Relative to the first Sdf_FrameSample, they ran at +15.8 to +23.6 ms with the previous path, +4.7 to +7.4 ms with prefetched collision alone and −308.6 to −306.9 ms with both changes. The combined path staged and published the center on the first tick.

The combined Development capture still had 45 graphics and 40 compute pipeline creation scopes starting after the first sample. The longest early tick spanned 39.1 ms and included 36.7 ms of game-thread render synchronization. These inclusive waits overlap work on other threads. The trace confirms earlier tree preparation. It does not establish a single cause for the long tick or reproduce a clean driver cache. Next, correlate first-scene renderer work and pipeline misses with the synchronization wait before tuning the lighting or visibility settings.

## Generation distance, December 14, 2026

The [first distance sweep](Measurements/Distance/summary.csv) used UE 5.9 Development Editor in game mode, D3D12 hardware Lumen, an RTX 4090 (621.40) and an i9-12900K. Each radius started in a fresh process with the same workshop view at noon, 1280×720, VSync off. Run `./Tools/TestDistance.ps1 -Configuration Editor -Radii 1,2,4,8` to repeat it. Click a radius for the frame trace.

| Radius | Tiles | Width (m) | Trees | Ready (s) | Steady median (ms) | Steady p95 (ms) | Peak working set (MiB) |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [1](Measurements/Distance/Radius1.csv) | 9 | 192 | 377 | 0.82 | 4.82 | 6.39 | 3,451 |
| [2](Measurements/Distance/Radius2.csv) | 25 | 320 | 895 | 1.19 | 6.31 | 8.04 | 3,477 |
| [4](Measurements/Distance/Radius4.csv) | 81 | 576 | 2,465 | 2.44 | 7.23 | 9.40 | 3,852 |
| [8](Measurements/Distance/Radius8.csv) | 289 | 1,088 | 9,561 | 6.61 | 7.68 | 9.29 | 5,181 |

Readiness starts at terrain initialization and ends on the first tick with all tiles and collision published. The steady sample covers 600 ticks after 120 ready ticks. Peak working set covers the entire process during capture and excludes dedicated GPU memory. Radius 8 added about 4.17 seconds of fill time and 1.3 GiB of working set over radius 4. The camera faces the workshop and a nearby slope. One stationary run per radius cannot establish a limit for flight or open vistas.

### Packaged Development at radius 12

The original crash followed a live change from 1 to 12. D3D12 failed to create a heap with `E_OUTOFMEMORY`. Windows reported only 176 MiB of system commit available, even though 21,277 MiB of physical memory remained free and local GPU use was 6,133 MiB against a 23,374 MiB budget. The updated game checks all three budgets as it fills successive rings.

Both retests reached 625 tiles, 1,600 m across, with 19,734 trees. Each used the stationary 1280×720 setup above. The live test sent Tab, `sdf.GenerationRadius 12` and Enter to the game window after all nine starting tiles were ready. Its fill time begins on the first tick at radius 12.

| Run | Fill (s) | Steady median (ms) | Steady p95 (ms) | Peak process commit (MiB) | Minimum free commit (MiB) | Peak local GPU use (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [Start at 12](Measurements/Distance/Development12.csv) | 12.40 | 7.71 | 10.56 | 13,439 | 11,059 | 7,792 |
| [Tab, 1 to 12](Measurements/Distance/Tab12.csv) | 11.88 | 7.51 | 10.34 | 13,473 | 10,832 | 7,791 |

Process commit grew by about 7.4 GiB between entering the command and reaching 625 tiles. Both runs had substantially more system commit available than the original session. Both logged occasional transfers through host memory.

A [separate pressure test](Measurements/Distance/LowCommit.csv) used `-SdfRadius=12 -DPCVars=memory.WindowsPlatformMemoryGetStatsLimitTotalGB=13` to simulate limited memory in Unreal. The game reduced the radius to 8 with 3,979 MiB of reported commit remaining, then to 7 with 4,087 MiB remaining. It completed 720 consecutive ready frames at 225 tiles. These simulated memory values apply only to that test.

### Forest edge shrubs

The distance traces above use the original shrub distribution. In a separate radius 4 comparison, the native prefab generator sampled the 81 tiles centered on (0, −5), counting each planting site once even when its crown crossed a tile boundary. The [edge filter](Native/ForestEdge.h) kept 205 of 1,119 shrubs, a reduction of 81.7%. All 1,346 non-shrub trees retained their coordinates, catalog slots and rotations. The total dropped from 2,465 to 1,551. The historical arrival comparison uses the original layout because the number of visible chunks containing vegetation drops from 49 to 27 under the new rule.

# Unreal SDF Craft | UE 5.9 production plan

See the [active remaining plan](REMAINING_PLAN.md) for the next work and [technical debt](TECHNICAL_DEBT.md) for deferred investigations. This document preserves the original scope, benchmarks and milestone record.

Adopt Unreal Engine 5.9 now. Build the actual game and terrain plugin from the first commit. Keep the Vulkan project intact as a reference implementation, benchmark opponent and source of regression fixtures. Replace failing subsystems independently. No separate demo or migration approval milestone.

The first playable build opens the hillside workshop. Fly across the chunk seam, mine into the mountain, carve an arch, mount a torch and save. Return at dusk, reopen the save and check the tunnel, trees and frame times. The first visual showcase adds a sunlit cove with wet sand, faceted rocks, turquoise water and drifting cloud shadows.

## Engineering defaults

- Start with packaged Win64, NVIDIA CUDA and D3D12. Confirm the installed UE 5.9 build, supported compiler, CUDA toolkit and matching GPU adapter before pinning versions. Keep the original CUDA 12.8 build reproducible. Verify interoperability in the shipping configuration early.
- Use one block per metre initially. Keep integer chunk coordinates and local mesh positions. Map source (x, y, z) to UE (x, z, y) in centimetres at the boundary. Test winding, normals, UVs, ray hits, negative coordinates and large distances. Keep saves in source units.
- Own the world in a C++ runtime plugin. Unreal owns presentation, input, physics, gameplay and tools. Keep procedural generation independent of UObject lifetime. Stream by player interest with the existing scheduler first. Avoid actors per voxel and duplicated streaming ownership.
- Source reference is ../minecraft_sdf at 42e47c5. Record exact subsequent imports and preserve asset licenses. Work on a versioned copy of world.sdf. Never overwrite the source save.

## Performance contract

Match or improve the current end-to-end experience on the same machine. Treat a slower result as an open regression. Report both equivalent visuals and the intended enhanced preset. A fast stripped preset alone does not satisfy the enhanced target.

Historical results from ../minecraft_sdf/CHANGELOG.md and benchmarks/README.md on i9-12900K and RTX 4090 follow. These are workload durations, not steady frame times or guaranteed UE results.

| Integrated GPU64 operation | Recorded range of run medians |
|---|---:|
| Hillside rebuild | 2.32–2.62 ms |
| Mountain rebuild | 3.02–3.23 ms |
| Mixed SDF rebuild | 82.89–83.51 ms |
| Edit across a 64-block boundary | 2.22–2.64 ms |
| Stream 64 blocks | 5.73–7.18 ms |

Separate historical radius-8 runs recorded 38 ms median to first terrain tile, a 37 ms longest frame after moving and 0.60 s to visible forest coverage with VSync on. Reproduce each protocol separately. Include catalog preparation and process startup as separate measurements.

1. Run the source Release tests and benchmarks/run_runtime.ps1 -Repetitions 40. Save raw samples, screenshots, seed, camera, build hash, driver and settings. Recreate the 128×128 area, 960×540 native uncapped resolution, warmups and GPU completion boundaries in a packaged UE runner. Alternate backend order. Exclude editor overhead and validation readbacks.
2. Add a real play trace at native 1080p and the intended display resolution. Replay identical flight, sustained mining, tree cuts, rapid CSG changes, radius growth and teleportation. Separate cold startup, warm runs and shader compilation. Keep draw distance, density, output resolution and camera identical. Report upscaling and generated frames separately.
3. Track median, p95, p99 and worst frame, input-to-visible edit, collision readiness, time to first tile and complete forest, CPU/GPU time, RAM, VRAM, copies and queue depth. Use long traces for tail percentiles. Capture Unreal Insights, GPU timings and CUDA events. Compare with fresh source runs and quantify normal run-to-run variance.
4. Every milestone publishes a before/after table and worst hitch trace. If slower beyond repeatability, identify the responsible pass or wait, fix it or replace that path. Continue independent work while tracking the gap. Keep correctness checks separate. Never hide a regression by reducing terrain coverage, silently disabling effects or quoting only kernel timings.

## Delivery order

### 01 — Project, automation and continuous measurement

- [x] Create SdfCraft.uproject, a minimal C++ game target, Plugins/SdfTerrain with runtime and editor modules, a native CUDA library built by CMake/NVCC, and a packaged benchmark target. Stage required runtime DLLs. Keep editor dependencies out of packaged builds.
- [x] Import the source CPU tests and deterministic fixtures first. Preserve tools/generate_terrain_core.py and generated mesh parity checks. Add build, cook, launch and benchmark scripts under Tools. Capture an empty-level timing floor before adding effects.
- [ ] Use UE 5.9 Unreal MCP with the preferred coding agent and Unreal Assistant for editor inspection. Verify available tools on the installed build. Use reviewed, repeatable Python scripts for map setup, material instances, lighting presets, camera bookmarks, screenshot comparisons and asset checks. Make reruns update named assets without duplicates. Keep scripts in source control and record changes to binary assets. Run gameplay and performance tests independently of AI availability.

**Done when** a clean checkout builds, launches outside the editor, runs a deterministic test and produces machine-readable timings and a screenshot.

### 02 — Stream real terrain through Unreal

- [ ] Import src/world.*, source_jobs.cu, source_math.h, terrain_mesh.cpp, terrain_gpu.cu and their dependencies. Preserve 16×16 editable sources, 64×64 ordinary render tiles, asynchronous source generation, urgent edit priority and resident caches. Schedule nearest visible tiles first.
- [ ] Split Vulkan allocation and submission from CUDA kernels. Implement a terrain scene proxy and vertex factory with pooled vertex/index buffers. Keep packed material data and chunk offsets. Start with a simple lit material. Use CPU mesh submission as a diagnostic fallback.
- [ ] Investigate shareable D3D12 resources and fences through UE 5.9 RHI access immediately. Match adapter IDs, map once, synchronize producer and consumer on the GPU, rotate buffers and retire them after completion. Reject stale job revisions. Test world teardown, resize, device mismatch and packaged builds. Log every geometry readback and game-thread wait.

[Packaged CUDA transfer](MEASUREMENTS.md#cuda-to-d3d12-terrain-transfer) uses the imported production column math, three rotating D3D12 buffers with two small overflow slots, external fences and a GPU copy to Unreal. [Adaptive clipping](MEASUREMENTS.md#adaptive-terrain-clipping) keeps the render mesh on CUDA through packing. The [batched launchers](MEASUREMENTS.md#adaptive-launcher-synchronization) reduce edit latency. [Box evaluation](MEASUREMENTS.md#adaptive-box-evaluation) skips redundant transforms during refinement. [Pacing large chunks](MEASUREMENTS.md#adaptive-edit-frame-pacing) reduces missed frame budgets at some cost to edit completion time. [Parallel refinement](MEASUREMENTS.md#parallel-adaptive-chunks) handles two chunks of a tile at once on eligible devices. [Paired worker pacing](MEASUREMENTS.md#frame-pacing-with-parallel-workers) gives rendering time between refinement rounds. [GPU timing feedback](MEASUREMENTS.md#gpu-frame-time-feedback) varies the worker delay with rendering load. [Incremental remeshing](MEASUREMENTS.md#incremental-terrain-remeshing) reuses unaffected coarse vertices for eligible new edits and entire GPU exports for matching recent states. [Adaptive refinement](MEASUREMENTS.md#incremental-adaptive-refinement) reuses eligible edge scores, projects approved splits and revisits affected flip candidates. New geometry still needs chunk-wide connectivity, voting and vertex relaxation. Collision still needs a CPU copy. Dedicated adapter mismatch and viewport resize tests and the full 64-block resident GPU mesher remain open.

**Failure response** if native sharing depends on fragile engine changes, move ordinary tile generation to UE compute shaders through Render Dependency Graph using the existing CPU reference for parity. Keep adaptive SDF CUDA isolated. Avoid a permanent full-tile CPU round trip.

**Done when** the hillside and alpine runs stream across negative coordinates and pass geometry, missing-face, cache growth and ordinary edit benchmarks.

### 03 — Restore adaptive construction, editing and collision

- [x] Bring over src/sdf, src/mesh, sdf_world and scene definitions. Preserve authored CSG order, voxel overrides, manifold extraction, adaptive refinement, QEF, clipping, boundary snapping and material seams. Reuse ChunkSDFEngine host output initially because the current SDF path already uses readback.
- [x] Mask corresponding ordinary tile partitions. Swap replacements together when ready. Test cuts spanning both 16- and 64-block borders. Trace the mixed rebuild separately before optimizing its readback and clipping.
- [x] Port picking, brush preview, transforms, snapping, paint, mine, undo/redo and versioned load/save. Use authoritative world queries for immediate targeting. Cook nearby Chaos collision asynchronously by chunk revision, prioritize the player and guard newly opened holes until collision catches up.
- [x] Restore the workshop and watchtower. Compare saved edit histories, topology, normals and holes against the source. Keep inspector views for feature classes, residency and pending jobs.

**Done when** continuous mining, arch carving, refill, walking, undo and reload work without visible cracks, stale collision or full-world rebuilds.

Packaged verification and limitations are recorded in [Workshop edits](MEASUREMENTS.md#workshop-edits-on-ue-59). The inspector is available with I. The [collision and water measurements](MEASUREMENTS.md#collision-and-water-publication) cover direct Chaos mesh construction and cached basin crossings. Cooks overlap mesh generation. Each complete edit still swaps in one game tick.

### 04 — Restore forests and art direction

- [x] Bring in the 115 prefab variants, species recipes, seeded placement, voxel stamping, tree layouts and mined-cell history. Use instanced prefab meshes for intact trees, grouped by variant and LOD. Replace only damaged instances with surviving geometry. Verify older saves and recreate Tree Lab as editor tooling.
- [x] Translate shaders/terrain.frag into shared material functions. Preserve the four packs, world-space mapping, toppers, overhang fringes, cut stone, amber emission and foliage. Remove directional shading baked into canopies where it conflicts with moving sunlight.
- [x] Lock comparison cameras at the workshop, bridge, tunnel and a newly authored cove. Match the reference through shape and palette first. Keep rock facets visible, shadows cool, sand warm and vegetation varied.

**Done when** the same saved forest and cuts survive reload, distant batches stay inexpensive and forest arrival meets baseline.

[Verification and captures](MEASUREMENTS.md#milestone-04-forest-arrival) cover the four material modes, instanced forest and edit history. Procedural shading is approximate. The first and halfway arrival times and the cold-start hitch remain performance work.

### 05 — Sun, caves and torches

- [x] Add a scrub-able, saved clock, sun and moon, Sky Atmosphere, skylight, height fog and wind-driven clouds. Freeze clock, wind and exposure for comparisons. Compare Virtual Shadow Maps with cascaded shadows under continuous mesh invalidation. Measure tree and cloud shadow costs separately.
- [ ] Test actual custom meshes in shadow, depth, velocity and ray tracing passes. Inspect Lumen Scene and reflections after a cut. Do not assume the source SDF feeds software Lumen, or that the custom proxy participates in hardware tracing or Nanite automatically. Measure acceleration structure updates before enabling hardware GI by default.
- [x] Preserve predictable cave darkness with separate sky and torch channels in sparse source-aligned light bricks. Derive blocked faces from final voxels and ordered CSG, refine thin walls, propagate through connected air and reconcile chunk borders. Rescan changed sky columns and refill affected neighborhoods on removal. Time of day scales sky intensity without reflooding.
- [x] Sample the light field in terrain shading. Control outdoor ambient leakage in sealed spaces. Use limited nearby dynamic lights for warm highlights and contact shadows, with emissive flame and Niagara sparks. Avoid counting indirect light twice. Compare AO with GI enabled and disabled and choose one contribution for each preset.
- [x] Support floor and wall placement, invalid support removal, undo, persistence and light updates around bends. Compare incremental lighting with full recomputation after opening and sealing shafts.

**Failure response** if Lumen leaks or exceeds budget, use the propagated field for diffuse fill with direct shadows and economical screen-space contact detail. Keep high-end GI optional.

**Done when** a sealed tunnel stays dark at noon, opening a shaft admits daylight, removing one torch preserves another and streaming never leaves ghost light.

[Lighting measurements and views](MEASUREMENTS.md#milestone-05-lighting) document the working raster path. The [terrain Lumen integration](MEASUREMENTS.md#runtime-terrain-in-software-lumen) adds mesh distance fields and surface cards to streamed terrain. [Hardware Lumen](MEASUREMENTS.md#hardware-lumen) now traces the terrain and instanced trees on compatible devices. The comparison covers end-to-end frame times and edit latency. The [GPU trace](MEASUREMENTS.md#acceleration-structure-updates) now separates geometry passes with BLAS builds from idle passes and measures the scene pass separately. It covers all meshes together. The depth and velocity checks used a stationary camera. New topology has no vertex motion history.

### 06 — Water, atmosphere and camera polish

- [x] Build the cove and bridge basin with bounded connected water surfaces. Update coverage after edits so disconnected tunnels stay dry. Evaluate UE Water materials against custom tiles without requiring Landscape. Defer fluid simulation.
- [x] Use shallow turquoise absorption, deeper teal, restrained refraction, sky reflections, animated ripples, shoreline foam and broken cellular highlights around rocks. Add submerged fog and wet edges. Check depth intersections and transparency cost.
- [x] Tune soft cloud shadows, dusk color, restrained bloom and contact darkening. Keep DOF off during precision edits by default. Offer a photo mode with manual or smoothed pick focus. Keep tools and UI sharp.

**Done when** the cove reads clearly in motion at noon and sunset, the shoreline responds to digging and the full enhanced preset has a published performance comparison.

[Shipping measurements and captures](MEASUREMENTS.md#milestone-06) cover the cove, bridge, shoreline changes, underwater camera, focus and the cost of the water surface. The default material is a separate TestWater variant. The UE Water comparison reviewed material dependencies, without enabling the plugin. Water is bounded and uses a fixed level in each pool.

## Release checklist

- [ ] Rebuild from clean checkout and run packaged parity, streaming, editing, collision, lighting and save compatibility tests.
- [x] Archive matched images, traces and raw results for baseline and enhanced presets. List remaining regressions explicitly. Retain the original project until parity is demonstrated.
- [x] Profile bottlenecks before adding more rendering research. Prioritize faster mixed SDF rebuilds, lower edit latency and higher visual quality per millisecond.

[Release results](MEASUREMENTS.md#release-profiling) include the clean working-file export, raw source benchmarks, matched Unreal lighting captures, two native-resolution replays and open regressions. A clean Git checkout still requires an initial commit. The [startup comparison](MEASUREMENTS.md#shipping-startup-comparison) and [acceleration structure timings](MEASUREMENTS.md#acceleration-structure-updates) cover the preceding package. The [cross-engine workshop audit](MEASUREMENTS.md#cross-engine-workshop-audit) covers matched terrain edits, field inputs and adaptive mesh timings. The [scheduling comparison](MEASUREMENTS.md#cuda-and-unreal-scheduling) measures the temporary frame limit, coordinated CUDA waits and source completion event. The [pipeline results](MEASUREMENTS.md#pipelined-terrain-editing-and-collision-publication) cover overlapping two-tile edits and atomic collision publication. The [adaptive CUDA transfer comparison](MEASUREMENTS.md#adaptive-cuda-transfers) covers batched inputs, cache publication and clip readbacks. The [GPU-driven refinement results](MEASUREMENTS.md#gpu-driven-adaptive-refinement) cover device-side split budgets, convergence, grid growth and remaining synchronization costs. The [edge flip comparison](MEASUREMENTS.md#adaptive-edge-flip-evaluation) measures follow-up scoring with and without graphics. The [CUDA submission comparison](MEASUREMENTS.md#cuda-submission-and-graphics-queue-synchronization) covers graph replay, per-worker queue depth and safe reuse of clipped GPU buffers. The [asynchronous readback comparison](MEASUREMENTS.md#asynchronous-refinement-progress-and-readback) covers progress snapshots, clipped geometry transfers and spill leases for rapid undo. The [Unreal Insights profile](MEASUREMENTS.md#unreal-insights-edit-profiling) separates edit stages and frame waits, including an isolated occlusion query buffering trial. The [visibility comparison](MEASUREMENTS.md#occlusion-query-buffering-and-visibility-synchronization) follows up with paired Shipping replays, camera cuts, movement and repeat captures with queries disabled. Terrain partitions now skip stale occlusion tests after the movement replay exposed holes in the hillside. Tree instances retain their usual culling. A complete matched flight, tree and lighting replay, a cold shader-cache test and attribution of individual mesh builds remain open. The [gameplay transfer](MEASUREMENTS.md#cuda-to-d3d12-terrain-transfer) now generates ordinary render geometry into shared D3D12 memory. CUDA also clips adaptive meshes and reads them back for gameplay collision. The original procedural benchmark remains a separate host control.

## References

- [UE 5.9 announcement and AI workflows](https://www.unrealengine.com/news/unreal-engine-5-9-is-now-available)
- [UE 5.9 release notes](https://dev.epicgames.com/documentation/en-us/unreal-engine/unreal-engine-5-9-release-notes)
- [Lumen geometry and tracing limitations](https://dev.epicgames.com/documentation/en-us/unreal-engine/lumen-technical-details-in-unreal-engine)
- [Water system](https://dev.epicgames.com/documentation/en-us/unreal-engine/water-system-in-unreal-engine)
- [Original benchmarks](../minecraft_sdf/benchmarks/README.md) in the sibling project. The original environment design path, `../minecraft_sdf/docs/lighting_and_environment_plan.md`, is absent from the pinned revision. See the [lighting and environment measurements](MEASUREMENTS.md#milestone-05-lighting) for the implemented behavior.

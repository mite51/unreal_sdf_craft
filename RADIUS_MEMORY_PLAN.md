# Growing the terrain radius without losing smooth flight

The first five changes are complete. Radius 20 with an eight-tile detail radius now runs faster on the test route than full-detail radius 16 did in phase 4. The default view radius stays at 1 and the upper limit stays at 20.

## Phase 5 results

`sdf.GenerationRadius` controls total coverage. `sdf.DetailRadius` controls the inner full-resolution square and defaults to 8. In the packaged game, try `./Tools/Launch.ps1 -Configuration Shipping -Radius 20`. Eight rings keep the transition at least 512 m away at steady state, outside the 500 m photo focus range. Newly visible ordinary tiles use one distant draw outside that square. Previously detailed tiles keep two extra rings before downgrading so changing direction at a boundary does less work.

### What changed

- The [native mesher](Native/HorizonMesh.inl) builds directly from the generated height lattice and surface materials. A 2 m grid adds samples when interpolating an original height would move it by more than 18 cm. Neighboring patches use the same edge rule. Every tile boundary keeps its 1 m spacing. Vertical steps, basins, authored SDF features, edits and lamps keep the detailed path. Dense blocks still supply exact source data and tree placement.
- The [streaming queue](Plugins/SdfTerrain/Source/SdfTerrain/HorizonQueue.inl) tracks outstanding work by ring. Ordinary movement adds the entering strips, keeps unfinished jobs and prioritizes the inner rings. The previous mesh stays live until its replacement is ready. A dirty combined mesh is replaced in full on an edit. Teleporting to a distant tile queues its detailed version before landing or editing.
- [Distant trees](Plugins/SdfTerrain/Source/SdfTerrain/Forest.cpp) share the near assets and keep the existing far leaf cards. Their last detail level groups wood vertices on a roughly 17 cm grid. Separate instance batches keep them out of the near ray tracing and distance field updates. Ordinary distant terrain keeps raster materials and directional shadows and skips individual chunk Lumen cards, distance fields and ray tracing structures. The inner lighting quality settings are unchanged.

### Flight comparison

The same 13.6 s route crosses 11 tile boundaries and includes 15 and 45 m/s travel. Runs used Shipping, D3D12, hardware Lumen, 64 card captures per frame, 1280×720, noon, no VSync and a separate user directory per run. Timings exclude initial fill, screenshots and landing. Peak private memory includes the whole process sampled about every 100 ms. Results use medians of individual run statistics and the single worst frame.

| Setting | Flights | Median | p95 | Worst | Peak private memory | Median completed refill |
|---|---:|---:|---:|---:|---:|---:|
| Phase 4 at 16 | 1 | 10.55 ms | 17.01 ms | 24.40 ms | 10.76 GiB | 510 ms |
| Phase 4 at 20 | 3 | 14.28 ms | 23.42 ms | 36.78 ms | 13.32 GiB | 743 ms |
| Phase 5 at 16 | 3 | 6.04 ms | 9.36 ms | 18.17 ms | 7.72 GiB | 570 ms |
| Phase 5 at 20 | 4 | 6.64 ms | 9.82 ms | 18.13 ms | 8.35 GiB | 571 ms |

[Flight data](Measurements/RadiusMemory/phase5-flight.csv) and [phase 4 controls](Measurements/RadiusMemory/phase4-flight.csv). The pilot combined terrain and simplified branches but kept shared near and far tree batches. Its median was 13.02 ms. Separating the batches was the largest measured improvement. The four subsequent radius-20 flights each published 408–410 new tiles during the timed interval, excluding detail swaps. They had no missed ground checks, transfer fallbacks or frames over 33.33 ms. They finished 7–9 refills before the next crossing or the end of flight. The remaining refills were interrupted. Activating the nearby physics window took at most 73 ms during ordinary flight at radius 20.

The first radius-16 run, the first three optimized radius-20 runs and the matched images preceded the last safeguards for vertical steps at tile edges and lamps. The final package repeated the radius-20 flight at 6.48 ms median and 9.73 ms p95. A live radius-12 test expanded detail from 8 to 12, replaced all 336 combined draws with full terrain, then restored detail 8. After contraction 184 tiles were combined and two extra rings stayed detailed as intended.

### Terrain and lighting checks

At the first complete radius-20 square, 1,392 of 1,681 tiles used combined meshes. [Resident counts](Measurements/RadiusMemory/phase5-terrain.csv) show terrain components dropping from 26,896 to 6,016 and terrain triangles from 14.21 million to 6.54 million. Both elevated-view runs had 35,779 tree sites. The four poses include views from 160 m and 285 m elevation.

[Matched images](Measurements/RadiusMemory/phase5-views.csv) compare four elevated views with a same-build full-detail control and 35 noon and 35 dusk flight frames with the earlier full-detail radius-20 Shipping captures. Every image passed the content check. Median per-frame mean absolute RGB differences on a 0–255 scale were 0.88 for the elevated views, 1.58 at noon and 0.40 at dusk. The largest whole-frame brightness changes were 0.14, 2.15 and 0.62 respectively. Inspection showed small differences in foliage during a turn and animated water near the bridge. No obvious terrain gaps or lighting loss appeared in the inspected views. These samples cannot rule out brief changes between captures or differences at higher resolutions.

The noon probe jumped from the workshop to a previously distant tile 705 m away. After detail and collision arrived, the probe undid a seam cut remotely, returned and checked redo, load and undo. It recovered the original 4,984.36 cm and cut 4,817.54 cm heights. Native tests checked projected area, edge sharing, orientation, perimeter spacing and the original height grid on six tiles. The generation cap and memory reserves are unchanged.

All 12 native tests passed. Development checks covered live view changes, direct transfers, host transfers, recovery and the three lighting modes. A separate save and reload run matched all 144 comparisons.

For timing use `./Tools/TestFlight.ps1 -Configuration Shipping -Radius 20 -Cards 0 -Rounds 3`. Use `-Views` and `-Hour 12` or `-Hour 17.75` separately for image comparisons. For the high viewpoints, use `-Overlooks` and compare with `-Overlooks -DetailRadius 20 -FullBranches`. The latter reproduces the earlier terrain and tree detail levels.

## Phase 4 results

[Terrain simulation](Plugins/SdfTerrain/Source/SdfTerrain/TerrainSimulation.inl) follows the player within three tiles per axis. Two rings cover the 96 m edit ray. The third gives at least 64 m of lookahead, or 1.42 s at 45 m/s. At steady state radius 20 uses 784 Chaos bodies in 49 tiles. All 26,896 terrain chunks still render at full detail. A worker builds shapes from retained triangles and the game thread installs up to one tile per tick. Teleporting keeps the explorer flying until ground is ready under the capsule. Photo focus checks distant triangles up to 500 m. The current game has one moving player. Future independent physics actors or new long-range Chaos queries will need their own coverage.

[Native terrain](Native/Tile.cpp) keeps the workshop state and undo history separately from regenerated columns. When the dense cache exceeds 2,048 columns, the next generation job trims it to the near window and halo. The [runtime landscape](Native/GenerateWorld.py) records invalidated coordinates even for evicted columns. Picks restore visible source columns along the ray. This keeps a distant undo from leaving stale visible geometry. Two more transfer slots, each capped at 2 MiB and allocated on demand, handle rapid pairs of ordinary uploads.

### Shipping flight comparison

The [per-run data](Measurements/RadiusMemory/phase4-flight.csv) uses the same 720p, noon, hardware Lumen route as phases 1–3. Earlier rows use the previous measurements. The phase 4 runs were 20, 16, 20, 20. Each column reports the median of run statistics except for the worst frame and total frames over 33.33 ms. Timing covers the 13.6 s flight. Private memory samples include startup and shutdown.

| Build and radius | Runs | Median | p95 | Worst | Over 33.33 ms | Peak private | Median refill | Publish p95 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Earlier 16 | 3 | 10.93 ms | 17.71 ms | 25.86 ms | 0 | 12.19 GiB | 651 ms | 0.81 ms |
| Earlier 20 | 3 | 14.72 ms | 23.35 ms | 33.98 ms | 1 | 15.61 GiB | 809 ms | 0.78 ms |
| Phase 4 at 16 | 1 | 10.55 ms | 17.01 ms | 24.40 ms | 0 | 10.76 GiB | 510 ms | 0.33 ms |
| Phase 4 at 20 | 3 | 14.28 ms | 23.42 ms | 36.78 ms | 3 | 13.32 GiB | 743 ms | 0.32 ms |

All phase 4 timed runs landed at their requested radii with zero host fallbacks and zero missed ground checks. Each radius-20 run crossed 11 tile boundaries, published 420–425 new tiles in flight and completed 8–9 refills before the next crossing or end of flight. The slowest normal promotion took 144 ms. Radius 20 saved 2.29 GiB of peak private memory. Publication p95 fell about 58%, while flight p95 was essentially unchanged. Median GPU samples were 13.85 ms at 20 and 10.22 ms at 16. The remaining frame cost warrants profiling distant rendering before increasing the limit. The worst frames varied, and the runs are too short to establish long-session stability.

### Collision, persistence and lighting

The [memory samples](Measurements/RadiusMemory/phase4-memory.csv) count live shapes, terrain ray tracing geometries and forest sites. At radius 20 the initial square retained about 288.5 MiB of CPU point and index capacity and 1.62 GiB of always-loaded terrain distance field mips. The source count is from the latest tile build. The ray tracing count includes all initialized terrain geometries, including those awaiting residency. These are partial costs. The process samples include other allocations. The final Shipping probe dropped from 12,189 to 12,139 MiB after a forced collection.

The [Shipping probe](Measurements/RadiusMemory/phase4-probe.csv) checked landing and walking, then teleported 321 m to a visible tile without collision. The landing guard blocked immediate descent. The distant focus query agreed with the promoted Chaos surface within 1 cm. The largest queue had 42 tiles and the slowest promotion took 933 ms during teleports. After returning to the workshop the test cut through a four-chunk seam, saved, left, undid the cut remotely and returned. The measured ground changed from 4,984.35 cm to 4,817.53 cm and back. Redo and load reproduced the lowered surface. A height of −1 marks a remote seam outside simulation. The last undo and collection restored the original height.

The [35 matched noon views](Measurements/RadiusMemory/phase4-noon.csv) compare the previous and new Shipping builds at radius 20. All contained scene content. Median per-frame mean absolute RGB difference was 1.45 on a 0–255 scale. The maximum whole-frame brightness change was 0.884. The largest local differences were in foliage during the turn at step 608. No clear lighting degradation was visible in that pair. These samples do not establish all-weather or long-session behavior.

The timed runs preceded a final native refinement to restore the entire pick rectangle at diagonal corners and bound visibility metadata in small windows. The final build passed all 12 native tests, live resizing, direct and host streaming stress, recovery, a fresh-process workshop reload with 144 matching comparisons, and hardware, software and raster lighting checks. Reproduce the final capture and edit probe with `./Tools/TestFlight.ps1 -Configuration Shipping -Radius 20 -Cards 0 -Views -SimulationProbe`. Omit both switches to measure ordinary flight.

## Phases 1–3 implementation and flight tests

Play accepts radii up to 20, with the original 4 GiB system commit, 2 GiB physical and 1 GiB local GPU reserves. The default is still 1. Radius 16 covers 1,089 full tiles (2,112 m across). Radius 20 covers 1,681 (2,624 m across). These earlier tests used full-window collision, trees, full terrain, the same material quality and the existing lighting settings.

- [Direct uploads](Plugins/SdfTerrain/Source/SdfTerrain/SdfTransfer.cpp) share five GPU buffers across the sixteen draws of a regular tile. Each draw has its own stream offsets, typed views, index range and matching ray tracing geometry. References keep old buffers alive for unaffected neighbors after an edit. Irregular layouts and partial replacements use independent buffers. The final build releases the CPU render positions and indices after conversion on successful direct transfers. Host uploads keep their CPU data. Collision, water, light reconstruction and distance fields still use independent point and face data.
- [The terrain proxy](Plugins/SdfTerrain/Source/SdfTerrain/SdfTileComponent.cpp) requests residency for evicted or pending ray tracing geometry and waits for it to become usable. UE's normal eviction policy stays enabled. During the first Development flight at 16, 91 proxies requested reactivation and 91 resumed submission. No eviction diagnostic appeared.
- [The streamer](Plugins/SdfTerrain/Source/SdfTerrain/TerrainStream.cpp) keeps dense cave lighting around the 3×3 material atlas with one additional tile of lookahead. Workers rebuild incoming bricks from retained triangles. Only matching live meshes receive results, one prefetched tile per tick. A teleport can briefly show outdoor lighting until the new page is ready. Lamps remain tied to loaded terrain. The Development flight at 16 peaked at 400 live bricks, down from 17,424 at full residency.

### Test conditions

The Windows Development and Shipping game targets were built and staged with the new CUDA library in the existing workspace packages. Tests used 1280×720 D3D12, hardware Lumen, 64 card captures per frame, a frozen clock, an isolated profile per run and no VSync. The [flight route](Plugins/SdfTerrain/Source/SdfTerrain/FlightBench.inl) travels at 15 and 45 m/s, turns across negative coordinates, returns over water, lands and walks. Timing excludes initial fill, screenshot capture and landing. Peak process private bytes were sampled about every 100 ms over the whole run. They can miss brief peaks. Windows commit also depends on other applications.

The previous build's radius-16 control used `-SdfHostMesh` and `-DPCVars=r.RayTracing.UseReferenceBasedResidency=0`. That let the old build fill the window and avoided a known diagnostic during the control. The candidate uses normal GPU transfer and ray tracing residency. The control is a useful lighting reference, not a strictly isolated performance comparison. The same-build comparison between radii uses Shipping on both sides.

The first Development candidate (PackTime16) preceded two final refinements that released CPU render scratch buffers and limited material updates to tiles near the old or new center. The first Development attempt at 20 dropped to 19 during fill. The first Shipping attempt at 20 filled completely and dropped to 18 in flight. Both are excluded from performance comparisons. Runs with a changed radius are unsuitable for comparing equal coverage.

### Results

At radius 12, with normal direct uploads and hardware Lumen, [steady process commit](Measurements/RadiusMemory/direct-comparison.csv) dropped from 12,916 to 9,137 MiB, a saving of **3.69 GiB (29%)**. The GPU reading fell by 2,401 MiB. Both builds produced the same 625 tiles and 13,031 trees without host fallbacks in these runs. This is the measured combined change across the three phases.

[Shipping flight timings](Measurements/RadiusMemory/implementation.csv) below use three completed flights at each radius, including one pair in reverse order. Each figure is the median of the three run statistics except for the single worst frame and total frames over 33.33 ms. The CSV includes earlier Development controls for context. Shipping has no Development log counters. See [excluded runs](Measurements/RadiusMemory/resized.csv) for every automatic resize, including the two additional old-build control attempts.

| Radius | Frame median | p95 | p99 | Worst | Frames over 33.33 ms | Peak private memory | Median refill |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 16 | 10.93 ms | 17.71 ms | 20.97 ms | 25.86 ms | 0 | 12.19 GiB | 651 ms |
| 20 | 14.72 ms | 23.35 ms | 27.50 ms | 33.98 ms | 1 | 15.61 GiB | 809 ms |

**Use 16 for smoother flight.** At 20, median frame time rose about 35% and p95 rose about 32%. Of 11 crossings on each run, 9 at radius 16 and 8 at radius 20 had a fully ready window again before the next crossing or the end of flight. All six runs completed landing with the full square. Radius 20 recorded 4–7 transfers via the host per run when the CUDA transfer slots were busy, compared with zero at 16. Those events alone do not explain the timing difference. The 13.6-second flights do not establish long-session stability or behavior at higher resolutions.

The [matched lighting checks](Measurements/RadiusMemory/lighting.csv) compared 35 noon and 35 dusk frames per candidate with the old Development control. The first Development candidate at 16 had a median per-frame mean absolute RGB error of 1.57 at noon and 0.12 at dusk on a 0–255 scale. The final Shipping build at 20 measured 1.65 and 0.12. Its maximum change in whole-frame mean brightness was 1.02 at noon and 0.31 at dusk. Inspection found the largest local changes around foliage on a turn and moving water near the bridge. No clear lighting loss was visible in the samples. The two builds, radii and upload paths differ. These comparisons do not prove identical pixels or cover every camera or transition.

### Validation

All 12 native CTest cases passed. Development passed live resizing (9 → 81 → 25 → 81), transfer and collision verification, host fallback, streaming recovery, hardware and software Lumen and raster lighting tests, and the two-process save journey with 144 matching comparisons. The flight tool also checks for a radius change, skipped ray tracing instances, a light window exceeding 400 bricks and blank screenshot samples.

To repeat a timing run, use `./Tools/TestFlight.ps1 -Configuration Shipping -Radius 16 -Cards 0` and then 20. Add `-Views -Hour 12` or `-Views -Hour 17.75` for matched screenshots. Compare the same 35 numbered poses through step 930 per time of day. The scripted turn and the final water views are sensitive to temporal history. Interactive play can differ with resolution, camera orientation, other programs and longer sessions.

## Original investigation

The original direct mesh upload at radius 12 spent about **2.4 GiB on alignment alone**. Changing the upload path in the same Development executable recovered **2.15 GiB of steady process commit** with hardware Lumen still on. The tests below informed the implementation.

## What we measured on 15 December 2026

The [stationary capture summary](Measurements/RadiusMemory/summary.csv) contains one fresh process per configuration. The workspace Development EXE and CUDA DLL matched the SHA-256 hashes of the tested external package. All runs used D3D12 at 1280×720, a frozen clock, a stationary workshop camera, isolated user directories and the normal memory guard. Each filled the requested square and recorded 720 ready frames. Steady values below are medians of the last 600. Peak includes generation. GPU values are Unreal's local GPU usage readings. The columns measure overlapping resources and must not be added together.

| Radius | Lighting and upload | Steady commit (GiB) | Peak commit (GiB) | Steady working set (GiB) | Steady GPU (GiB) | Minimum free system commit (GiB) |
|---:|---|---:|---:|---:|---:|---:|
| 1 | Hardware, direct | 5.34 | 5.34 | 2.27 | 3.02 | 15.78 |
| 12 | Hardware, direct | 12.61 | 13.01 | 5.50 | 7.09 | 8.13 |
| 12 | Hardware, host | 10.47 | 10.91 | 5.82 | 4.51 | 10.01 |
| 12 | Software, direct | 12.35 | 12.78 | 5.54 | 6.82 | 8.36 |
| 12 | Raster, direct | 10.42 | 10.42 | 4.80 | 5.66 | 10.63 |
| 14 | Hardware, direct | 15.02 | 15.65 | 6.61 | 8.38 | 5.71 |
| 16 | Hardware, host | 14.07 | 15.14 | 8.40 | 5.51 | 6.15 |

At radius 12 every run produced 625 tiles, 10,000 chunks and 13,031 trees. Switching to software tracing saved about 267 MiB of steady commit. The raster control also removes Lumen resources and changes rendering, so its difference is not an estimate of ray tracing cost alone. Leave the current lighting settings in place.

### Why the upload layout stands out

- [SdfTransfer.cpp](Plugins/SdfTerrain/Source/SdfTerrain/SdfTransfer.cpp) gives every chunk separate position, tangent, UV, color and index buffers. The direct copy requests UAV-capable buffers to get independent state transitions and zero destination offsets. UE 5.9 selects placed resources for this case. See `FD3D12PoolAllocator::GetResourceAllocationStrategy` in `D3D12PoolAllocator.cpp` and `MIN_PLACED_RESOURCE_SIZE` in `D3D12Allocation.h`. Pool alignment here is 64 KiB.
- In the [earlier Shipping flight](CHUNK_STREAMING_PLAN.md) (local capture `20261215-124733-416/Project-3/transfer.csv`), the first 625 distinct tiles at radius 12 transferred 698.4 MiB. Of these, 620 used the regular column path for all 16 chunks with 1,081,344 bytes per tile. This is 66 KiB per chunk across five streams, which together occupy at least 320 KiB at that alignment. The regular tiles alone predict **2,460.6 MiB** of padding. This estimate excludes the five exceptional tiles.
- In the separate Unreal Low Level Memory Tracker (LLM) pair, the final platform `D3D12AllocatorUnused` reading fell from 2,697.1 to 233.2 MiB with `-SdfHostMesh`. The difference of **2,463.9 MiB** agrees with the layout calculation. This counter includes other pool slack. It is neither a leak measurement nor a guarantee that all of it returns to Windows.
- The host path retains additional CPU attributes and colors. Its platform `FMalloc` reading rose by 434.5 MiB. The uninstrumented comparison is the better estimate of net savings from this particular switch. It does not establish the speed or memory of a future packed implementation.

### Other consumers

Between radii 8 and 12 the instrumented direct path added 336 tiles and about 4,148 MiB of process commit, or **12.35 MiB per additional tile**. Final platform readings grew by roughly 1,543 MiB in Unreal's CPU allocator, 1,339 MiB in unused D3D12 pool space, 352 MiB in graphics and 878 MiB outside tracked categories. These are broad accounting buckets. The following code estimates overlap them.

- [Cave lighting](Plugins/SdfTerrain/Source/SdfTerrain/LightBricks.h) keeps 32 KiB of blocked edges, 64 KiB of light cells and 1 KiB of roof data per chunk. At radius 12 those arrays alone occupy 947 MiB. Only the inner 3×3 tiles sample [the atlas](Plugins/SdfTerrain/Source/SdfTerrain/HillsideLight.cpp). The distant material disables the field, but [conversion](Plugins/SdfTerrain/Source/SdfTerrain/TerrainStream.cpp) builds a brick for each play chunk.
- [Native terrain](Native/Tile.cpp) retains source chunks across the square plus a one-chunk border. The [voxel arrays](Native/Reference/src/world.h) alone take about 325 MiB at radius 12 for 102×102 chunks, before heights, tree references and allocator overhead.
- [Render data](Plugins/SdfTerrain/Source/SdfTerrain/SdfRenderData.h) retains CPU positions and indices alongside collision points and faces. [Physics](Plugins/SdfTerrain/Source/SdfTerrain/SdfCollision.cpp) also holds cooked shapes. A regular 1,536-vertex, 1,536-index chunk has about 48 KiB across the four input arrays before allocator rounding. Verify capacities, lifetimes and collision ownership before counting savings. Async cooks and their fallback, water, light generation, ray tracing and proxy recreation all need auditing.

## What changed during flight

The [radius 16 flight checks](Measurements/RadiusMemory/flight.csv) used `-SdfHostMesh -SdfFlight` and hardware Lumen. The first run held radius 16 through 11 tile crossings and landed with 1,089 tiles. Early in flight UE logged an evicted `SdfTile` ray tracing instance, skipped it and spent 790 ms handling the diagnostic in Development. The worst frame was 809 ms. Some new crossings interrupted a previous refill. Holding the requested radius does not imply all outer tiles were continuously ready.

The second run added `-DPCVars=r.RayTracing.UseReferenceBasedResidency=0` for that process. It also held 16 and landed. There was no eviction report and the worst flight frame was 29.3 ms. Flight p95 was similar at 23.5 and 23.6 ms. Sampled peak private bytes rose by 20.5 MiB, well within possible run variation. This single pair points to residency handling as a separate issue. It does not justify globally disabling eviction or predict memory at larger radii.

Both runs sampled private process bytes from Windows about every 100 ms across launch, fill, flight and exit. These peaks can miss short spikes. The flight CSV's `committed` field counts tile publications, so use the separate samples for memory. Flight frame times are in milliseconds. The diagnostic count is the number of messages, since Unreal may only report a failed check once. No image comparison was performed for these memory experiments.

## Implementation sequence

1. **Pack regular GPU uploads by tile.** Add counters for requested bytes, aligned bytes, pool capacity, live and retiring allocations, and fallback copies. Prototype five buffers per full tile in [SdfTransfer.cpp](Plugins/SdfTerrain/Source/SdfTerrain/SdfTransfer.cpp). Copy each chunk's stream into its range. A regular tile would occupy about 1,152 KiB instead of 5,120 KiB, saving 3.875 MiB per tile before overhead. Preserve the chunk draw and culling boundaries. Handle vertex fetch, SRV ranges, index offsets and ray tracing offsets together in [SdfTileComponent.cpp](Plugins/SdfTerrain/Source/SdfTerrain/SdfTileComponent.cpp). Keep fences, barriers and residency updates. Retain existing buffers for partial edits initially, then consolidate heavily edited tiles. Track old shared pages until the last proxy and GPU work retire. Require at least 2 GiB less steady process commit at radius 12 and no fallback increase before enabling by default.
2. **Fix ray tracing residency during flight.** Check how the dynamic proxy registers its geometry with UE's reference tracking. The current path tests `IsValid()` before submission. UE 5.9 checks eviction and pending builds separately in `Renderer/Private/RayTracing/RayTracing.cpp`. Instrument references, reactivation, outstanding builds and skipped instances. Request residency before submission and defer unavailable geometry until ready. Verify it returns to the ray tracing scene and lighting remains stable. Simply suppressing the diagnostic could leave terrain missing from indirect lighting.
3. **Keep dense cave data near the player.** Start with a 5×5 tile window covering the visible 3×3, propagation neighbors and movement margin. Populate incoming bricks asynchronously from retained triangles before changing materials. Remove outgoing field references safely, rebuild dirty edges and preserve lamps independently. At radius 12, limiting the arrays to 25 tiles would avoid about 909 MiB of raw storage. Test torch changes, caves, negative coordinates, fast reversals and teleports against the full solve. This is separate from Lumen.
4. **Separate simulation range from visibility.** Instrument retained mesh capacities, Chaos shapes, source voxels, distance fields, ray tracing structures and forest instances, including pending work and memory released after collection. Keep full simulation for reachable ground, edits, active bodies and queries. Size a prefetch margin from speed and measured worst-case promotion latency. Promote before landing or editing, and gate movement at unready terrain after teleports. Preserve saves and edits in a sparse store before trimming native source data. Release redundant CPU copies only once every consumer can reconstruct them or has finished. Recheck resident cost before choosing the next radius.
5. **Give long views a cheaper terrain representation.** For a much larger horizon, keep the full-detail inner square and stream coarser meshes in outer rings. Combine distant draws, simplify trees, bound ray tracing and lighting work by visible effect, and generate coarse tiles directly from terrain inputs. Stitch borders and keep the previous representation until the replacement is ready. Preserve silhouettes, water and edited landmarks. Replace repeated full-square searches with incremental queues for the entering strips. Expose view distance separately so the meaning of full-detail generation stays clear.
6. **Raise limits in measured steps.** Keep the 4 GiB commit, 2 GiB physical and 1 GiB local GPU reserves. Account for queued uploads and recently retired data before admitting a ring. Update console and launch clamps, [native window validation](Native/Tile.cpp), test ranges and HUD together. Test 16, then 20 and 24. Treat 32 and 40 as view-distance experiments until measured. At the same cost as 841 tiles today, 1,681 tiles need about half the incremental cost per tile and 6,561 need about one eighth. Packing alone cannot supply that reduction.

### Verification for each step

- Compare fresh runs and live expansion, shrink and re-expansion. Log requested and actual radius, per-owner bytes, process commit, minimum free system commit, local GPU use, fill time and time to recover after eviction. Repeat a flight loop through multiple collections and check whether memory plateaus. Repeat the [low-commit test](MEASUREMENTS.md#packaged-development-at-radius-12).
- Alternate baseline and candidate runs on the same build and route at least three times. Compare median, p95, p99, worst frame, frames over 33 ms, publication time and tile refill time. Reject resized pairs. Require no repeatable regression in flight frame times or refill time, and investigate outliers.
- Verify direct and fallback transfers, ray tracing geometry, live seam edits, undo, saves, water, tree removal, collision on landing and return travel. Compare matched noon and dusk frames on the same flight, checking that each image has scene content before comparing terrain seams, shadows, foliage and cave illumination.

### Reproducing the measurements

Use the packaged Development binary directly with a separate output and user directory per run. Substitute the required radius and paths.

```text
-d3d12 -windowed -ForceRes -ResX=1280 -ResY=720 -NoVSync -nosplash -unattended -nosound -SdfFreeze -SdfRadius=12 -SdfDistanceCapture="<out>" -UserDir="<out>/Profile" -abslog="<out>/run.log"
```

Use no extra flags for hardware direct, `-SdfHostMesh` for hardware host, `-SdfSoftware` or `-SdfRaster` for lighting controls. Add `-LLM -LLMCSV -LLMWriteInterval=1` for the instrumented rows only. Read `distance.csv` and the final platform sample in `Profile/Saved/Profiling/LLM`. The start value is the first terrain capture sample, after engine startup. LLM changes timing and memory usage. Compare like with like.

# SdfCraft | Remaining work

The goal is a packaged UE 5.9 game that preserves the original hillside workshop, forest, editing and save experience, adds the cove and enhanced lighting, and demonstrates performance against the Vulkan game on the same machine.

Use this as the active plan. The [original milestones](PLAN.md) and [measurement history](MEASUREMENTS.md) describe the work already done. Streaming, adaptive edits, collision, instanced forests, lighting, water and camera tools are playable. The remaining work is to prove they work together, close gaps and deliver a reproducible build. Keep optional investigations in [technical debt](TECHNICAL_DEBT.md).

## 1. Finish the workshop playthrough

**Complete.** The [workshop journey](Tools/TestJourney.ps1) now runs as part of the full release checks. [Compare the saved and returned views](Measurements/Journey/index.html) or [review the results](MEASUREMENTS.md#workshop-save-and-return).

- [x] Start from a known seed in a temporary slot. Cross a 64 m tile seam and a 16 m chunk seam, mine continuously, carve a walkable arch, paint a surface and undo and redo a cross-boundary change. Verify targeting, movement and collision on both sides.
- [x] Mount a torch in the tunnel, open and close a light shaft and damage one instanced tree. Check that removing torch support removes its light, then undo. Leave an intact neighbor and a damaged tree for comparison.
- [x] Save at dusk, exit, relaunch and load that same slot. Compare world-space probes, materials, collision, torch support, clock and tree damage with the saved state. Fly far enough to evict the area and return. Check the tunnel and the bridge again.
- [x] Capture the workshop, tunnel, watchtower, bridge and cove at fixed viewpoints. Verify connected water changes after digging and dry tunnels stay dry. Record any differences separately from the timed replay.

Two fresh Shipping slots passed across four processes. All 360 comparisons passed after restart, eviction and return or between fresh slots. Reload left both saves unchanged. The runner uses isolated test slots and drives movement and tool commands directly. Physical input bindings remain outside this check.

## 2. Close streaming and rendering gaps

**Complete.** [Compare the recorded views](Measurements/StreamingChecks/index.html) and [review the checks and limitations](MEASUREMENTS.md#streaming-and-rendering-checks). The [runner](Tools/TestStreaming.ps1) covers the packaged game and editor diagnostics.

- [x] Stress rapid edits while crossing negative coordinates, changing radius and teleporting. Check urgent work ordering, stale job rejection, memory reuse and eviction. Include teardown with queued work, resize and a mismatched adapter or an explicit test of the mismatch branch. Confirm host fallback and recovery.
- [x] Repeat the [terrain visibility regression](Measurements/Occlusion/Visibility/index.html) in motion. Check terrain and tree instances in depth, shadow, velocity, Lumen Scene and reflections through a cut, undo and reload. Test moving cameras and new topology separately. Check hardware Lumen, software Lumen and raster fallback.
- [x] Review the saved views against the source for silhouettes, seams, material packs and forest placement. Check dusk, torch leakage, underwater edges and focus in motion. List intentional art differences and resolve visible gameplay defects.

The final Development and editor run passed 16 cases with 341 captures. Shipping passed eight cases with 157 captures and both save journeys. The software Lumen fix removed the sky streaks across all eight affected overhead controls. Phase 3 subsequently checked nine returns across two natural garbage collections. Longer memory monitoring remains in [technical debt](TECHNICAL_DEBT.md#streaming-memory-over-long-sessions).

## 3. Demonstrate comparable performance

**Measured, parity still open.** See the [interactive report](Measurements/Performance/index.html), [results and remaining differences](MEASUREMENTS.md#phase-3-performance-comparison) and [reproduction steps](Tools/Parity/PERFORMANCE.md).

- [x] Run identical logical camera steps, flight, repeated mining, tree cuts, CSG edits, lighting changes, radius growth, teleport and return. Verify the initial state and all 32 edit states in an independent replay. Check the framebuffer and every settled footprint.
- [x] Reproduce the uncapped 960 × 540, 128 × 128 controls and the separate radius-eight VSync protocol. Measure catalog preparation, launch, terrain, forest thresholds and startup hitches. Separate the first launch, fresh UE user pipeline cache and warm repeats.
- [x] Record both orders at native 1080p and 1440p for Vulkan, raster and hardware Lumen. Archive frame times, collision and fence endpoints, memory, transfers, queues, settings, binary hashes and images. Keep physical display time unclaimed.
- [x] Profile the waits and graphics passes separately. Test neighboring tile read-ahead in both modes with the same executable. Repeat the stress, cross-process gameplay and save-state checks after protecting the transfer slot.
- [x] Reduce steady GPU cost and time to the full visible forest. The [paired follow-up](Measurements/Steady/index.html) retained the requested footprint, lighting modes, instances and edit states. [Measurements](MEASUREMENTS.md#steady-rendering-and-forest-arrival) include the distance-only control and both run orders.
- [x] Prepare the initial terrain and tree pipelines and center collision before the first tick. [Matched launches](Measurements/FirstFrame/index.html) reached the first forest fence in 46 ms and half coverage in 133 ms. See [launch timing and tradeoffs](MEASUREMENTS.md#first-frame-preparation-and-startup-latency) for both cache conditions.
- [ ] Follow up [first-scene stalls](TECHNICAL_DEBT.md#first-scene-rendering-stalls-and-startup-frame-pacing) and [remaining performance gaps](TECHNICAL_DEBT.md#remaining-performance-gaps). Track first fence and peak tick together. Repeat the paired measurements after changes.
- [ ] Measure truly cold shader and driver caches in an isolated environment. Retain the host's shared caches. Keep the unrelated collision readback investigation deferred.

**Complete when** the [performance contract](PLAN.md#performance-contract) has evidence for every comparable workload and the unresolved regressions are closed.

## 4. Verify release from a clean checkout

- [ ] Inventory the required source, plugin, scripts, assets and licenses. Check repeatable editor setup and named asset updates. Record any optional UE editor integration gaps without making game tests depend on them.
- [ ] Build from a clean checkout without local binaries or caches. Verify the pinned reference, regenerate parity fixtures, run native tests and package Win64 Shipping and Development with the documented CUDA and D3D12 setup.
- [ ] Run [release checks](Tools/ReleaseChecks.ps1), the two-launch journey, transfer and fallback tests, lighting, collision and save compatibility. Include valid older saves and rejected incompatible layouts. Verify the packaged DLL matches the tested build.
- [ ] Deliver the package, controls, save and recovery instructions, known limitations, comparison tables and worst hitch traces. Keep the Vulkan reference available until parity is demonstrated.

**Complete when** a clean checkout reproduces the tested package and a player can complete the workshop journey using the documented controls.

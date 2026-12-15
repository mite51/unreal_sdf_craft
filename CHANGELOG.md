# SdfCraft changelog

## Unreleased — 2026-12-13

Initial local snapshot of the Unreal Engine 5.9 Win64 project. The [play guide](README.md) covers controls and setup. The [remaining plan](REMAINING_PLAN.md) tracks performance and release verification.

### Terrain, foliage and lighting fixes

- Matched ground heights across chunk boundaries to remove hanging strips beneath the terrain, including near the castle. Kept seams sealed around excavations and overhangs.
- Smoothed jagged mountain ridges and improved how grass blends into rock on steep slopes.
- Grounded tree trunks and shrub stems on uneven terrain. Kept full foliage on shrubs and saplings up to 3 m tall and delayed the switch to simpler foliage on larger trees.
- Fixed repeated end grain on mined trunks. Growth rings now continue as lengthwise lines down the sides of a split.
- Reduced shadow shimmer near water, leaf reflections at night and excess foliage brightness at twilight. Moonrise now brightens the hillside as shadows appear.
- Stopped cave torches from lighting exterior walls through solid terrain while preserving direct light through openings.
- Added native regression tests and repeatable visual checks for terrain seams, foliage, cut wood, torchlight and the transition from sunset through dawn.

### Workshop and construction

- Added a playable hillside workshop, bridge, tunnel, watchtower and coastal cove. Added flight, ground movement, jumping, location shortcuts and a terrain status overlay.
- Added terrain targeting, grid-aligned previews, continuous mining, sphere cuts, rounded stone additions, block placement and surface painting. Shapes can be rotated, tilted, raised, lowered and resized.
- Added undo and redo across tile seams for terrain, construction, tree damage and torch changes. Kept the previous visible surface and collision active until the edit is ready.
- Added verified save replacement and reload. The prefab slot preserves mined-tree ownership, light mounts, time and pause state. Compatible older histories can be loaded, and conflicting layouts are rejected. The procedural slot remains separate.

### Forests, materials and lighting

- Added 115 seeded prefab variants across oak, birch, ash, maple, spruce, pine and bush. Intact trees share instanced meshes and two levels of detail. A damaged tree gets its own mesh until restored. Crowns crossing tile borders share a planting site.
- Added Tree Lab editor previews for species, age and seed, with structure guides, biome diagnostics and local preview export.
- Added baked, generated, procedural and classic looks. Split opaque terrain from masked prefab foliage and retained the shared material for procedural worlds. Added repeatable material, atlas and lighting asset tools.
- Added a day and night cycle, time controls, moving cloud shadows, dusk lighting and fixed exposure. Separate sky and torch channels propagate through connected air and respond to changes in shafts, walls and chunk borders.
- Added wall and floor torches with support checks, warm highlights, shadows, emissive flames and Niagara sparks.
- Added terrain and tree surface cards and distance fields for software Lumen. Enabled hardware Lumen GI and reflections on compatible D3D12 devices, with shared ray tracing geometry for tree instances. Kept software Lumen and raster presets.

### Water and photography

- Adapted the supplied TestWater materials for the cove and bridge. Added selectable water looks, animated ripples, foam, wet banks, depth coloring, underwater fog and submerged highlights.
- Added fixed-level water coverage that responds to digging, sealing and streaming. Disconnected passages drain after terrain publication.
- Added photo mode with a hidden HUD, paused clock, time adjustment, point focus, manual focus and screenshot capture.

### Terrain, rendering and startup

- Integrated the pinned native terrain and SDF code through a CUDA DLL and Unreal runtime plugin. Added a streamed 3×3 grid of 64 m tiles, each divided into sixteen editable chunks, with source caching and stale job rejection.
- Added direct CUDA-to-D3D12 terrain buffer sharing, GPU fence synchronization, transfer slot protection and host upload fallback. Ordinary terrain also has a CPU fallback. Authored scenes and editing require CUDA.
- Added parallel ordinary meshing and up to two adaptive workers, incremental remeshing, reusable refinement results, specialized SDF evaluation, GPU split and edge-flip work, CUDA Graph submission and frame-aware GPU scheduling.
- Pipelined dirty tile builds, mesh conversion and asynchronous Chaos cooking. Cached water intersections and published related terrain, collision, lighting and water changes together.
- Added immutable terrain draw batches and conservative terrain visibility to prevent holes during motion. Prioritized the center, then in-view chunks, and added read-ahead for neighboring tiles.
- Started CUDA and spawn tile work during loading. Added early font handling, high-priority material pipeline preparation and collision preparation for the prefetched center tile.

### Verification and tooling

- Added native regression tests, a pinned reference check, packaged Development and Shipping workflows, and automated workshop journeys across restart, eviction and return.
- Added movement, negative-coordinate seam, collision, fallback, recovery, save compatibility, water, lighting and rendering checks. See the [journey](Measurements/Journey/index.html) and [streaming views](Measurements/StreamingChecks/index.html).
- Added paired Vulkan and Unreal replays, CUDA and Unreal Insights profiling, and offline reports for [workshop performance](Measurements/Performance/index.html), [forest coverage](Measurements/Steady/index.html) and [startup](Measurements/FirstFrame/index.html).
- Retired the experimental asynchronous collision readback path after paired tests showed no reliable end-to-end gain. CPU geometry is still needed. The [technical debt register](TECHNICAL_DEBT.md) records this decision and the remaining startup and rendering work.

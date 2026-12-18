# SdfCraft

Build and mine individual blocks, climb the castle battlements and explore streamed terrain in Unreal Engine 5.9.

| Modular building | Walkable battlements |
|:---:|:---:|
| [![Timber house with a blue pitched roof and individually editable walls, doors and windows](Concepts/PanelHouse.png)](Concepts/PanelHouse.png) | [![Castle wall walks, stairways and rooftop galleries seen from above](Concepts/CastleOverview.png)](Concepts/CastleOverview.png) |
| **Terrain and water** | **Day and night lighting** |
| [![Water flowing beneath a stone bridge on a forested hillside](Measurements/Water/BridgeWide.png)](Measurements/Water/BridgeWide.png) | [![Workshop lanterns lighting the entrance at sunset](Measurements/Water/HardwareDusk.png)](Measurements/Water/HardwareDusk.png) |
| **Large vistas** | **Mineable terrain** |
| [![A castle and timber house overlooking a forested valley and distant snowy peaks](Concepts/LargeVistas.png)](Concepts/LargeVistas.png) | [![A tunnel mined into the hillside beside the castle exposes soil and stone](Concepts/MineableTerrain.png)](Concepts/MineableTerrain.png) |

[Changelog](CHANGELOG.md) · [Remaining plan](REMAINING_PLAN.md) · [Technical debt](TECHNICAL_DEBT.md) · [Original milestones](PLAN.md) · [Measurements](MEASUREMENTS.md) · [Workshop performance](Measurements/Performance/index.html) · [Rendering and forest comparison](Measurements/Steady/index.html) · [First-frame comparison](Measurements/FirstFrame/index.html)

This is the UE 5.9 Win64 project. The runtime plugin streams a configurable grid of 64-block terrain tiles into the engine Entry map, starting at 3×3 by default. Normal play opens at the hillside workshop. Editing and authored scenes need a usable CUDA device. Direct mesh sharing also needs a matching D3D12 adapter. The CPU fallback provides ordinary terrain. The benchmark retains the earlier procedural scene with collision and editing disabled.

## Timber house and hilltop castle in `test_scene`

Unreal Editor opens **Content → Maps → test_scene** by default. Press **Play** in the selected viewport. Open **Workshop** in the same folder to switch back. Both maps are intentionally empty until play starts. The selected map takes precedence over the standalone `-SdfTestScene` flag.

Run `./Tools/Launch.ps1 -TestScene` to play the [timber house](Concepts/PanelHouse.png) with the Development Editor build. This passes `-SdfTestScene` to Unreal in game mode. Without a scene flag, the standalone launcher still opens the workshop. Rebuild SdfCuda and SdfCraftEditor after pulling the source. For packaged play, rebuild the package and specify `-Configuration Development` or `-Configuration Shipping`.

Use **H** for the house, **N** for the [stairs](Concepts/HouseStairs.png) and **T** for the [upstairs landing](Concepts/HouseLanding.png). The two rooms have open doorways. The exterior doors are static panels. Fly through them or mine the panels to enter on foot.

Use **B** for the [castle](Concepts/HillCastle.png) and **C** for the courtyard. Press **F** to walk once the ground loads. Enter the keep opposite the gate and start at the left end of the [staircase](Concepts/KeepHall.png) along the back wall. The stairs, floors and railings use individually editable cells. Select Deck and press **X** to switch between wood and stone. The stone foundation, approach stairs and blue spires use SDF shapes. Two inverted stair blocks form the [gate arch](Concepts/GateArch.png).

| Height above courtyard | Route |
|---|---|
| 4 m | Exit either side of the keep onto the wall walk. Turn toward the gate and take the short stairs into a front tower. |
| 6 m | Cross the [gatehouse](Concepts/GateWalk.png) between the towers. Short flights at both ends climb to the front battlements. |
| 8 m | From the second keep landing, cross either upper gallery to the corresponding blue-roofed tower. |
| 12 m | Follow the stairs in the keep to its [roof](Concepts/CastleOverview.png). |

In Build mode, select Steps and press **X** for an inverted stone stair. Rotate it with **R** to mirror the gate. For the [open timber stairs](Concepts/HouseStairs.png), place Oak stairs one cell up and one cell across for each section. Press **X** to select the small triangular ends that fit directly below each raised section and complete the two stringers.

The [castle flight](Concepts/GateSteps.png), [porch](Concepts/PorchSteps.png) and placeable stone Steps each use one [stairs primitive](Native/Stairs.inl). In a prefab recipe, call `stairs(center, width, depth, count, climb, base)` in metres. The center includes the solid base, which defaults to zero height. Steps descend toward local +Z in native coordinates. Cell mining cuts the flight and repairing removes that cut. Older saves retain their original stacked boxes. The stair-specific mortar pattern in `Tools/Surfaces.hlsl` is fitted to the two original locations.

### Build and mine in `test_scene`

| Input | Effect |
|---|---|
| 1 + left click | Clear the outlined one-metre cell. This selects the hit piece for building. Away from prefabs, mine terrain as usual. |
| 2 + left click | Cut a sphere through SDF sections or terrain. Generated panels use cell mining. |
| 6 | Enter Build mode. A cyan outline follows the one-metre grid. |
| J | Toggle live building SDF outlines. Cyan adds material and pink cuts it away. |
| Comma / Period | Cycle backwards or forwards through the building sections and cell edits. |
| U | Cycle between both operations, additions only and cuts only while outlines are visible. |
| Middle click | Pick an existing part and its orientation and enter Build mode. |
| Mouse wheel | Cycle through single-cell building pieces. |
| X in Build | Cycle door sections, window halves, framing, gables, partitions, masonry or banner variants for new cells. Repairs of the same type recover the original detail. |
| R / Page Up / Page Down | Turn the preview 90° or adjust its height by one metre. |
| Right click in Build | Place the preview. Aim through a [mined cell](Concepts/PanelHouseMined.png) to repair just that cell, or scroll to fill it with a different single block. |
| Left click in Build | Mine one cell of a prefab. |
| Z / Y | Undo or redo across building and terrain edits. |
| F5 / F9 | Save or load the whole scene. |

[Watermill.cpp](Plugins/SdfTerrain/Source/SdfTerrain/Watermill.cpp) lays out the 8 × 8 m house. The foundation, steps, upper floor, ceiling, chimney and pitched roof use [SDF sections](Native/WatermillSdf.h). The walls, gables, timber framing, doors and windows use [generated geometry](Plugins/SdfTerrain/Source/SdfTerrain/HousePanels.cpp). Each occupied cell owns the geometry inside that metre. The quarter-metre walls have trim on a 6.25 cm grid. [Window openings](Concepts/PanelHouseGlass.png) contain translucent panes with collision. A window and its frame come out together when [mined](Concepts/PanelHouseWindowMined.png).

Mining a panel removes the entire cell. Aim through its opening to restore it or select another block to fill it. Middle-click a panel to copy its orientation and detail. The SDF brush tools apply only to distance-field surfaces. The J overlay shows those shapes. The [earlier SDF viewer](Concepts/TimberHouseSDF.html) documents the all-SDF version.

F5/F9 use `Saved/SaveGames/Hillside/hill-castle-v2.sdf`. The earlier castle, house and mill slots stay separate. Launch with `-SdfTestScene -SdfCastleWalk` to test the routes using character collision. To test picking, replacement and persistence, launch with `-SdfTestScene -SdfViews=<empty-output-directory> -SdfPartProbe`. [HouseMaterials.py](Tools/HouseMaterials.py) regenerates the two architectural materials via Unreal Editor's Python plugin.

To regenerate just the mill's terrain material, close the editor and run the following from the project root.

```powershell
& "$env:UE_ROOT/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" "$PWD/SdfCraft.uproject" -run=pythonscript "-script=$PWD/Tools/Landscape.py" -EnablePlugins=PythonScriptPlugin -SdfMaterialsOnly -SdfMillOnly -unattended -nullrhi -nosplash
```

## Play the workshop

Press **Tab** or **tilde** in a Development build to open the console. Tab again expands it, and a third press closes it. Use the arrow keys for command completion. Escape clears typed text or closes an empty console.

Run `./Tools/Launch.ps1 -Radius 4` or enter `sdf.GenerationRadius 4` in the Development console for a 9×9 square of 64 m tiles (576 m across). Press **I** to see the resident and requested tile counts. The default radius is 1 and the range is 0–20. Coverage follows the player's tile, so the distance to each edge varies with position. Terrain and trees extend to the entire view radius. The nearest eight rings use full terrain meshes. Farther out, a single mesh per ordinary tile follows the same landscape and keeps every border vertex. Distant tree batches use simpler branches, the original far leaf cards and directional shadows. Collision follows the player within three tiles in each direction, up to 7×7 tiles. The outer ring gives the streamer time to prepare ground before it comes within tool range. After a teleport, press **F** to land once the ground below you is ready. Photo focus can still select distant ground. Cave and torch fill use the nearest 3×3 tiles, with one additional ring of lighting data prepared ahead of movement. Farther tiles use outdoor lighting until they enter that area. Fixed benchmark and diagnostic presets retain their original ranges.

Use `./Tools/Launch.ps1 -Configuration Shipping -Radius 20` for a 2,624 m square with the standard eight-tile detail radius. In the Development console, `sdf.GenerationRadius 20` sets coverage and `sdf.DetailRadius 8` sets the full-detail inner radius. The latter accepts 8–20 and is limited to the current view. Set both to 20 or pass `-Radius 20 -DetailRadius 20` for full-resolution terrain all the way out. The **I** overlay reports view radius, detail radius, and the number of distant tiles. See the [flight comparison](RADIUS_MEMORY_PLAN.md#phase-5-results).

Larger windows fill from the center outward. If available Windows commit falls below 4 GiB, free physical memory falls below 2 GiB, or the reported local GPU budget has less than 1 GiB left, the game reduces the radius toward 1. The HUD shows the reason and the new radius. Enter a larger radius again to retry after freeing memory. Sudden increases in memory use can still cause allocation failures. See the [radius 12 tests](MEASUREMENTS.md#packaged-development-at-radius-12) for measured costs and an example of automatic reduction.

After changing the native streaming code, rebuild both SdfCuda and SdfCraftEditor. Run `./Tools/TestDistance.ps1 -Configuration Editor -Live` to check radius changes in one session. The test expands from 9 to 81 tiles, cuts and undoes a seam edit, visits the cove, shrinks to 25 tiles and returns to 81. It saves screenshots and frame data under `Saved/Distance` without saving the workshop.

Run `./Tools/TestFlight.ps1 -Configuration Shipping -Radius 20 -Cards 0 -SimulationProbe` to test boosted flight, landing, a walk across the workshop seam, teleports, a cut, distant undo, redo and save reload. This uses a separate test profile and writes `simulation.csv` and `probe.csv` under `Saved/Flight`. Omit `-SimulationProbe` for timing only. Add `-Views` for fixed-camera flight samples, or use `-Overlooks` separately for four elevated views through the detail transition. Combine `-Overlooks -ResizeDetail` to expand the detailed region to the full view and restore it without restarting.

After rebuilding the package, run `./Tools/TestDistance.ps1 -Radii 1,2,4` for sequential, stationary captures at 1280×720 with VSync off and the clock frozen. Add `-Software` or `-Raster` to compare lighting modes. Each fresh process fills its range, warms up for 120 ready frames, then records 600 steady frames. `Saved/Distance` contains raw frame CSVs and a summary of readiness time, frame percentiles, worst frame including streaming, tree counts, process working set, process commit, available system commit and local GPU use. Readiness measures collision and mesh publication. GPU presentation can follow later. These measurements include per-frame capture overhead. Start with small radii and increase gradually. Radius 16 requests 1,089 full tiles. Radius 20 requests 1,681 and can still trigger the memory guard. See the [radius and flight measurements](RADIUS_MEMORY_PLAN.md#implementation-and-flight-tests).

Run `./Tools/TestFlight.ps1 -Radius 4 -Cards 300,0 -Rounds 2` to compare the original Lumen capture budget and the project setting on a moving flight. Add `-Views` for a separate fixed-step visual comparison or `-Hour 17.75` for dusk. The route crosses fresh terrain at 15 and 45 m/s, turns back toward the workshop, lands and walks across a seam. Logs, timings and images go to `Saved/Flight`. See the [streaming investigation](CHUNK_STREAMING_PLAN.md) for the results.

| Input | Action |
| --- | --- |
| Mouse, WASD, Q / E | Look, move, descend / ascend in flight |
| Hold either Shift | Fly at 3× speed (45 m/s), including vertical movement. Release to return to 15 m/s. |
| F, Space | Toggle walking when the area is ready, jump while walking |
| H / B / N / C / T | Workshop, bridge, tunnel, cove or watchtower |
| V | Cycle both basins through the original material, three imported TestWater looks and the enhanced basin material |
| F6 | Toggle photo mode. Pause the clock and hide editing tools and HUD |
| Photo mode | Left click to focus on terrain, scroll up for nearer focus or down for farther, Enter to save a screenshot |
| M | Cycle through Baked, Generated, Procedural and Classic |
| P | Pause or resume the sun and cloud clock |
| [ / ] | Hold to scrub backward or forward four game hours per second |
| 5 + left click | Mount a torch on a wall or floor. Click near its base again to remove it |
| 1 / 2 / 3 / 4 | Mine, cut a sphere, add a rounded stone box, paint grass |
| Left click, right click | Apply the selected tool, place a stone block. Hold left to mine repeatedly. |
| R / G | Rotate or tilt the targeted shape by a quarter turn |
| Page Up / Page Down | Raise or lower a shape by 25 cm |
| Up / Down | Increase or decrease the local height of a shape |
| Z / Y | Undo / redo |
| I | Show resident and pending chunks, feature counts and last edit latency |
| F5 / F9 | Save / load the workshop slot |

The ring and box previews use the source editor's 25 cm placement grid. Targeting queries the native landscape. The default save slot is `SaveGames/Hillside/forest-v4.sdf` under Unreal's game Saved directory. F5 replaces the slot after verifying a temporary file. F9 loads it on demand. The v4 slot preserves mined-tree ownership. Start the executable with `-SdfProcedural` to use the previous `world-v3.sdf` slot and procedural layout. The reader also accepts compatible v3 prefab histories and infers missing tree ownership. It rejects saves that specify a conflicting layout. The two slots are independent.

## Terrain and forest lighting

The runtime smooths mountain heights above 78 m before building the ground mesh and collision. Forest placement still uses the original seed and height samples. Existing saves keep tree ownership, though edits near high ridges can meet the surface at a slightly different height. Ordinary terrain chunks share grass and snow coverage at their corners. Ordinary and adaptive ground meet on the same piecewise linear height profile at chunk edges. Walls and excavations retain inward seals.

Play uses temporal anti-aliasing with a continuously moving sun. Run `./Tools/CaptureViews.ps1 -SurfaceProbe` to capture tree bases, the midnight canopy, the terrain underside, two views under the castle, a slope, a ridge and 16 frames at the bridge. The bridge sequence advances the sun by one 60 Hz step per frame with the clouds fixed. Water remains animated. Add `-FXAA` in Development to compare edge stability.

The Windows build requests hardware Lumen for GI and reflections on supported D3D12 devices. It uses Surface Cache lighting and keeps the existing shadow maps. Launch a fresh process for each mode.

| Mode | Launch.ps1 switch | Game argument |
| --- | --- | --- |
| Hardware Lumen with automatic software fallback | default | none |
| Software Lumen | `-Software` | `-SdfSoftware` |
| Direct lighting and screen-space reflections | `-Raster` | `-SdfRaster` |

Each immutable terrain mesh shares a triangle acceleration structure across overlapping render proxies. Edits replace the affected meshes. Each active tree variant shares its ray tracing LODs across instances. A mined tree uses a private replacement until undo. Both Lumen paths build surface cards and distance fields. Software tracing approximates two-sided leaves with the outlines of their masked cards. Raster skips these structures. Cave lighting and torches work in all modes.

Run `./Tools/TestLighting.ps1 -Configuration Shipping -CompareModes` on a DXR machine for three uncapped runs. Each checks the active mode, terrain submissions, tree resources, mining and undo. The summaries include time to world readiness, frame and edit times, and sampled dedicated GPU memory where Windows counters are available. Use `-TreeProbe` for just the current mode. Development `-Diagnostics` checks terrain and tree coverage in Lumen Scene and Reflection View. Add `-Extra '-SdfSoftware'` to repeat those checks with software tracing.

## Sun and torches

Run `./Tools/CaptureViews.ps1 -MoonProbe` on a packaged build or add `-Configuration Editor` to test the editor plugin in game mode. After C++ changes, rebuild the Development editor target before testing in Unreal. Restarting alone can load the previous DLL. The probe captures the valley at 19 times from late afternoon through dawn. It checks that the hillside brightens from 18:17 to 19:10 and is brighter under moonlight than at either horizon crossing. Warm surface lighting fades by sunset, then the moon adds cool ambient light as it rises.

Run `./Tools/CaptureViews.ps1 -DetailProbe` on a packaged prefab build to compare the same canopy at sunset, twilight and midnight, a shrub at two distances, a split oak, and the same mountain face before and after mounting a torch in a mined passage. The probe edits a temporary session and exits without saving. The cave grid stops diffuse torch fill at the first cell open to the sky. Shadowed point lights still illuminate visible surfaces through openings.

The clock starts at noon and runs a full day in 24 minutes. F5 and F9 include the hour, pause state and torch mounts in a trailing `LIGHTING 1` section. Older files open at noon with no torches. The original reader can read the terrain and will drop the lighting section if it resaves the file. Undo and redo include torches and changes to their supports. Select tool 5 and aim at the wall or floor where the handle meets it. Ceiling mounts and foliage are excluded. The scene supports 128 mounts with up to three nearby shadowed lights.

Use `-SdfHour=17.6 -SdfFreeze` for a fixed sun and cloud pose. Exposure is fixed during play as well. The `-SdfNoTreeShadows` and `-SdfNoCloudShadows` switches isolate each shadow contribution. Run `./Tools/TestLighting.ps1 -Configuration Development -Matrix` for captures and repeated edit traces under `Saved/Lighting`. For Lumen Scene and Reflection View, run `./Tools/TestLighting.ps1 -Diagnostics` after packaging Development. Both normal packages cook distance-field shaders. The test waits for the surface cache after cutting the workshop wall and after undo, then checks that the pier between the door and window disappears and returns. Run `./Tools/TestLighting.ps1 -Buffers` to capture SceneDepth and Velocity in the editor game process. For a fresh editor rebuild of the bundled sky and torch assets run the Python command below with `Tools/Lighting.py`, then run `Tools/Landscape.py` for terrain shading.

## Forest and art tools

Shrubs grow within 8 m of a forest edge. The [placement rule](Native/ForestEdge.h) checks eight directions for a crossing of the forest density contour at 0.15 and requires at least two other trees within 12 m. The original climate, seed and shade tests still apply. Placement uses neighboring trees from the generator, so streaming order and cutting down a tree do not move shrubs. Older saves also use the new distribution when terrain regenerates. Launch with the environment variable `SDF_LEGACY_SHRUBS=1` to reproduce the original layout. The source comparison scripts select it automatically.

The native session builds 115 seed variants from the original species and age recipes. The CUDA source job stamps the chosen variant into gameplay voxels. An intact site uses an Unreal instanced static mesh grouped by variant. Shrubs and saplings up to 3 m tall retain all leaf cards. Taller trees switch to a distant LOD that keeps every third spray once the crown occupies a small part of the screen. Separate tiles share one instance when a crown overlaps the border. Mining or CSG at that site removes its instance and generates surviving geometry in the same local frame. Large trunks use the same cross section at every height of a vertical cut so the rings continue down the split. Restoring a tree returns the site to its batch.

Use the editor Output Log to run Tree Lab. It creates a transient preview in front of the current viewport. The log shows cell and triangle counts and the temperature, moisture, forest density and species suitability at each preview anchor. The guides show the skeleton, branch radii and crown ellipsoids.

```text
Sdf.TreeLab 0 2 137 single guides
Sdf.TreeLab 3 2 137 seeds
Sdf.TreeLab 0 2 137 species
Sdf.TreeLab 0 2 137 ages guides
Sdf.TreeLab 0 2 137 single bake
Sdf.TreeLab clear
```

The first three arguments are species, age and seed. Species 0 through 6 are oak, birch, ash, maple, spruce, pine and bush. Ages 0 through 3 are sapling, young, adult and large. Unsupported combinations are skipped. The optional `bake` argument writes or replaces a local `Saved/TreeLab/<slot>-<seed>.treebake` file. This preview export leaves the gameplay catalog unchanged.

Prefab worlds use opaque ground and a separate masked tree material. Procedural worlds use the shared masked material. All three use the terrain atlases and generated classic and tree layers, including the source’s fallback foliage sheets. The procedural look is a simplified HLSL interpretation.

## Meadow grass

Ground grass uses instanced curved blades in short (about 18 cm), medium (42 cm) and long (85 cm) clumps. Clumps use a jittered 35 cm spacing with 28 blades nearby and five at distance. The default mixes connected patches of all three, with short grass along thin edges of the ground's grass cover. Each clump varies in scale and direction. Two-sided foliage lighting, green-to-straw colour variation and root-anchored wind give it a soft meadow appearance.

Grass follows the actual streamed terrain triangles, including cuts, undo and painted grass cover. It avoids steep rock, snow, water basin interiors and collision surfaces above its roots. Grass batches are limited to the nearby view, use a simpler distant mesh and fade by 80 m. They have no collision, cast no individual shadows and are excluded from ray tracing and Lumen geometry. Terrain and tree shadows still shade the blades. Grass shares the terrain's day/night ambient floor and twilight fill, with darker roots, so it remains readable at sunrise and fades to night lighting with the ground. Grass is cosmetic and is regenerated rather than saved as individual plants.

In the Development console, `sdf.Grass 0` disables it, `sdf.GrassStyle -1` restores mixed patches, and styles `0`, `1`, `2` show short, medium or long grass. `sdf.GrassDensity` accepts 0–1 and `sdf.GrassDistance` accepts 10–160 metres. `sdf.GrassLODScale` controls how far the detailed mesh extends (1–32, default 5); set it to 1 for the original transition. This setting applies to grass and updates existing batches immediately. The console log reports the effective detail multiplier and visibility distance when the multiplier changes. A high LOD scale cannot extend the separate visibility limit: use `sdf.GrassDistance 160` to keep grass visible farther away. The command prefix is `sdf.`. Launch with `-SdfNoGrass` to omit both grass sampling and rendering. The **I** inspector reports grass clumps and patches. Rebuild the editor plugin after C++ changes. `Tools/Grass.py` regenerates `/Game/Terrain/M_Grass` through the editor Python command used for the other material tools; packages need a fresh cook.

Run `./Tools/CaptureGrass.ps1` after rebuilding the editor for fixed-camera captures of all three sizes, mixed grass, disabled grass, a mined patch and undo. It checks that clumps disappear after mining and return on undo. `grass.csv` records clump counts and a brief 60-frame timing sample after warmup; use it as a local comparison rather than a general performance guarantee. Add `-Radius 4` to check a larger streamed world or `-Raster` for direct lighting. Use `-LODScale 1` and `-LODScale 5` for the detail-distance comparison, and `-Width 1920 -Height 1080` for 1080p. `-Hour 6.4` checks sunrise, `-Hour 0` checks night, and `-GrassDistance 160 -LODScale 20` checks the separate draw and detail controls. Results go under `Saved/Grass`.

## Water and photography

Visit the cove with **C** or the bridge with **B**. Both have a fixed water level. Digging a channel below that level connects air pockets to the pool, including through a submerged passage. Sealing the channel drains the disconnected side on the next terrain publication. This is a connectivity model with a permanent source in each basin. It does not simulate fluid volume, waves travelling through channels, or swimming.

Each basin tracks a 20 cm grid from the surface to 4 m below it. The cove spans 24 × 22 m at elevation 42.4 m. The bridge pool spans 12 × 20 m at 48.25 m. The visual edge follows triangle intersections, and a texture darkens the wet bank. The camera gets underwater fog within connected wet cells. Passages narrower than a cell may be missed. Unloaded tiles are closed. Previous saves retain their authored terrain, so saves made before the bridge excavation can have a dry arch. A new session starts with both basins.

The default `-SdfWater=4` uses the separate MI_Basin material derived from TestWater. Values 1–3 select the three imported instances and 0 selects the original terrain look. Run `Tools/BasinMaterial.py` using the same Unreal Python command as Landscape.py to regenerate the enhanced material parameters and glints. The original TestWater assets are preserved.

**F6** freezes sun and cloud time while leaving ripples animated. Fly to compose, use **[** and **]** to adjust time, and pick a focus distance on collision geometry. Water and leaves are excluded from the focus trace. **Enter** saves a clean screenshot in Unreal's Saved/Screenshots directory. **F6** restores the prior clock state and turns off depth of field for editing.

`./Tools/CaptureViews.ps1 -Configuration Shipping -WaterTiming` runs the camera, water, cut, undo, reload and focus sequence with an uncapped water visibility comparison. Use `-WaterProbe` for the same sequence capped at 120 fps without the timing loop. Both use a private save under Saved/Views. The lighting comparison remains available through `TestLighting.ps1 -CompareModes`.

## Asset tools

The seven imported assets in `Content/Shader_Water` come from the supplied UE 5.2 TestWater project, retaining its Unreal asset paths. The example level and redirectors are excluded. The project copy of `MM_Water` measures the visible depth behind the surface so the foam follows the current depth buffer even in raster mode. The foam width therefore depends on the viewing angle. To recreate this adaptation from a fresh copy of the supplied master, run the editor command below with `Tools/CoveWater.py` in place of `Tools/Landscape.py`. The saved master already includes the change.

To regenerate the terrain material after building native and editor targets, keep the sibling source checkout available and run the following commands. AtlasBake reads the sibling's texture generators. Normal packaging uses the saved Unreal assets. The editor script imports missing atlases and reconstructs the master material. For changed source images, reimport the textures before rebuilding the graph.

```powershell
cmake --build Intermediate/Native-12.8 --target AtlasBake --config Release
Push-Location Intermediate/Native-12.8
& ./Release/AtlasBake.exe
Pop-Location
& "$env:UE_ROOT/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" "$PWD/SdfCraft.uproject" -run=pythonscript "-script=$PWD/Tools/Landscape.py" -EnablePlugins=PythonScriptPlugin -unattended -nullrhi -nosplash
```

Run the same editor command with `Tools/TestTreeLab.py` to check the preview and bake commands. Run `./Tools/CaptureViews.ps1 -Configuration Shipping` for five camera views, three alternate workshop packs and five cove water comparisons. Run `./Tools/TestArrival.ps1` for two VSync-on hillside passes over the source radius-eight disk. See [measurements](MEASUREMENTS.md) for timing boundaries.

## Verify edits

After packaging, run `./Tools/TestEdits.ps1` for Development or `./Tools/TestEdits.ps1 -Configuration Shipping` for Shipping. The test creates an isolated save, screenshot, `edits.csv` and `edit.json` in Saved/EditTests. It lands a character on the terrace, walks across x=16, checks both sides of a cut at x=0, saves, undoes, reloads, refills, mines twice, places a block, carves through the workshop wall and checks undo and redo. It then mines one tree, saves, undoes, reloads and restores the original damage count. The seam cut should replace four chunks across two tiles. The wall cut should replace two chunks within one tile.

`edits.csv` records one row per published edit. Action IDs follow SdfAction in SdfNative.h. Total time runs from worker dispatch through registration of the last component. Input queue time and display latency are outside this interval. Mesh time includes the adaptive phase, which includes CUDA kernel timings. The cooking window starts at the first component submission and overlaps any remaining mesh work. These columns cannot be added together.

The native tests cut at x=32 inside a tile and sample workshop coverage every 10 cm. SceneParity.cpp loads the runtime save through the original source reader and compares five adaptive partitions with two independent source builds. It excludes triangles touching the 2 cm boundary band where the source adds skirts. A separate castle test checks edge coverage and each subdivision against the neighboring heightfield. The interior comparison checks counts and matches triangles by centimeter-rounded positions, winding, packed normals, features and materials. CUDA refinement varies between runs. The test compares the fraction of matching triangles against the reference's own repeatability. The topology and accuracy suite runs twice, once with the original CUDA launchers and once with the runtime launchers. The latter combine coarse counts, guard successive flip passes on the GPU and read the final export count after writing triangles. Split budgets and convergence still use the measured counts.

The runtime [box evaluator](Native/RefineShapes.inl) skips general deformation and scaling for unit-scale boxes and rounded boxes with no displacement, shell or extra rounding. It retains rotation and the original distance functions. All other shapes use the reference evaluator. The [GPU comparison](Native/RefineShapeTests.cu) checks both paths across 13 primitive types, with rotation, fractional coordinates, scaling, twist, shells and rounding. See [adaptive kernel measurements](MEASUREMENTS.md#adaptive-box-evaluation).

## Editing architecture

One worker owns the native session at a time. The landscape tracks dirty sources in a 16-bit mask per tile. Promoted chunks use the original adaptive CUDA engine. Other chunks use the ordinary CPU mesher. Each selected chunk gets an independent mesh and asynchronous Chaos cook. Adaptive chunks supply exact-position welded points to a Chaos triangle mesh worker while lighting and water are prepared. The prefetched center tile also prepares ordinary collision shapes during loading. Later ordinary chunks, UV hit queries and empty results use the standard Unreal cook. For the two basins, the terrain worker caches grid intersections by chunk. The game thread combines those crossings and fills the basin only after the replacement group is ready. The game prioritizes nearby updates and keeps the previous surface and collision until every replacement is ready. It then swaps the batch in one game tick. Serial edit dispatch prevents an older cook from overwriting a newer edit. Collision includes terrain and construction and excludes trees. Tree interaction uses the stamped world cells.

Undo and reload compare ordered shape and voxel histories, old and new bounds, and changed paint. The runtime writes nine significant digits in the original v3 format to preserve floating-point values. Loading the same save twice leaves unchanged chunks alone. Held mining takes a new aim sample after each update completes.

## Repository contents

The repository includes the Unreal project, both plugin modules, prepared assets, native sources, fixtures, scripts and published measurements. [The changelog](CHANGELOG.md) summarizes the initial snapshot. Local builds, packages, saves, caches, raw traces and repeated workshop screenshots from kernel timing tests stay outside Git. Rebuild with the commands below. Keep the [pinned sibling checkout](#reference) available for reference verification, atlas regeneration and Vulkan comparisons.

## Build and measure

Use PowerShell with Visual Studio 2022 C++ tools, Windows SDK, CUDA 12.8 with VS integration, Vulkan SDK headers, CMake 3.24+ and Python 3. The native default targets SM 89. Set UE_ROOT to the folder containing Engine if the installation is outside the default below.

```powershell
$env:UE_ROOT = "$env:USERPROFILE/Epic Games/UE_5.9"
./Tools/Package.ps1
./Tools/Launch.ps1 -Benchmark
./Tools/Launch.ps1
```

Package runs the native Release suite, builds the editor, then builds, cooks, stages and archives the game under Saved/Packages. Use -Configuration Shipping on both scripts for Shipping. The DLL uses the static CUDA runtime. The benchmark uses the same game executable with -SdfBench pointing to a new output directory. Normal launch leaves measurement disabled. Use `./Tools/Launch.ps1 -MaxFPS 120` to reserve GPU time for CUDA edits on fast machines. The same option works with TestEdits.ps1. The frame limit is optional and has no effect on the benchmark.

The benchmark opens a 960×540 window with VSync off. It waits for nine tiles, moves from source (-8, 74, -306) to (8, 74, -306), waits for all three replacement tiles, skips 120 frames, and records 600 successive end-of-frame intervals. After sampling, a separate probe checks shared D3D12 memory and fence ordering on an independent copy queue, then requests a screenshot. A sharing_probe result of zero means that CUDA wrote the four-byte test pattern and D3D12 read it correctly. Empty mode skips the crossing and probe. Saved/Measurements contains raw milliseconds, a PNG and summary statistics including the zero-based worst frame. Process duration includes startup, capture and shutdown. These intervals include CPU scheduling and rendering backpressure. They cannot be compared directly to GPU-completed terrain operations.

## Comparing workshop edits with Vulkan

See the [matched workshop results](MEASUREMENTS.md#cross-engine-workshop-audit) and [replay instructions](Tools/Parity/README.md). The audit checks identical terrain and mesher inputs before comparing the original editor, the production CUDA DLL in isolation and the packaged game. The historical 64-block boundary timing covers a separate ordinary terrain workload.

## Reference

The files under Native/Reference except CMakeLists.txt come from ../minecraft_sdf at 42e47c5e3f129c525bd6b1292bd790d416a7a8da. No assets or saves are required. Run python Tools/VerifyReference.py with the original checkout present to check the import. The Unreal runtime does not link Vulkan. The native tests include the original renderer declarations and require Vulkan headers.

Run ./Tools/BuildNative.ps1 independently for CPU mesh determinism, coordinate conversion, the generated terrain oracle and the SDF regression suite. For new measurements, follow the [paired performance protocol](Tools/Parity/PERFORMANCE.md). Build the private reference and use `./Tools/Baseline.ps1 -Private` on an idle machine. Without `-Private`, the script uses the existing sibling Release binary, which may predate the checkout. It records the executable hash and runs the original CTest and alternating backend protocol. That protocol uses the default procedural world and camera defined in benchmarks/runtime_terrain_bench.cpp, three warmups for repeated operations and six stream steps. It has no screenshot output.


## Streaming implementation

During play a single tile job can refine two adaptive chunks concurrently. The [native scheduler](Native/Tile.cpp) applies edits to the inputs before dispatch and freezes tree lookups until both workers finish. Each has its own mesh engine, per-thread CUDA stream, scan buffers and clipping readback. Each partition keeps its own device output until transfer. Unreal submits same-tile edits together, converts their meshes in parallel and waits for all affected collision shapes before swapping the edit into view.

The second engine is allocated on demand for batches with at least two adaptive chunks. The device must support concurrent kernels and have at least 2 GiB free at first use. The runtime keeps ultra-fine grids below 0.20 blocks and optional Flexi polishing on one worker. An engine allocation failure during a parallel batch releases the second engine and retries serially for the rest of that session. Set `SDF_ADAPTIVE_WORKERS=1` before launch to restore the split edit queue and a single engine. In `transfer.csv`, `adaptive_workers` reports 0, 1 or 2 for each batch. In `edits.csv`, `adaptive_ms` measures elapsed adaptive time and `kernel_ms` sums per-chunk stage timings that can overlap. Run `./Tools/CompareAdaptiveWorkers.ps1` with a Shipping package for the [1440p comparison](MEASUREMENTS.md#parallel-adaptive-chunks).

### Incremental terrain remeshing

[Incremental remeshing](MEASUREMENTS.md#incremental-terrain-remeshing) is enabled in play. A new cut, addition or voxel edit can reuse solved coarse vertices where the added operation has no influence. Returning to an identical terrain state can reuse the complete CUDA export. Clipping, tree updates, collision and render submission still run. A session retains up to 36 recent versions within 192 MiB of device storage. Set `SDF_INCREMENTAL=0` before launch to force full rebuilds.

[Adaptive refinement](MEASUREMENTS.md#incremental-adaptive-refinement) can reuse first-round edge scores for unchanged pairs of coarse vertices. It projects only approved splits and skips redundant flip evaluations on subsequent passes. Set `SDF_INCREMENTAL_REFINE=0` to keep the coarse and export caches with the previous refinement schedule. The 192 MiB budget includes edge scores.

Run `./Tools/CompareAdaptiveWorkers.ps1 -Refinement` and repeat with `-Reverse` for a paired comparison with coarse reuse enabled in both modes. The three brush columns give mean elapsed, adaptive and summed kernel times for two cuts and an addition. The earlier `-Incremental` comparison isolates coarse and export reuse with the previous refinement schedule. Worker and pacing comparisons keep full remeshing. Run `./Tools/TestEdits.ps1 -Configuration Shipping -Replay -Height 1440 -CheckRemesh -CheckTransfer -CheckCook` for a correctness check. This recomputes each candidate vertex and checks position, normal and material bits. It also runs a full reference evaluation on the same mesh each round. The audit compares edge errors, selected split positions and feature flags, and subsequent flip gains. It writes counters and mismatches to `reuse.csv`. For the isolated boundary cut, run `./Tools/MeasureRefinement.ps1 -Workers 1` and repeat with `-Workers 2` after building the native tests. For counts during normal reuse, set `SDF_REMESH_TRACE` to a writable CSV path. Leave tracing and verification off for timing.

### Tile streaming

The packaged runtime starts the spawn tile during engine loading. It keeps the center first and prioritizes visible missing tiles by distance before filling the rest. One worker can build two neighboring tiles in sequence while the game thread picks up the first. The empty control and editor skip prefetch. A world adopts the launch job only for matching settings. Other worlds start with fresh native sessions. The worker calls the original CUDA SourceJobs generator for missing 16×16 sources including a one-chunk border. If the D3D12 adapter has no CUDA match, the worker looks for a usable CUDA compute device and uploads through host memory. Without CUDA, only ordinary CPU terrain is available. The DLL keeps a 22×22 source cache at the default radius. For large windows it keeps three nearby tile rings and recent generation work, trimming the dense cache between jobs when it exceeds 2,048 columns. Primitives, voxel overrides and paint survive eviction in the workshop state. Results outside current player interest are discarded. For procedural CUDA tiles the native worker prepares the halo's tree skeletons and runs the CPU terrain and tree meshers in parallel. Each mesh task reads a fixed set of trees without updating the LRU. CMake creates this lookup variant under Intermediate. The imported files and the serial oracle remain unchanged. After the workers join, ordinary benchmarks combine chunks in source order. Play borrows the native partition arrays until conversion completes. Workers retain the CPU shape for collision, water, light propagation and distance fields. CUDA generates and packs the render streams for play on a matching D3D12 adapter. USdfTileComponent registers one immutable chunk during play or one whole tile during the ordinary benchmark and its scene proxy binds the buffers to Unreal's local vertex factory. The 960 × 540 procedural benchmark uses the original CPU upload as a control. Its separate CUDA sharing probe does not carry tile geometry. Use the play replays below to test the actual transfer.

The first submission clock starts in the terrain subsystem. Early prefab material preparation occurs before this clock and is included in the [process launch comparison](Measurements/FirstFrame/index.html). Negative dispatch and ready times in the first tile trace indicate work before that clock started. The process timer includes launch, the full workload, screenshot and shutdown. In packaged games device_prepare_ms records CUDA device selection and context setup running concurrently with engine startup. A pending setup delays the worker. The trace in tiles.csv records each tile's dispatch time, queue delay, source generation, CPU meshing, assembly, worker conversion, component registration and commit time. Dispatch and commit use the subsystem clock. Other columns report durations. Frame polling and scheduling can add gaps. Crossing time includes eviction and replacement of three tiles. Neither is a GPU completion or visibility measurement. The maximum submission time measures game-thread component creation and mesh submission only. The original generated-mesh oracle remains separate.

Content/Terrain/M_Terrain.uasset is a lit diagnostic material with vertex colors as base color. Regenerate it after building the editor with the command below. It owns the whole material graph.

```powershell
& "$env:UE_ROOT/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" "$PWD/SdfCraft.uproject" -run=pythonscript "-script=$PWD/Tools/Material.py" -EnablePlugins=PythonScriptPlugin -unattended -nullrhi -nosplash
```



## Generation profiling

See [the timing breakdown](MEASUREMENTS.md#generation-profile-and-direct-buffer-submission). Each Shipping benchmark writes frames.json, tiles.csv, summary.json and Hillside.png. To compare two runs, pass their directories to the script below.

```powershell
./Tools/CompareStreaming.ps1 Measurements/Generation/Before2 Measurements/Generation/After2
```

Run Intermediate/Native-12.8/Release/TreeProfile.exe after BuildNative to time bark and canopy independently. To profile the original full Vulkan path, open an x64 VS 2022 developer shell with CUDA 12.8 and VULKAN_SDK available. With a current sibling Release build, run python Tools/ProfileVulkan.py. It adds timers to a private copy of the benchmark under Intermediate, links the existing Release objects and writes Saved/vulkan-profile.log. The PROFILE columns are listed in [the archived CSV](Measurements/Generation/vulkan.csv).


## Release checks and play traces

From the project root, run the following in PowerShell with UE 5.9, CUDA 12.8 and the VS 2022 C++ tools installed.

```powershell
./Tools/Package.ps1 -Configuration Shipping
./Tools/ReleaseChecks.ps1
```

The full run includes the empty control, two ordinary streaming runs, walking and edit tests, both water basins, two passes of three lighting modes, two forest arrivals, two play replays, the camera set, two workshop save journeys and the streaming and rendering checks. Use `-Quick` for a shorter smoke test. Each run writes a binary hash manifest, logs and a run index under `Saved/Release`. The index names the original result folders relative to `Saved`. Avoid running other benchmarks and builds during measurement.

For a fresh build use `./Tools/CleanPackage.ps1`. Git enumerates tracked and unignored working files including uncommitted edits. The script copies the build inputs to a new `Intermediate/RC*` folder and writes `inputs.sha256`. Use the tools inside that folder to test its package. This isolates project outputs while sharing installed SDKs and the engine's cache.

For a single replay or a local Unreal Insights trace use the following commands after packaging the corresponding build.

```powershell
./Tools/TestEdits.ps1 -Configuration Shipping -Replay -Height 1440
./Tools/TestEdits.ps1 -Configuration Development -Replay -Height 1080 -Insights
```

Replays grow from one to nine tiles, run the workshop sequence, fly across the origin, teleport and return. Each records per-tick timing and sampled memory in `play.csv`, phase statistics in `summary.csv` and edit publication and fence times in `presentation.csv`. The collision column measures dispatch through publication of the complete edit. A swapchain fence starts on the following tick. Polling adds frame granularity and the fence cannot measure physical display latency. The GPU frame counter may lag or return zero during initialization. `edits.csv` includes worker conversion, publication cost and collision mesh counts. For adaptive chunks the longest cook measures scheduling through worker completion. Standard Unreal cook times include callback delay. The worker maximum measures task execution alone. Per-frame cook submission, swap and water refresh times are in milliseconds. Water refresh is included in swap time. The cook window can overlap other mesh jobs, so its time cannot be added to the other columns.


### Workshop save and return

Run `./Tools/TestJourney.ps1` against a current Shipping package. It creates two fresh slots, each with a separate process to save and another to reload. Use `-Configuration Development -Runs 1` for a shorter diagnostic with engine logs. The full release checks include the two-run version. Existing save slots and the Vulkan project stay untouched.

The [journey](Plugins/SdfTerrain/Source/SdfTerrain/WorkshopJourney.inl) uses the regular character movement, tool commands, lighting, streaming, save and load paths. It drives commands directly, so it does not test physical input bindings. Each test starts from the deterministic hillside with PrefabsV1 placement. The [validator](Tools/Parity/journey.py) checks the mined tree's saved owner and seed, the v4 slot and the world samples. The flight unloads the edited area before the final return.

Open `Saved/Journey/<timestamp>/index.html` to flip between the saved and returned views. Each run has a `Create` and a `Reload` folder. Check `result.txt` for actions and positions in metres with Z up, `comparison.csv` for probe differences and `views.csv` for image changes. The script checks that reload leaves the save hash unchanged. Capturing images and checking state add work, so use the separate timed replays for performance.

[Recorded journey](Measurements/Journey/index.html) · [Results and thresholds](MEASUREMENTS.md#workshop-save-and-return)

### Streaming and rendering checks

[Compare the images](Measurements/StreamingChecks/index.html) · [Read the results](MEASUREMENTS.md#streaming-and-rendering-checks)

```powershell
./Tools/TestStreaming.ps1 -Configuration Shipping -Suite Release
./Tools/TestStreaming.ps1 -Configuration Development -Suite All -WithSource
```

Run on a DXR-capable machine with CUDA. Use the same engine, plugin and native DLL for the editor and packaged game. Build the Development editor target before running the buffer checks. See `Saved/StreamingChecks/<timestamp>/index.html` for the available comparisons. The stress-only run produces `summary.json` and per-case logs. Captures, transfer validation, forced render flushes and resizing make these unsuitable for performance comparisons.

| Suite | Checks |
| --- | --- |
| `Stress` | Direct upload with transfer and cook validation, forced host upload, then a new direct session. Each run repeats the X = −64 cut, undo, redo, save and reload, moves away during another undo and returns during a pending build. |
| `Motion` | Saved views, hardware Lumen, queries disabled, software Lumen and raster. Each lighting mode separates stationary edits from camera motion. |
| `Release` | Stress and Motion. Included in the full [release checks](Tools/ReleaseChecks.ps1). |
| `Diagnostics` | Development Lumen Scene and Reflection View for both tracing modes, plus tree shadows disabled and all dynamic shadows disabled. |
| `Buffers` | Editor game with SceneDepth and Velocity visualization. |
| `All` | Development package and editor passes together. |

The [fixture](Tools/Parity/fixtures/workshop-v4.sdf) is a byte copy of the first recorded Phase 1 save. `-WithSource` runs the [Vulkan capture script](Tools/CaptureWorkshopSource.ps1) with a temporary copy and expects the sibling `minecraft_sdf/build/Release/minecraft_sdf.exe`. Use it with Motion, Release or All. Existing player slots remain untouched. The matched cameras verify a 70° vertical field of view at 1280 × 720. The normal gameplay field of view is independent.

Use `./Tools/CompareOcclusion.ps1 -Visual` for the separate 40-frame flight replay with two runs each at one buffered frame, two buffered frames and queries off. Rebuild image metrics for a streaming capture with `./Tools/CompareStreamingViews.ps1 -Directory <folder>`. The [validator](Tools/Parity/streaming.py) takes that folder followed by the case names.


## Startup and ray tracing diagnostics

Run `./Tools/CompareStartup.ps1` with the Shipping build. The script alternates the previous and optimized startup order in an A-B-B-A sequence for each of the ordinary stream, radius-eight forest and 1440p workshop fixtures. It compares tile counts and screenshots, checks the actual prefetch flag and records the result folders in `Saved/Startup/<timestamp>/times.csv`. Use `-Control Prefetch` or `-Control Fonts` to vary a single change. The individual tools also accept `-NoPrefetch` and `-NoEarlyFonts`. Their executable equivalents are `-SdfNoPrefetch` and `-SdfNoEarlyFonts`.

The default favors a smoother first gameplay frame. In the [paired tests](MEASUREMENTS.md#font-flush-tradeoff), `-SdfNoEarlyFonts` shortened estimated launch-to-workshop time by about 140 ms at the cost of a larger hitch. The launch-to-ready estimate uses the launcher start time, creation timestamp of the first tile report and remaining in-game interval.

Read `startup.json` alongside the run. Dispatch, worker completion and game-thread pickup are relative to the first terrain tick. Device wait, catalog, total worker and conversion are durations. Device wait includes session creation. Play keeps the previous collision until all replacement meshes are ready. An independent tile may publish while the next tile is still meshing.

For a Development hardware Lumen replay, pass its output directory to `./Tools/TraceGeometry.ps1 -Directory <directory>`. It uses the installed Unreal Insights executable and Python 3. The script exports the RHI and GPU timing events, validates matching pass counts, then pairs the scopes by queue order. It separates geometry scopes containing D3D12 bottom-level acceleration structure builds from idle geometry scopes. `geometry.csv` gives aggregate times and `batches.csv` the individual passes. `startup-scopes.csv` contains the first engine tick and early font and rendering flushes.


## CUDA terrain transfer

On a single matching NVIDIA D3D12 adapter, gameplay sends terrain through three reusable shared buffers. Two optional spill buffers can grow to 8 MiB each when the graphics queue still owns all three. This covers paired undo and redo edits as well as distant partial tiles. CUDA builds ordinary terrain from 16 × 16 source chunks with the generated production mesher. A 16 × 16 ring of source chunks caches the active area and its border. The worker compares source data before each upload, including edits and changes restored by undo. Source slots use world coordinates so negative coordinates and teleports cannot reuse a different chunk.

Each batch writes tile-local positions, tangent basis, UVs, colors and triangle indices into a D3D12 buffer mapped by CUDA. CUDA signals the odd fence value. The Unreal graphics queue waits on it, copies the streams on the GPU into immutable Unreal buffers, then signals the following even value. Rasterization and hardware ray tracing use the same position and index buffers. The worker falls back to the host if all slots are busy or interop fails. Launch with `-SdfHostMesh` to force the original upload.

The renderer still requires one on-device copy because UE 5.9's public D3D12 interface cannot directly wrap an arbitrary external buffer as an FRHIBuffer. Ordinary generation checks a four-byte mismatch mask on the worker. CPU geometry is still built for gameplay queries, collision, water and lighting. CUDA clips adaptive triangles and fits natural ground to the shared edge in two passes using a prefix sum to preserve triangle order. Each partition retains its clipped buffers through packing. A one-way readback supplies the CPU consumers and fallback. The renderer can still upload host geometry if GPU clipping runs out of space or the CPU appends procedural trees. Intact trees remain instanced by prefab. Their buffers are separate from terrain transfer.

```powershell
./Tools/TestEdits.ps1 -Configuration Shipping -Replay -Height 1080 -CheckTransfer
./Tools/CompareTransfer.ps1 -Height 1440
./Tools/CompareTransfer.ps1 -Height 1440 -EditPacing
./Tools/CompareTransferViews.ps1 -Directory <comparison-folder>
```

The first command runs the runtime CPU clipper on the same exported triangles, rejects any host mesh upload, enables validation-only readback and checks positions, normal tolerances, UVs, packed material bytes and local indices against the host mesh. The default comparison alternates two host and two direct runs without validation copies. With `-EditPacing`, all four runs use direct transfer. The two middle runs enable pacing. The first and last disable it.

During adaptive edits the CUDA worker waits between the first two flip passes on meshes with at least 45,000 edges. This gives graphics a chance to run sooner. See [single-worker frame timing](MEASUREMENTS.md#adaptive-edit-frame-pacing).

[Parallel frame pacing](MEASUREMENTS.md#frame-pacing-with-parallel-workers) also breaks up long sequences of refinement work. When two workers are assigned to a batch, each waits on its own CUDA stream and can request up to a 1 ms pause between continuing rounds that do not need a counter readback. This gives rendering more time at the cost of some edit latency. Set `SDF_PAIR_PACING=0` before launch to disable these extra waits while retaining the flip-pass wait. Set `SDF_EDIT_PACING=0` to disable both. Use `./Tools/CompareAdaptiveWorkers.ps1 -PairPacing` and repeat with `-Reverse` to compare stream waits and fixed pauses with the original parallel build.

[GPU feedback](MEASUREMENTS.md#gpu-frame-time-feedback) uses Unreal's last two GPU frame times. With feedback enabled the worker requests no timer delay at or below 5.5 ms and the full 1 ms at or above 7 ms. Between those thresholds it interpolates using the slower frame. Missing or stale timing uses the full pause. Set `SDF_GPU_PACING=0` to keep the fixed 1 ms schedule and `SDF_GPU_PACING=1` to enable feedback. The other pacing switches take precedence.

### Unreal Insights edit profiling

Open the [interactive workshop report](Measurements/Insights/index.html) in a browser. Select a Development trace and a frame to see the waits that coincided with it. The lower panel shows the time from dispatch through collision to the observed swapchain fence. See the [findings and limitations](MEASUREMENTS.md#unreal-insights-edit-profiling).

Build the Development package with `./Tools/Package.ps1 -Configuration Development` when updating the instrumentation. For a single capture, use `./Tools/TestEdits.ps1 -Configuration Development -Height 1440 -Replay -Insights`, then pass its output directory to `./Tools/TraceEdits.ps1 -Directory <directory>`. The latter uses Unreal Insights in headless mode. It exports the full workshop markers followed by a detailed window covering the terrain edits.

For alternating traced and untraced pairs run `./Tools/ProfileEdits.ps1 -Comparison Occlusion -Rounds 2`. The script writes `captures.csv` and a self-contained `results/index.html` under `Saved/Insights`. Each capture remains under `Saved/EditTests`. The occlusion comparison sets one or two query frames for that Development process only. Neither mode changes project settings.

### Occlusion query buffering

The terrain scene proxy skips occlusion queries for whole terrain partitions. The camera frustum and depth buffer still apply. Instanced trees and other objects keep their usual occlusion behavior. Fast movement past the workshop used to expose sky through the ground. See the [before and after captures](Measurements/Occlusion/Visibility/index.html). Use `-SdfTileQueries` to restore the previous policy for comparison.

The game uses Unreal's default query depth unless you pass `-SdfOcclusionFrames=1` or `-SdfOcclusionFrames=2`. Two frames also enable `r.Occlusion.ResetHoldsBufferedFrames` so the renderer ignores pre-cut results for the extra frame after a visibility reset. Both flags apply to the current process. See the [workshop results](MEASUREMENTS.md#occlusion-query-buffering-and-visibility-synchronization).

```powershell
./Tools/CompareOcclusion.ps1 -Rounds 6
./Tools/CompareOcclusion.ps1 -Visual
./Tools/CompareOcclusion.ps1 -CompareTiles -Rounds 4
```

Run the commands separately with the Shipping package installed and other builds idle. The first alternates the order of paired 1440p replays. Each output folder under `Saved/Occlusion` includes a capture list and binary hashes. In `results`, see `summary.csv` for pooled frame times and `two_minus_one.csv` for differences within each pair. Negative time differences favor two frames. The third command compares the old terrain policy with the new default at one frame. Its `protected_minus_queried.csv` uses negative values for time saved by the fix. Add `-TileQueries` to the first or second command or to `ProfileEdits.ps1` to reproduce the original query depth trial.

The visual replay records 40 views at 720p per run, twice per mode, including a control with queries off. Open its `results/index.html` to switch modes at the same camera position. Keep the referenced `Saved/EditTests` folders for the viewer. Screenshots force GPU readbacks and use different post-processing, so their timings are excluded. Use `./Tools/CompareVisibility.ps1 -Directory <comparison-folder>` to rebuild the viewer and pixel statistics.

### Terrain readback

Adaptive workers use blocking progress and geometry reads. The [asynchronous trial](MEASUREMENTS.md#asynchronous-refinement-progress-and-readback) showed no reliable improvement in end-to-end edit latency and has been retired. Collision cooking still runs asynchronously. See [technical debt](TECHNICAL_DEBT.md) for the CPU dependencies and possible alternatives.

### CUDA submission and graphics queue synchronization

Small adaptive meshes use CUDA Graphs after the seed round. Each worker can queue up to two small rounds between progress checks during play. Large meshes keep the break between flip passes. CUDA protects the next write to a clipped partition with a stream event. The Unreal graphics queue still owns the shared D3D12 buffer until its copy completes.

In the [1440p Shipping comparison](MEASUREMENTS.md#cuda-submission-and-graphics-queue-synchronization), fresh edits reached the presentation fence about 5 ms sooner on average. Frame p99 increased by 0.24 ms. Set `$env:SDF_QUEUE_SUBMISSION='0'` before launch for the previous transfer and timing path without graphs. Clear that variable to restore the new default.

Run `./Tools/CompareScheduling.ps1 -Submission -Rounds 6` for the comparison. Add `-GraphRounds 1` for a checkpoint after every small round or `-GraphRounds 0` for the event changes alone. The corresponding runtime variable is `SDF_ROUND_GRAPH` with values `2`, `1` or `0`. Earlier comparison modes disable queued submission in both runs.

### Adaptive flip scoring

The packaged game keeps scalar edge flip scoring by default. To test the alternative in PowerShell, set `$env:SDF_WARP_FLIPS='1'` before launching. Clear the setting or set it to `'0'` to return to scalar scoring. In the [1440p workshop](MEASUREMENTS.md#adaptive-edge-flip-evaluation), the alternative reduced slow frames but delayed collision on fresh edits.

The first pass checks all live edges. For incremental refinement the alternative assigns a CUDA warp to each compact follow-up candidate. The [warp evaluator](Native/FlipSamples.cuh) shares 22 field queries across lanes. When Unreal is pacing a paired edit and recent GPU samples show headroom, workers also skip every other mid-round wait on large meshes. Run `./Tools/CompareScheduling.ps1 -Flips -Rounds 6` to compare the two modes. Earlier comparisons explicitly disable this option.

### GPU-driven adaptive refinement

By default, the [refinement launcher](Native/RuntimeRefine.inl) keeps split budgets, live mesh counts and convergence on the GPU. The CPU submits the rounds and checks progress at pacing boundaries and before export. Scenes without incremental score storage and configurations with more than two flip passes use the host control path.

Run `./Tools/CompareScheduling.ps1 -GpuRounds` to compare both paths with the same scene uploads, edit pipeline, frame limit and source waits. Earlier comparison modes keep GPU rounds off. Use `SDF_GPU_ROUNDS=1` for GPU decisions and `SDF_GPU_ROUNDS=0` for the host control. See the [paired measurements](MEASUREMENTS.md#gpu-driven-adaptive-refinement).

### Adaptive CUDA transfers

Each adaptive worker can [upload the terrain and edits together](Native/SceneUpload.h) on its own stream. Each uses up to 64 KiB of pinned host memory and 64 KiB of device memory for this, reused between chunks. Larger scenes or unavailable staging memory fall back to separate uploads. [Clipping](Native/Clip.cu) allows extra room for skirts and retries at the exact scanned size when needed. Completing the clip readback also finishes the [history copy](Native/Remesh.cpp) before other workers can use it.

Set `SDF_BATCH_SUBMISSION=0` before launching to restore separate uploads, a dedicated history wait and the previous clip allowance. Run `./Tools/CompareScheduling.ps1 -Contention` for the [1440p comparison](MEASUREMENTS.md#adaptive-cuda-transfers). Both sides keep the edit pipeline, frame scheduling and source waits enabled. The older scheduling and pipeline comparisons disable these three transfer changes on both sides.

### CUDA and Unreal scheduling

The [game engine](Source/SdfCraft/SdfGameEngine.cpp) samples a per-session flag at each frame boundary. While a fresh edit is running the native adaptive mesher, the packaged game requests at most 128 FPS. This leaves GPU time for CUDA. The request ends when adaptive meshing finishes, including between separate tiles of one edit. The engine keeps any lower rate already in effect. It never writes the user's frame limit. Startup, streaming, cached history and normal flight retain the existing frame policy.

Set `SDF_EDIT_FPS=0` to disable this request or use an integer from 120 to 240 to test another rate. `SDF_EDIT_PACING` and the GPU feedback switches still control worker pauses independently. While the temporary limit is active, two recent GPU frames below 8.33 ms let the paired workers skip the extra waits between refinement rounds. Large flip passes retain their synchronization point. A heavy frame, stale timing, or fixed pacing restores the worker waits. The frame request requires the project game engine in standalone play. In-editor play uses the editor's engine.

The DLL also waits on a [blocking CUDA event](Native/SourceCompletion.cuh) after the source batch's final copy. Only the worker submitting that batch waits. Set `SDF_SOURCE_WAIT=0` to restore millisecond polling for comparison. Neither switch changes geometry, refinement thresholds or lighting.

Run `./Tools/CompareScheduling.ps1` after packaging Shipping for four alternating pairs of 1440p replays. The script compares the prior behavior with both changes enabled and checks the archived command order, tile masks, source counts, transfers and frame limit scope. Use `-Rounds 1 -MaxFPS 120` to check that a lower limit wins. The appended `edit_limit_fps` column of play.csv records the temporary request, with zero when no override applied. transfer.csv includes `generated_chunks` and `source_ms` per tile. See [the scheduling measurements](MEASUREMENTS.md#cuda-and-unreal-scheduling).

Run `./Tools/CompareAdaptiveWorkers.ps1 -GpuPacing` and again with `-Reverse` for the fixed and adaptive schedules on the same Shipping build. Add `-Height 1080` for the lower-resolution runs. In `play.csv`, `pacing_target_us` is the newly published target and `pacing_rounds` and `pacing_requested_us` count decisions and requested microseconds across both workers since the last sample. Actual Windows timer wake-up times can differ from these requests.

The native CTest suite also reads back the final D3D12 resource on an independent queue. It checks slot rotation, reuse, discarding a batch, mixed terrain and a partial tile.

For packaged tests, `transfer.csv` records one row per accepted terrain batch. The mask selects transferred partitions and the generated mask selects the subset meshed from source columns on CUDA. Bytes include the final five GPU streams. Source and host mesh bytes separate voxel updates from host geometry input. Validation bytes count only optional mesh comparisons. The transfer interval measures worker time up to CUDA submission and is included in conversion time. The graphics queue may still be consuming a batch at that point.

### Pipelined terrain editing

One worker owns the native session for an edit and the dirty tiles it produces. For one or two tiles it starts the builds directly, eliminating a game tick between the command and each build. For two tiles, the first gets an owned copy of the host geometry so Unreal can weld vertices, launch Chaos cooks and prepare lighting and water while CUDA builds the second. The snapshot is capped at 32 MiB. Larger inputs convert in sequence. The upload allocator skips the first tile's GPU slot until both tiles reach the game thread.

Only the game thread submits the GPU copies and registers components. It keeps the prior terrain active until every replacement cook for the edit succeeds. The single-worker mode, edits spanning more than two tiles and older DLLs without the transfer exclusion entry point use the original dispatch path. Set `SDF_EDIT_PIPELINE=0` before launch to use that path for all edits.

Run `./Tools/CompareScheduling.ps1 -Pipeline` to compare both paths with identical CUDA pacing and source waits. Plain `./Tools/CompareScheduling.ps1` keeps the earlier scheduling comparison on the original dispatch path. In edits.csv, `chained_tiles` counts tiles built on the command worker. `snapshot_ms` is the first tile's copy time and `overlap_ms` measures its CPU conversion interval intersecting the second native build. Conversion and meshing totals can overlap. See the [pipeline measurements](MEASUREMENTS.md#pipelined-terrain-editing-and-collision-publication).

## Collision and water verification

```powershell
./Tools/TestEdits.ps1 -Configuration Shipping -Height 1440 -Replay -CheckCook -CheckTransfer
./Tools/CompareCollision.ps1 -Height 1440
./Tools/CaptureViews.ps1 -Configuration Shipping -WaterProbe
```

The checked replay builds both collision shapes from the same input, compares the BVH triangle positions in winding order and checks each original face number. It publishes the standard shape for this verification run. It also compares the cached basin cells, shoreline intersections, source height and open state with a full rescan before filling. Use ordinary replays for timing. The comparison runs standard, optimized, optimized and standard in that order. Use `-StandardCook` or `-StandardWater` with TestEdits to disable either change independently.

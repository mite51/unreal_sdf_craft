# Workshop performance protocol

Use PowerShell 7 and Python 3.12 from the Unreal project root. Use the matching CUDA 12.8 native build, Visual Studio 2022 and the Vulkan SDK. The sibling checkout is the source of the Vulkan code. No changes to it are required. Start with current packaged Shipping and Development builds. Run these commands separately on an otherwise idle machine.

```powershell
./Tools/BuildNative.ps1
./Tools/Parity/Build.ps1
./Tools/Baseline.ps1 -Private -Repetitions 40
./Tools/MeasureWorkshop.ps1 -Suite Audit -Rounds 1
./Tools/MeasureWorkshop.ps1 -Suite Window
./Tools/MeasureWorkshop.ps1 -Suite Arrival -Rounds 4
./Tools/MeasureWorkshop.ps1 -Suite Schedule -Rounds 4
./Tools/MeasureWorkshop.ps1 -Suite Profile -Rounds 2
./Tools/MeasureWorkshop.ps1 -Suite Play -Loops 2 -Heights 1440,1080
./Tools/TraceWorkshop.ps1
./Tools/TraceWorkshop.ps1 -Raster
./Tools/MeasureWorkshop.ps1 -Suite Memory -Rounds 1 -Loops 9
```

Each measurement command prints a new directory. Baseline uses `Saved/Baseline`. Other runs use `Saved/Performance`. The baseline copies the private Release runner and runtime DLL to a temporary working directory so the original benchmark script resolves its hardcoded relative path there. Both the paired window and baseline runner must have the same SHA-256. The reference build shares the checked out terrain sources, generated shader headers and library objects. To repeat an older comparison, use the exact revision in environment.json and rebuild the private targets.

## What is matched

- The fixed source terrain function supplies the same world. The 960 × 540 control uses the three original origins, camera, 1.2 rad vertical field of view, 128 × 128 area with a 16-block halo, 40 measurements after three warmups for rebuilds, edits and steady frames, and six forward moves without warmups. Validation is off. Each sample includes GPU completion. UE uses a render command followed by a flush on the following tick. The synchronous window explicitly disables incremental reuse with `SDF_INCREMENTAL=0`, including for boundary edits in that process. The game runs keep incremental reuse. The window uses procedural trees and omits the cove. It recreates components for changed partitions. The default UE worker partition size, Vulkan GPU64 rebuild granularity, materials, lighting, submission and presentation differ. No visual comparison is inferred from these control frames.
- `WorkshopRoute.h` generates poses in source coordinates, directions, times and actions for both play runners. One loop has 2,814 logical steps, 32 actions, a one-tile start and nine requested 64-block tiles after growth. Phases end with a drain, and edits hold their pose until the updated scene is ready. Flight speed in wall time therefore varies. The route fixes input by logical step. Human input cadence can differ. The camera uses 70° vertically at 16:9, native resolution and no frame generation. Saved cameras in route.csv are commanded positions. Frame counts include asynchronous wait ticks. Captures follow timing.
- The reference harness uses Vulkan, the source renderer, the game's remesh and streaming functions and prefab instances. The target selection is changed from a disk to the UE square. The harness omits the UI and includes frustum tests. Both sides regenerate the prefab library for play. Vulkan loads the archived initial fixture. UE generates the same 53 ordered shapes and cove. The separate audit compares the serialized world after growth and every edit, including tree keys and removed cells. It excludes the Unreal lighting trailer, sorts voxel records and allows the source serializer’s six significant digits for shape floats. Timing runs never serialize these edit snapshots.
- The nearest raster comparison disables anti-aliasing and Lumen. Deferred lighting, shadows, culling, textures, water, sun response, collision cooking and component management remain different. Enhanced uses FXAA and hardware Lumen. The source renderer also lacks UE's collision and acceleration structure publication path. A screenshot at the final pose checks framing at that instant. Pixel equivalence throughout the run is unverified.
- Radius eight is an independent VSync request at 1280 × 720. The private Vulkan executable adds timestamps to the source forest-arrival path. Using the stock profiling flag would disable VSync. The 49 visible forest sources are counted separately from 21 terrain tiles. Full coverage may precede the last tile. VSync configuration in hidden windows does not guarantee physical scanout or fixed refresh cadence. Launch-to-terrain uses Vulkan main entry plus the first visible terrain submission, or UE process creation to startup file creation minus pickup and plus the first component commit. UE file timing is approximate. The two catalog implementations load baked assets and generate recipes respectively. Catalog and device work overlap other startup preparation.
- Each pair starts fresh processes. The first row in each sequence is separated from warm repeats. The profile control starts with a fresh UE user directory and then reuses it. No test clears shared shader, OS or graphics driver caches. The packaged shaders are cooked. Cold shader compilation and true driver-cold startup remain unverified.

## Reading the data

Times are milliseconds. The source uses sorted sample index `floor((n-1) * p)`. Each summary array contains count, median, p95, p99 and maximum, in that order. The dashboard keeps the two processes separate. The CPU figure covers the process lifetime including setup and teardown. Process memory samples are asynchronous and can miss a short peak. UE also samples working set within the frame loop. The long Development run samples UObject slots, working set and last natural GC timestamp at segment ends without requesting GC.

The UE edit timer starts at dispatch. The edit can publish when all replacement cooks are ready. Its render fence is enqueued on the next tick and checked on subsequent ticks. Vulkan starts immediately before applying the command, measures through submit and waits for device idle on the completing edit frame. That extra synchronization belongs to this harness. Neither endpoint is a physical display timestamp. GPU timestamps lag the CPU frames. Vulkan measures its scene span, UE the RHI frame. CUDA kernel times may overlap across workers and can be zero on a cache hit.

A queue sample counts UE commands, rebuilds, edit and streaming futures. The Vulkan column indicates whether the source worker is busy. Neither measures hardware queue occupancy. The Vulkan source and count counters are cumulative. UE logs each transfer, including CUDA-to-D3D12 bytes, source traffic and any host geometry. CPU collision and tree work remain outside the direct geometry counters. Check status, validation and fallback columns before interpreting totals.

## Rebuilding the report

Supply the original run directories. The pre-change arrival directory is retained for the scheduling comparison. The Schedule suite isolates the change again in a single executable using `-SdfSingleTile` as the control. The profile script reads two independent Development traces and their Timing Insights exports. Keep Development timings separate from Shipping.

```powershell
python Tools/Parity/performance.py --baseline $baseline --audit $audit --window $window --before $previousArrival --arrival $arrival --schedule $schedule --play $play --profile $profile --out Measurements/Performance
python Tools/Parity/workshop_profiles.py Measurements/Performance $enhancedTrace $rasterTrace
python Tools/Parity/workshop_memory.py $soak Measurements/Performance
```

The report is standalone and needs no server. `raw.zip` contains the inputs and captures, `profiles.zip` contains the exported Development timing windows, and `memory.zip` contains the long return test. Machine-specific .utrace files stay in the trace directories. The archive excludes working copies of binaries, engine caches and private user settings.

## Rendering and forest comparison

Use the packaged Shipping game with the current material assets. To regenerate only the specialized graphs, append `-SdfVariantsOnly` to the Landscape.py editor command in the [setup guide](../../README.md). Repackage before timing. The normal generator also rebuilds the shared material.

```powershell
./Tools/MeasureWorkshop.ps1 -Suite Coverage -Rounds 4
./Tools/MeasureWorkshop.ps1 -Suite Steady -Rounds 2 -Loops 1 -Heights 1440,1080
./Tools/MeasureWorkshop.ps1 -Suite Audit -Rounds 1
python Tools/Parity/steady.py $coverage $steady $audit Measurements/Steady
```

Set the three path variables to the corresponding new directories printed by the commands. To include the release and save checks, run `./Tools/TestStreaming.ps1 -Configuration Shipping -Suite Release` and `./Tools/TestJourney.ps1 -Configuration Shipping -Runs 1`, then append `--checks $streaming $journey` to the report command with the two output directories. Use the same Shipping executable, DLL and route inputs throughout. Run without Python's optimization flag so validation assertions execute. To regenerate the separate Development profiles, use the two TraceWorkshop commands above and pass `Measurements/Steady` as the output directory to workshop_profiles.py. For the same-build Development control, run `./Tools/TraceWorkshop.ps1 -Raster -Previous` followed by `./Tools/TraceWorkshop.ps1 -Previous`. Pass `Measurements/Steady/Previous` and those two directories to workshop_profiles.py. Compare their binaries.txt files before attributing a change to rendering settings.

| Configuration | Terrain | Prefabs | Non-Lumen terrain draws | Streaming |
|---|---|---|---|---|
| Previous, RasterOld, EnhancedOld | Shared masked | Shared masked | Dynamic | Nearest first |
| Distance | Opaque | Specialized masked | Static | Nearest first |
| Unreal, Raster, Enhanced | Opaque | Specialized masked | Static | Center, in view, then remaining |

The controls are `-SdfSharedMaterial`, `-SdfDynamicTerrain` and `-SdfDistanceOrder`. Lumen terrain already had static draws. The arrival test isolates view priority with Distance. The play comparison measures all changes together. Neither test isolates the contribution of each shader. Both reverse the process order every round. Frame and GPU medians for the still camera use steps 180–359 of the back segment at noon. The validator requires nine tiles, an empty queue and positive GPU samples for the entire interval. Full-route statistics include initialization and edit holds. The archive preserves first-use stalls and records status -6 when the transfer pool is busy and a tile uses host upload.

In the arrival test the UE ready time records game-thread publication of the last collision-ready tile. Visible milestones wait for the corresponding swapchain fence, so the last visible mark may precede or follow ready. Vulkan uses submission markers. Measure launch separately because center prefetch can overlap initialization. These are hidden-window measurements with existing driver caches.

## First-frame preparation

The default packaged game requests movable terrain and tree pipelines after engine initialization, using the local vertex factory and the platform’s separate instanced factory when needed. The first prefetched prefab tile prepares all collision shapes from exactly welded positions. The normal component path remains available for unsupported settings. No render flush or wait is added for these requests. Use `-SdfNoEarlyPSO` to leave pipeline requests to normal component creation, `-SdfNoLaunchCook` to restore the previous handling of ordinary center chunks, and both switches for the control. `-SdfStandardCook` continues to force engine collision cooking.

```powershell
./Tools/MeasureWorkshop.ps1 -Suite Launch -Rounds 4 -FreshProfiles
./Tools/MeasureWorkshop.ps1 -Suite Launch -Rounds 2
./Tools/TraceWorkshop.ps1 -Launch Early
./Tools/TraceWorkshop.ps1 -Launch Late
./Tools/TraceWorkshop.ps1 -Launch Cook
python Tools/Parity/launch.py $launch Measurements/FirstFrame --repeat $repeat --traces $early $late $cook
```

Use the directories printed by the commands for the five path variables. Append `--checks $streaming $journey` with the Shipping release and save check directories to verify their executable hashes and include their summaries. The Shipping suite starts one process at a time. Late uses both control flags. Cook prepares collision on the launch worker with normal pipeline timing. Early uses both changes. Rounds reverse both scene and mode order. Each fresh profile has its own empty user directory and must produce a pipeline cache. Cooked shaders, the OS file cache and driver caches stay in place. Omitting `-FreshProfiles` uses the usual game profile. The optional `--pilot` argument accepts the archived first experiment, which used medium-priority pipeline requests and the old cook path.

The workshop benchmark uses `-SdfRoute -SdfLaunchOnly`, one tile and the first 90 poses at 2560 × 1440 with VSync off. The route observes readiness at the next tick, queues a swapchain fence and checks it on subsequent ticks. The forest benchmark retains the 1280 × 720 VSync arrival protocol and records publication directly. Each setup estimate uses the first startup file’s UTC creation timestamp relative to the child process start, less the elapsed time at first pickup. This includes the small cost of staging the tile before the write. Launch-to-fence values add the observed fence time for that same process before taking a median. Screen scanout is outside the measurement.

The separate Development traces include material preparation, the first 90 workshop frames and pipeline creation across threads. Compare task intervals with the first Sdf_FrameSample and Sdf_Publish. Events on separate threads overlap. The pipeline counters track only the explicitly requested material jobs. They exclude sky, clouds, global shaders and driver activity. Inspect startup.json, pipeline.json and launch.json or arrival.json for each process.

# Matched workshop replay

Use a fresh PowerShell 7 session at the Unreal project root with no SDF overrides. The scripts target this machine's Visual Studio 2022 Professional, CUDA 12.8, SM 89, Vulkan SDK, Nsight Systems 2026.5.2 and Python 3.10 or newer. Set CUDA_PATH and VULKAN_SDK to the matching SDK roots. Build the native Release targets and a current [Shipping package](../../README.md#build-and-measure) first. Keep the original minecraft_sdf checkout alongside the Unreal project at revision 42e47c5e3f129c525bd6b1292bd790d416a7a8da. VerifyReference checks the imported files against the commit. Check for local source edits in the sibling checkout separately.

Choose an unused output directory under Saved. Run one step at a time on an idle GPU. Stop if a step fails.

```powershell
$base = 'Saved/WorkshopAudit'
python Tools/VerifyReference.py
./Tools/Parity/Build.ps1
./Tools/Parity/Capture.ps1 -Directory "$base/auditUE"
./Tools/Parity/Verify.ps1 -Directory $base
./Tools/Parity/Run.ps1 -Directory $base -Runs 4
./Tools/Parity/Run.ps1 -Directory $base -FrameControl -Runs 2
./Tools/Parity/Profile.ps1 -Directory $base
./Tools/Parity/Poll.ps1 -Directory $base
python Tools/Parity/analyze.py $base "$base/results"
```

## What each pass measures

* Build creates a separate Release reference build, a hidden Vulkan runner, a DLL test program and a private copy of the packaged game under Intermediate/Parity. The build script inserts recording calls in generated copies of the C++ translation units. The reference editor, CUDA sources and production binaries stay in place.
* Capture replays the Shipping workshop with the private recording DLL. Verify replays the same commands in the original editor and through the standalone DLL API. The first cut is saved at round-trip precision by the runtime. Both controls load that same snapshot for the reload action. The original save routine writes fewer significant digits. Each fresh action must dirty exactly the same chunks across all nine tiles. Undo, redo and reload use the recorded masks to control the scope of remeshing.
* The capture stores the terrain arrays for each requested chunk and the inputs passed to the adaptive engine, including heights, materials, finishes, shaped heights, bounds, ordered voxel operations, primitives and refinement settings. The byte check runs before timing. The SHA-256 file retains proof of which inputs were compared. Input equality does not guarantee output triangle order or identical CUDA refinement results.
* Run alternates the sequence and its reverse. Vulkan uses the original engine and renderer with the workshop fixture. SerialFull runs the production DLL on one worker with incremental reuse disabled. Serial turns reuse on. Pair uses two workers when the batch permits. All three DLL runs disable pacing. Unpaced and Shipping run the packaged game with edit pacing off and on respectively. FrameControl repeats Unpaced against a 60 FPS cap. None of the timing runs write audit records.
* Profile builds separate NVTX runners. The kernel table sums CUDA activity inside each fresh edit after ordinary GPU tile submission. It excludes startup, undo, redo and load. Trace files and SQLite exports stay in Saved. Poll compares the current blocking event with the original one-millisecond sleep and a private build using thread yield. Yield can consume a CPU core while waiting. The original audit predates the event and has two modes.
* Analyze checks action order, masks, worker counts, successful direct transfers and collision timestamps, then writes per-edit samples, equally weighted arithmetic means and pooled frame percentiles. There are six fresh edits, three brush actions and three voxel actions. The latter two groups partition the six. Seven history actions are reported separately. Edit IDs 1 to 13 correspond to engine steps 1 and 3 through 14 because step 2 saves the scene. The packaged replay continues beyond these steps. Its raw summary.csv files cover more actions than the aggregate tables.

## Data layout

The top-level actions.csv contains edit ID, action enum, primitive count and voxel count. The columns of tiles.csv are edit ID, tile X, tile Z, requested mask, adaptive mask, generated source count, source ms, mesh ms, adaptive ms and summed CUDA stage ms. Recording adds I/O to these timings. Use timing/summary.csv for comparisons and timing/runs.csv for variability. Control runs use the same columns. Cap601 and Cap602 denote runs 1 and 2 at 60 FPS.

Vulkan total_ms includes the editor, resident tile work, meshing, mesh submission and the first completed frame. idle_ms is a separate subsequent frame. Shipping total_ms ends at collision publication. fence_ms ends when the game observes a swapchain fence. transfer_ms is nested in convert_ms. worker_max_ms is the longest worker collision cook. cook_window_ms overlaps other work. other_ms is total minus mesh, conversion and swap, adding back any reported overlap between the leading conversion and the next native build. It includes scheduling and publication waits. kernel_ms is the sum of instrumented stage spans, which may overlap or include waits. See kernels.csv for measured individual GPU activities.

See the [measurements and limitations](../../MEASUREMENTS.md#cross-engine-workshop-audit).

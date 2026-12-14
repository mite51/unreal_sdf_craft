param([string]$Cuda='12.8')
$ErrorActionPreference='Stop'
$root=(Get-Item "$PSScriptRoot/../..").FullName
$build="$root/Intermediate/Parity/Reference"
if ($Cuda -ne '12.8') { throw 'This fixture links against the CUDA 12.8 native build' }
cmake -S "$root/../minecraft_sdf" -B $build -G 'Visual Studio 17 2022' -A x64 -T "cuda=$Cuda" -DCMAKE_CUDA_ARCHITECTURES=89 -DBUILD_TERRAIN_BENCHMARKS=ON
if ($LASTEXITCODE) { throw 'Vulkan configuration failed' }
cmake --build $build --config Release --target RuntimeTerrainBench MineCraftSDF TreePrefabGpuCheck TerrainBench16 SDFTests --parallel 6
if ($LASTEXITCODE) { throw 'Vulkan build failed' }
& "$PSScriptRoot/build.cmd" capture native vulkan
if ($LASTEXITCODE) { throw 'Parity build failed' }
& "$PSScriptRoot/build.cmd" route arrival
if ($LASTEXITCODE) { throw 'Performance runners failed' }

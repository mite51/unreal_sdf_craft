param([string]$Cuda='12.8',[string]$Architecture='89')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$build="$root/Intermediate/Native-$Cuda"
cmake -S "$root/Native" -B $build -G 'Visual Studio 17 2022' -A x64 -T "cuda=$Cuda" "-DCMAKE_CUDA_ARCHITECTURES=$Architecture"
if ($LASTEXITCODE) { throw 'CMake configuration failed' }
cmake --build $build --config Release --parallel 6
if ($LASTEXITCODE) { throw 'Native compilation failed' }
ctest --test-dir $build -C Release --output-on-failure
if ($LASTEXITCODE) { throw 'Native tests failed' }

param([int]$Repetitions=40,[switch]$Private)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$src=(Resolve-Path "$root/../minecraft_sdf").Path
$out=(New-Item -ItemType Directory "$root/Saved/Baseline/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
$oldTemp=$env:TEMP
$oldTmp=$env:TMP
Push-Location $src
try {
    $env:TEMP=$env:TMP=(New-Item -ItemType Directory "$out/temp").FullName
    $hash=git rev-parse HEAD
    if ($LASTEXITCODE) { throw 'Cannot determine source revision' }
    $build=if($Private){"$root/Intermediate/Parity/Reference"}else{"$src/build"}
    [ordered]@{
        checkout=$hash
        modified=(git status --short --untracked-files=no)
        binary_sha256=(Get-FileHash "$build/Release/RuntimeTerrainBench.exe").Hash
        gpu=(nvidia-smi --query-gpu=name,driver_version,pci.bus_id --format=csv,noheader)
        repetitions=$Repetitions
        protocol='benchmarks/runtime_terrain_bench.cpp'
    } | ConvertTo-Json | Set-Content "$out/environment.json"
    ctest --test-dir $build -C Release --output-on-failure -O "$out/tests.log"
    if ($LASTEXITCODE) { throw 'Source regression tests failed' }
    if($Private){
        # Upstream script resolves ./build/Release relative to the caller.
        $staging=New-Item -ItemType Directory "$out/temp/build/Release" -Force
        Copy-Item -LiteralPath "$build/Release/RuntimeTerrainBench.exe","$build/Release/cudart64_12.dll" -Destination $staging
        Set-Location "$out/temp"
    }
    & "$src/benchmarks/run_runtime.ps1" -Repetitions $Repetitions -OutputDir $out
    Write-Output $out
} finally {
    Pop-Location
    $env:TEMP=$oldTemp
    $env:TMP=$oldTmp
}

param([Parameter(Mandatory)][string]$Directory,
      [string]$Nsys="C:/Program Files/NVIDIA Corporation/Nsight Systems 2026.5.2/target-windows-x64/nsys.exe")
$ErrorActionPreference='Stop'
$root=(Get-Item "$PSScriptRoot/../..").FullName
$work="$root/Intermediate/Parity"
$base=(Get-Item $Directory).FullName
if (!(Test-Path "$base/inputs.csv") -or $env:SDF_AUDIT -or $env:SDF_VERIFY_INCREMENTAL -or $env:SDF_REMESH_TRACE) {
    throw 'Use the verified capture and a fresh shell'
}
& "$PSScriptRoot/build.cmd" profile
if ($LASTEXITCODE) {throw 'Profile build failed'}
$out=(New-Item -ItemType Directory "$base/profile").FullName
$old=@{}
foreach ($k in 'ADAPTIVE_WORKERS','EDIT_PACING','INCREMENTAL','INCREMENTAL_REFINE') {
    $old[$k]=[Environment]::GetEnvironmentVariable("SDF_$k")
}
try {
    $env:SDF_ADAPTIVE_WORKERS='1'
    $env:SDF_EDIT_PACING='0'
    $env:SDF_INCREMENTAL_REFINE='1'
    foreach ($mode in 'Vulkan','SerialFull','Serial') {
        $env:SDF_INCREMENTAL=if ($mode -eq 'SerialFull') {'0'} else {'1'}
        $exe=if ($mode -eq 'Vulkan') {"$work/VulkanProfile.exe"} else {"$work/stock/NativeProfile.exe"}
        & $Nsys profile --trace=cuda,nvtx --sample=none --cpuctxsw=none -o "$out/$mode" $exe "$base/auditUE" "$out/$mode.csv"
        if ($LASTEXITCODE) {throw "Profile failed for $mode"}
        & $Nsys export --type=sqlite -o "$out/$mode.sqlite" "$out/$mode.nsys-rep"
        if ($LASTEXITCODE) {throw "SQLite export failed for $mode"}
    }
} finally {
    foreach ($k in $old.Keys) {[Environment]::SetEnvironmentVariable("SDF_$k",$old[$k])}
}
python "$PSScriptRoot/kernels.py" $out
if ($LASTEXITCODE) {throw 'Kernel analysis failed'}

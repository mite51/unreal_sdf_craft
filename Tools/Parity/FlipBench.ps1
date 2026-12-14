param([Parameter(Mandatory)][string]$Directory,[ValidateRange(1,12)][int]$Rounds=4)
$ErrorActionPreference='Stop'
$root=(Get-Item "$PSScriptRoot/../..").FullName
$work="$root/Intermediate/Parity/stock"
$inputDir=(Get-Item "$Directory/auditUE").FullName
$out=(New-Item -ItemType Directory "$Directory/flips-$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
$out
$hash=(Get-FileHash "$work/SdfCuda.dll").Hash
if ($hash -ne (Get-FileHash "$root/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll").Hash) {
    throw 'Rebuild the native parity replay with Tools/Parity/build.cmd native'
}
$hash | Set-Content "$out/dll.sha256"
$previous=@{}
$results=@()
foreach ($key in 'WARP_FLIPS','GPU_ROUNDS','ADAPTIVE_WORKERS','EDIT_PACING','INCREMENTAL','INCREMENTAL_REFINE',
         'TEST_ROUND_GROW','COMPARE_CLIP','TEST_CLIP_RETRY','REMESH_TRACE','VERIFY_INCREMENTAL','AUDIT','BATCH_SUBMISSION') {
    $previous[$key]=[Environment]::GetEnvironmentVariable("SDF_$key")
}
try {
    foreach ($key in $previous.Keys) { [Environment]::SetEnvironmentVariable("SDF_$key",[NullString]::Value) }
    $env:SDF_EDIT_PACING='0'
    $env:SDF_GPU_ROUNDS='1'
    $env:SDF_ADAPTIVE_WORKERS='2'
    for ($i=1;$i -le $Rounds;$i++) {
        $order=@('Before','After')
        if ($i%2 -eq 0) { [array]::Reverse($order) }
        foreach ($mode in $order) {
            $env:SDF_WARP_FLIPS=if ($mode -eq 'Before') {'0'} else {'1'}
            $run="$mode$i"
            & "$work/Native.exe" $inputDir "$out/$run.csv" *> "$out/$run.log"
            if ($LASTEXITCODE) { throw "Native replay failed at $run" }
            $data=Import-Csv "$out/$run.csv"
            if ($data.Count -ne 14 -or $data[0].generated -ne '196' -or ($data[1..13] | Where-Object { $_.generated -ne '0' })) {
                throw "Unexpected workload at $run"
            }
            $fresh=$data[1,4,7,8,9,10]
            $results+=[pscustomobject]@{mode=$mode;run=$run;adaptive_ms=($fresh | Measure-Object adaptive_ms -Average).Average}
        }
    }
} finally {
    foreach ($key in $previous.Keys) { [Environment]::SetEnvironmentVariable("SDF_$key",$previous[$key]) }
}
$results | Export-Csv "$out/runs.csv" -NoTypeInformation
$results | Group-Object mode | ForEach-Object {
    "$($_.Name) adaptive ms = $(($_.Group | Measure-Object adaptive_ms -Average).Average)"
}

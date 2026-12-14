# Isolate the seam cut in the native transfer fixture. No Unreal rendering,
# validation kernels, extra waits or history hits for the edited geometry.
param([string]$Cuda='12.8',[ValidateRange(1,20)][int]$Repeats=3,
      [ValidateSet(1,2)][int]$Workers=1)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$build="$root/Intermediate/Native-$Cuda"
$exe="$build/Release/TransferTests.exe"
$folder=(New-Item -ItemType Directory "$root/Saved/Refinement/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
$folder
$settings=@{
    SDF_INCREMENTAL='1'; SDF_INCREMENTAL_REFINE='0'; SDF_ADAPTIVE_WORKERS="$Workers"
    SDF_EDIT_PACING='0'; SDF_VERIFY_INCREMENTAL='0'; SDF_REMESH_TRACE=$null
    SDF_COMPARE_CLIP=$null; SDF_TEST_CLIP_RETRY=$null
}
function Set-RefinementVariable($Name,$Value) {
    if ($null -eq $Value) { [Environment]::SetEnvironmentVariable($Name,[NullString]::Value) }
    else { [Environment]::SetEnvironmentVariable($Name,$Value) }
}
$prior=@{}
$rows=@()
foreach ($name in $settings.Keys) { $prior[$name]=[Environment]::GetEnvironmentVariable($name) }
Push-Location $build
try {
    foreach ($name in $settings.Keys) { Set-RefinementVariable $name $settings[$name] }
    for ($i=0; $i -lt $Repeats; ++$i) {
        $order=if ($i%2) { 1,0,0,1 } else { 0,1,1,0 }
        foreach ($mode in $order) {
            $env:SDF_INCREMENTAL_REFINE="$mode"
            $log="$folder/run$($rows.Count).log"
            & $exe *> $log
            if ($LASTEXITCODE) { throw "Transfer fixture failed in $log" }
            $line=Get-Content $log | Where-Object { $_ -like 'Seam cut *' }
            if (!$line -or $line -notmatch '^Seam cut workers=(\d+) adaptive_ms=([\d.]+) kernel_ms=([\d.]+)$') {
                throw "Missing seam timings in $log. Rebuild the native tests."
            }
            if ([int]$Matches[1] -ne $Workers) { throw "Worker configuration unavailable in $log" }
            $rows+=[pscustomobject]@{
                run=$rows.Count; refinement=$mode; workers=$Workers
                adaptive_ms=[double]$Matches[2]; kernel_ms=[double]$Matches[3]
            }
        }
    }
    $rows | Export-Csv "$folder/cuts.csv" -NoTypeInformation
    $rows | Format-Table
} finally {
    foreach ($name in $prior.Keys) { Set-RefinementVariable $name $prior[$name] }
    Pop-Location
}

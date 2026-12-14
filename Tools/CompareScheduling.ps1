[CmdletBinding()]
param([ValidateSet('Development','Shipping')][string]$Configuration='Shipping',
      [ValidateSet(1080,1440)][int]$Height=1440,
      [ValidateRange(1,12)][int]$Rounds=4,
      [ValidateRange(120,240)][int]$EditFPS=128,
      [ValidateRange(0,240)][int]$MaxFPS=0,[switch]$Pipeline,[switch]$Contention,[switch]$GpuRounds,[switch]$Flips,[switch]$Submission,
      [ValidateRange(0,2)][int]$GraphRounds=2)
if ([int]$Pipeline.IsPresent+[int]$Contention.IsPresent+[int]$GpuRounds.IsPresent+[int]$Flips.IsPresent+[int]$Submission.IsPresent -gt 1) { throw 'Select one comparison at a time' }
if (!$Submission -and $PSBoundParameters.ContainsKey('GraphRounds')) { throw 'GraphRounds requires -Submission' }
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$test=if ($Submission) {'Submission'} elseif ($Flips) {'Flips'} elseif ($GpuRounds) {'GpuRounds'} elseif ($Contention) {'Contention'} elseif ($Pipeline) {'Pipeline'} else {'Scheduling'}
$out=(New-Item -ItemType Directory "$root/Saved/$test/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
$out
if ($Submission) { Set-Content "$out/graph-rounds.txt" $GraphRounds }
$game="$root/Saved/Packages/$Configuration/Windows/SdfCraft"
$dll="$game/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll"
if ((Get-FileHash $dll).Hash -ne (Get-FileHash "$root/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll").Hash) {
    throw 'The packaged DLL does not match the current plugin'
}
Get-FileHash -LiteralPath $dll -Algorithm SHA256 | Select-Object -ExpandProperty Hash | Set-Content "$out/dll.sha256"
Get-FileHash -LiteralPath "$game/Binaries/Win64/SdfCraft-Win64-$Configuration.exe" | Select-Object -ExpandProperty Hash | Set-Content "$out/game.sha256"
$old=@{}
foreach ($key in 'ROUND_GRAPH','QUEUE_SUBMISSION','WARP_FLIPS','GPU_ROUNDS','TEST_ROUND_GROW','BATCH_SUBMISSION','EDIT_PIPELINE','EDIT_FPS','SOURCE_WAIT','ADAPTIVE_WORKERS','EDIT_PACING','GPU_PACING','PAIR_PACING',
                  'INCREMENTAL','INCREMENTAL_REFINE','COMPARE_CLIP','TEST_CLIP_RETRY','REMESH_TRACE','VERIFY_INCREMENTAL') {
    $old[$key]=[Environment]::GetEnvironmentVariable("SDF_$key")
}
try {
    foreach ($key in $old.Keys) { [Environment]::SetEnvironmentVariable("SDF_$key",[NullString]::Value) }
    for ($i=1;$i -le $Rounds;$i++) {
        $order=@('Before','After')
        if ($i%2 -eq 0) { [array]::Reverse($order) }
        foreach ($name in $order) {
            $env:SDF_QUEUE_SUBMISSION=if ($Submission -and $name -eq 'After') {'1'} else {'0'}
            $env:SDF_ROUND_GRAPH=if ($Submission -and $name -eq 'After') {"$GraphRounds"} else {'0'}
            $env:SDF_WARP_FLIPS=if ($Flips -and $name -eq 'After') {'1'} else {'0'}
            $env:SDF_GPU_ROUNDS=if ($Submission -or $Flips -or ($GpuRounds -and $name -eq 'After')) {'1'} else {'0'}
            $env:SDF_BATCH_SUBMISSION=if ($Submission -or $Flips -or $GpuRounds -or ($Contention -and $name -eq 'After')) {'1'} else {'0'}
            $env:SDF_EDIT_PIPELINE=if ($Submission -or $Flips -or $GpuRounds -or $Contention -or ($Pipeline -and $name -eq 'After')) {'1'} else {'0'}
            $env:SDF_EDIT_FPS=if ($Submission -or $Flips -or $GpuRounds -or $Contention -or $Pipeline -or $name -eq 'After') {"$EditFPS"} else {'0'}
            $env:SDF_SOURCE_WAIT=if ($Submission -or $Flips -or $GpuRounds -or $Contention -or $Pipeline -or $name -eq 'After') {'1'} else {'0'}
            $run="$name$i"
            Write-Output $run
            Add-Content "$out/order.txt" $run
            & "$PSScriptRoot/TestEdits.ps1" -Configuration $Configuration -Height $Height -Replay -MaxFPS $MaxFPS *> "$out/$run.log"
            $from=Get-Content "$out/$run.log" -First 1
            $dest=New-Item -ItemType Directory "$out/$run"
            foreach ($file in 'edit.json','forest.json','edits.csv','presentation.csv','transfer.csv','play.csv','summary.csv') {
                Copy-Item -LiteralPath "$from/$file" -Destination $dest.FullName
            }
        }
    }
} finally {
    foreach ($key in $old.Keys) {[Environment]::SetEnvironmentVariable("SDF_$key",$old[$key])}
}
python "$PSScriptRoot/Parity/scheduling.py" $out $EditFPS $MaxFPS $test
if ($LASTEXITCODE) {throw "Scheduling verification failed in $out"}

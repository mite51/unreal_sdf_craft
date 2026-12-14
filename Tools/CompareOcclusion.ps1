param([ValidateRange(1,12)][int]$Rounds=6,[switch]$Visual,[switch]$TileQueries,[switch]$CompareTiles)
if ($CompareTiles -and ($Visual -or $TileQueries)) { throw 'Run -CompareTiles separately' }
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$out=(New-Item -ItemType Directory "$root/Saved/Occlusion/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $out
$game="$root/Saved/Packages/Shipping/Windows/SdfCraft"
Get-FileHash -LiteralPath "$game/Binaries/Win64/SdfCraft-Win64-Shipping.exe","$game/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll" |
    ForEach-Object { $_.Hash+'  '+(Split-Path -Leaf $_.Path) } | Set-Content "$out/binaries.txt"
$old=@{}
try {
    foreach ($key in 'ROUND_GRAPH','QUEUE_SUBMISSION','WARP_FLIPS','GPU_ROUNDS','TEST_ROUND_GROW','BATCH_SUBMISSION','EDIT_PIPELINE','EDIT_FPS','SOURCE_WAIT','ADAPTIVE_WORKERS','EDIT_PACING','GPU_PACING','PAIR_PACING','INCREMENTAL','INCREMENTAL_REFINE','COMPARE_CLIP','TEST_CLIP_RETRY','REMESH_TRACE','VERIFY_INCREMENTAL') {
        $old[$key]=[Environment]::GetEnvironmentVariable("SDF_$key")
        [Environment]::SetEnvironmentVariable("SDF_$key",[NullString]::Value)
    }
    $runs=if ($Visual) { 'Reference','One1','Two1','Two2','One2','ReferenceRepeat' }
    else {
        for ($i=1; $i -le $Rounds; $i++) {
            $pair=if ($CompareTiles) { "Queried$i","Protected$i" } else { "One$i","Two$i" }
            if ($i%2 -eq 0) { [array]::Reverse($pair) }
            $pair
        }
    }
    foreach ($name in $runs) {
        $depth=if ($name -like 'Two*') {2} else {1}
        $reference=$name -like 'Reference*'
        $testTiles=$TileQueries -or $name -like 'Queried*'
        $height=if ($Visual) {720} else {1440}
        Write-Output $name
        & "$PSScriptRoot/TestEdits.ps1" -Configuration Shipping -Height $height -Replay -OcclusionFrames $depth -VisibilityProbe:$Visual -NoQueries:$reference -TileQueries:$testTiles *> "$out/$name.log"
        $dir=Get-Content "$out/$name.log" -First 1
        [pscustomobject]@{run=$name;directory=$dir} | Export-Csv -Append -NoTypeInformation "$out/captures.csv"
    }
} finally {
    foreach ($key in $old.Keys) { [Environment]::SetEnvironmentVariable("SDF_$key",$old[$key]) }
}
if ($Visual) {
    & "$PSScriptRoot/CompareVisibility.ps1" -Directory $out
} else {
    python "$PSScriptRoot/Parity/occlusion.py" $out
    if ($LASTEXITCODE) { throw "Replay verification failed in $out" }
    Get-Content "$out/results/summary.csv"
}

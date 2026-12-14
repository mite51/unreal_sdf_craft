param([ValidateSet('Shipping','Development')][string]$Configuration='Shipping',
      [ValidateSet(1080,1440)][int]$Height=1440,[switch]$EditPacing)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$dir=(New-Item -ItemType Directory "$root/Saved/Transfers/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
$dir
function Get-TransferMedian($samples) {
    $sorted=@($samples | ForEach-Object { [double]$_ } | Sort-Object)
    if (!$sorted.Count) { throw 'No samples' }
    ($sorted[[Math]::Floor(($sorted.Count-1)/2)]+$sorted[[Math]::Floor($sorted.Count/2)])/2
}
$results=@()
$modes=if ($EditPacing) { 'Unpaced1','Paced1','Paced2','Unpaced2' } else { 'Host1','Direct1','Direct2','Host2' }
foreach ($mode in $modes) {
    $hostPath=$mode.StartsWith('Host')
    $previousPacing=$env:SDF_EDIT_PACING
    try {
        if ($EditPacing) { $env:SDF_EDIT_PACING=if ($mode.StartsWith('Unpaced')) { '0' } else { '1' } }
        & "$PSScriptRoot/TestEdits.ps1" -Configuration $Configuration -Height $Height -Replay -HostMesh:$hostPath *> "$dir/$mode.log"
    } finally {
        if ($EditPacing) { $env:SDF_EDIT_PACING=$previousPacing }
    }
    $path=Get-Content "$dir/$mode.log" -First 1
    $rows=@(Import-Csv "$path/transfer.csv")
    $edits=@(Import-Csv "$path/edits.csv" | Select-Object -First 13)
    $frames=@(Import-Csv "$path/summary.csv")
    $editFrames=$frames | Where-Object phase -eq edits
    $overBudget=@(Import-Csv "$path/play.csv" | Where-Object {
        [int]$_.step -ge 1 -and [int]$_.step -le 19 -and [double]$_.frame_ms -gt (1000/120)
    }).Count
    $flight=$frames | Where-Object phase -eq flight
    $forest=Get-Content "$path/forest.json" -Raw | ConvertFrom-Json
    if (!$rows -or ($rows | Where-Object { [int]$_.status -ne 0 -or [long]$_.validation_bytes -ne 0 })) {
        throw "Fallback or validation readback in $path"
    }
    $ordinary=@($rows | Where-Object { [int]$_.generated_mask -ne 0 })
    if (!$hostPath -and !$ordinary) { throw "CUDA generation was not used in $path" }
    $results+=[pscustomobject]@{
        mode=$mode; folder=(Split-Path $path -Leaf); height=$Height; batches=$rows.Count
        cudaBatches=$ordinary.Count; sharedBytes=($rows.bytes | Measure-Object -Sum).Sum
        sourceBytes=($rows.source_bytes | Measure-Object -Sum).Sum
        hostMeshBytes=($rows.host_mesh_bytes | Measure-Object -Sum).Sum
        readyMs=$forest.readyMs; conversionMs=(Get-TransferMedian $edits.convert_ms)
        editMs=(Get-TransferMedian $edits.total_ms); flightMs=$flight.median; flightP95=$flight.p95
        editFrames=$editFrames.frames; editFrameP95=$editFrames.p95; over120HzBudget=$overBudget
        worstFlight=$flight.worst
    }
    $results | Export-Csv "$dir/results.csv"
}
$results | Format-Table

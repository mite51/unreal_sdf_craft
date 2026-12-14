# Use the same executable for both paths. Only the cook and basin cache vary.
param([ValidateSet('Shipping','Development')][string]$Configuration='Shipping',
      [ValidateSet(1080,1440)][int]$Height=1440)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$dir=(New-Item -ItemType Directory "$root/Saved/Collision/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
$dir
function Get-CollisionMedian($rows,$field) {
    $samples=@($rows | ForEach-Object { [double]$_.$field } | Sort-Object)
    if (!$samples.Count) { throw 'Missing collision samples' }
    ($samples[[Math]::Floor(($samples.Count-1)/2)]+$samples[[Math]::Floor($samples.Count/2)])/2
}
$results=@()
foreach ($mode in 'Before1','After1','After2','Before2') {
    $standard=$mode.StartsWith('Before')
    & "$PSScriptRoot/TestEdits.ps1" -Configuration $Configuration -Height $Height -Replay -StandardCook:$standard -StandardWater:$standard *> "$dir/$mode.log"
    $path=Get-Content "$dir/$mode.log" -First 1
    $edits=@(Import-Csv "$path/edits.csv" | Select-Object -First 13)
    $transfer=Import-Csv "$path/transfer.csv"
    if (!$transfer -or ($transfer | Where-Object { [int]$_.status -or [long]$_.host_mesh_bytes -or [long]$_.validation_bytes })) {
        throw "Unexpected host transfer or validation in $path"
    }
    if (!$standard -and ($edits | Where-Object { [int]$_.worker_cooks -eq 0 })) { throw "Missing worker collision in $path" }
    $frames=Import-Csv "$path/summary.csv" | Where-Object phase -eq edits
    $wall=Import-Csv "$path/play.csv" | Where-Object step -eq 13
    $results+=[pscustomobject]@{
        mode=$mode; folder=(Split-Path $path -Leaf); height=$Height
        editMs=Get-CollisionMedian $edits total_ms
        swapMs=Get-CollisionMedian $edits swap_ms
        waterMs=Get-CollisionMedian $edits water_ms
        workerMaxMedianMs=Get-CollisionMedian $edits worker_max_ms
        editP95=$frames.p95; worst=$frames.worst
        step13Worst=($wall.frame_ms | Measure-Object -Maximum).Maximum
    }
    $results | Export-Csv "$dir/results.csv"
}
$results | Format-Table

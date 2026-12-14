# Compare split and grouped edit jobs, or keep both workers active and
# compare the original and updated CUDA schedules on the same executable.
param([ValidateSet('Shipping','Development')][string]$Configuration='Shipping',
      [ValidateSet(1080,1440)][int]$Height=1440,[switch]$Reverse,[switch]$PairPacing,[switch]$GpuPacing,[switch]$Incremental,[switch]$Refinement)
$ErrorActionPreference='Stop'
if (([int]$GpuPacing.IsPresent + [int]$PairPacing.IsPresent + [int]$Incremental.IsPresent + [int]$Refinement.IsPresent) -gt 1) {
    throw 'Choose one comparison at a time'
}
$root=Split-Path $PSScriptRoot
$dir=(New-Item -ItemType Directory "$root/Saved/AdaptiveWorkers/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
$dir
function Get-AdaptiveMedian($rows,$field) {
    $samples=@($rows | ForEach-Object { [double]$_.$field } | Sort-Object)
    if ($samples.Count -ne 13) { throw 'Expected 13 terrain edits' }
    $samples[6]
}
$prior=$env:SDF_ADAPTIVE_WORKERS
$priorPacing=$env:SDF_EDIT_PACING
$priorPair=$env:SDF_PAIR_PACING
$priorGpu=$env:SDF_GPU_PACING
$priorIncremental=$env:SDF_INCREMENTAL
$priorRefine=$env:SDF_INCREMENTAL_REFINE
$priorTrace=$env:SDF_REMESH_TRACE
$priorVerify=$env:SDF_VERIFY_INCREMENTAL
try {
    $env:SDF_REMESH_TRACE=$null
    $env:SDF_VERIFY_INCREMENTAL='0'
    $results=@()
    $modes=if ($Reverse) { 'After3','Before3','Before4','After4' } else { 'Before1','After1','After2','Before2' }
    foreach ($mode in $modes) {
        $after=$mode.StartsWith('After')
        $pair=$GpuPacing -or $PairPacing -or $Incremental -or $Refinement -or $after
        # Keep earlier baselines reproducible with the original full-remesh workload.
        $env:SDF_INCREMENTAL=if ($Refinement -or ($Incremental -and $after)) { '1' } else { '0' }
        $env:SDF_INCREMENTAL_REFINE=if ($Refinement -and $after) { '1' } else { '0' }
        if ($Incremental -or $Refinement) {
            $env:SDF_EDIT_PACING='1'
            $env:SDF_PAIR_PACING='1'
            $env:SDF_GPU_PACING='1'
        }
        if ($PairPacing -or $GpuPacing) {
            $env:SDF_EDIT_PACING='1'
            $env:SDF_PAIR_PACING=if ($GpuPacing -or $after) { '1' } else { '0' }
            $env:SDF_GPU_PACING=if ($GpuPacing -and $after) { '1' } else { '0' }
        }
        $env:SDF_ADAPTIVE_WORKERS=if ($pair) { '2' } else { '1' }
        & "$PSScriptRoot/TestEdits.ps1" -Configuration $Configuration -Height $Height -Replay *> "$dir/$mode.log"
        $path=Get-Content "$dir/$mode.log" -First 1
        $edits=@(Import-Csv "$path/edits.csv" | Select-Object -First 13)
        $transfer=Import-Csv "$path/transfer.csv"
        if (!$transfer -or ($transfer | Where-Object { [int]$_.status -or [long]$_.host_mesh_bytes -or [long]$_.validation_bytes })) {
            throw "Unexpected terrain transfer path in $path"
        }
        $pairs=@($transfer | Where-Object { [int]$_.adaptive_workers -eq 2 -and [int]$_.mask -ne 65535 })
        if ($pair -ne ($pairs.Count -gt 0)) { throw "Unexpected parallel edit count in $path. Check CUDA memory availability and package version." }
        $frames=Import-Csv "$path/summary.csv" | Where-Object phase -eq edits
        $samples=@(Import-Csv "$path/play.csv" | Where-Object {
            [int]$_.step -ge 1 -and [int]$_.step -le 19
        })
        $times=@($samples | ForEach-Object { [double]$_.frame_ms })
        $avgPause=$null
        if ($GpuPacing) {
            $rounds=($samples | Measure-Object -Property pacing_rounds -Sum).Sum
            $requested=($samples | Measure-Object -Property pacing_requested_us -Sum).Sum
            if (!$rounds -or (!$after -and $requested -ne $rounds*1000) -or $requested -gt $rounds*1000) {
                throw "Invalid worker pacing data in $path"
            }
            $avgPause=[Math]::Round($requested/$rounds,1)
        }
        if ($times.Count -ne [int]$frames.frames) { throw "Incomplete edit frame trace in $path" }
        $brush=@($edits | Where-Object { [int]$_.action -in 4,5 })
        if ($brush.Count -ne 3) { throw "Expected two cuts and an addition in $path" }
        $results+=[pscustomobject]@{
            brushMs=[Math]::Round(($brush | Measure-Object total_ms -Average).Average,3)
            brushAdaptiveMs=[Math]::Round(($brush | Measure-Object adaptive_ms -Average).Average,3)
            brushKernelMs=[Math]::Round(($brush | Measure-Object kernel_ms -Average).Average,3)
            mode=$mode; folder=(Split-Path $path -Leaf); height=$Height
            parallelEdits=$pairs.Count; batches=$transfer.Count
            historyEdits=@($edits | Where-Object { [double]$_.kernel_ms -eq 0 }).Count
            adaptiveMs=Get-AdaptiveMedian $edits adaptive_ms
            convertMs=Get-AdaptiveMedian $edits convert_ms
            editMs=Get-AdaptiveMedian $edits total_ms
            editP95=$frames.p95; worst=$frames.worst
            editFrames=$times.Count
            over120Hz=@($times | Where-Object { $_ -gt (1000/120) }).Count
            over10ms=@($times | Where-Object { $_ -gt 10 }).Count
            pairPacing=$env:SDF_PAIR_PACING; gpuPacing=$env:SDF_GPU_PACING; meanPauseUs=$avgPause
        }
        $results | Export-Csv "$dir/results.csv"
    }
    $results | Format-Table
} finally {
    $env:SDF_ADAPTIVE_WORKERS=$prior
    $env:SDF_EDIT_PACING=$priorPacing
    $env:SDF_PAIR_PACING=$priorPair
    $env:SDF_GPU_PACING=$priorGpu
    $env:SDF_INCREMENTAL=$priorIncremental
    $env:SDF_INCREMENTAL_REFINE=$priorRefine
    $env:SDF_REMESH_TRACE=$priorTrace
    $env:SDF_VERIFY_INCREMENTAL=$priorVerify
}

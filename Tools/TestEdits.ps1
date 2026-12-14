param([ValidateSet('Development','Shipping')][string]$Configuration='Development', [ValidateRange(0,1000)][int]$MaxFPS=0,
      [ValidateSet(720,1080,1440)][int]$Height=720,[switch]$Replay,[switch]$Insights,[switch]$NoPrefetch,[switch]$NoEarlyFonts,
      [switch]$HostMesh,[switch]$CheckTransfer,[switch]$StandardCook,[switch]$StandardWater,[switch]$CheckCook,[switch]$CheckRemesh,
      [ValidateRange(0,2)][int]$OcclusionFrames=0,[switch]$VisibilityProbe,[switch]$NoQueries,[switch]$TileQueries)
$ErrorActionPreference='Stop'
if (($OcclusionFrames -or $VisibilityProbe) -and !$Replay) { throw 'Occlusion diagnostics require -Replay' }
if ($NoQueries -and !$VisibilityProbe) { throw 'Use -NoQueries only with -VisibilityProbe' }
if ($Insights -and $Configuration -ne 'Development') { throw "Use Development for Insights" }
$root=Split-Path $PSScriptRoot
$exe="$root/Saved/Packages/$Configuration/Windows/SdfCraft.exe"
$out=(New-Item -ItemType Directory "$root/Saved/EditTests/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $out
$width=[int]($Height*16/9)
$flags="-d3d12 -windowed -ForceRes -ResX=$width -ResY=$Height -NoVSync -nosplash -unattended -nosound"
if ($HostMesh -and $CheckTransfer) { throw 'Select the host or checked GPU path' }
if ($CheckCook -and ($StandardCook -or $StandardWater -or !$Replay)) { throw 'CheckCook needs Replay and both optimized paths' }
if ($CheckCook) { $flags+=' -SdfCheckCook' }
if ($StandardCook) { $flags+=' -SdfStandardCook' }
if ($StandardWater) { $flags+=' -SdfStandardWater' }
if ($HostMesh) { $flags+=' -SdfHostMesh' }
if ($CheckTransfer) { $flags+=' -SdfCheckTransfer' }
if ($Configuration -eq 'Development') { $flags+=' -abslog="'+$out+'/run.log"' }
if ($CheckRemesh -and (!$Replay -or $HostMesh)) { throw 'CheckRemesh requires a GPU replay' }
if ($Replay) { $flags+=' -SdfReplay' }
if ($Insights) { $flags+=" -trace=cpu,gpu,frame,bookmark,loadtime -tracefile=`"$out/Replay.utrace`"" }
if ($OcclusionFrames) { $flags+=" -SdfOcclusionFrames=$OcclusionFrames" }
if ($VisibilityProbe) { $flags+=' -SdfVisibilityProbe' }
if ($TileQueries) { $flags+=' -SdfTileQueries' }
if ($NoQueries) { $flags+=' -SdfNoQueries' }
if ($MaxFPS) { $flags += " -SdfMaxFPS=$MaxFPS" }
$flags += " -SdfEditTest=`"$out`""
if ($NoEarlyFonts) { $flags+=' -SdfNoEarlyFonts' }
if ($NoPrefetch) { $flags+=' -SdfNoPrefetch' }
$launchTimer=[Diagnostics.Stopwatch]::StartNew()
$previousClipCheck=$env:SDF_COMPARE_CLIP
$previousIncremental=$env:SDF_INCREMENTAL
$previousVerify=$env:SDF_VERIFY_INCREMENTAL
$previousRefine=$env:SDF_INCREMENTAL_REFINE
$previousTrace=$env:SDF_REMESH_TRACE
try {
    if ($CheckRemesh) {
        $env:SDF_INCREMENTAL='1'
        $env:SDF_INCREMENTAL_REFINE='1'
        $env:SDF_VERIFY_INCREMENTAL='1'
        $env:SDF_REMESH_TRACE="$out/reuse.csv"
    }
    if ($CheckTransfer) { $env:SDF_COMPARE_CLIP='1' }
    $process=Start-Process -FilePath $exe -ArgumentList $flags -PassThru -WindowStyle Hidden
} finally {
    $env:SDF_COMPARE_CLIP=$previousClipCheck
    $env:SDF_INCREMENTAL=$previousIncremental
    $env:SDF_VERIFY_INCREMENTAL=$previousVerify
    $env:SDF_INCREMENTAL_REFINE=$previousRefine
    $env:SDF_REMESH_TRACE=$previousTrace
}
$started=$process.StartTime.ToUniversalTime()
if (!$process.WaitForExit(120000)) { throw "Timed out waiting for edit test PID $($process.Id)" }
$launchTimer.Stop()
$launchTimer.Elapsed.TotalMilliseconds.ToString('F3',[Globalization.CultureInfo]::InvariantCulture) | Set-Content "$out/process_ms.txt"
if (Test-Path "$out/startup.json") {
    # Written after the first component submission or collision queueing.
    $pickup=((Get-Item "$out/startup.json").CreationTimeUtc-$started).TotalMilliseconds
    $pickup.ToString('F3',[Globalization.CultureInfo]::InvariantCulture) | Set-Content "$out/launch_to_pickup_ms.txt"
}
if ($process.ExitCode -ne 0) { throw "Edit test exited with $($process.ExitCode)" }
$forest=Get-Content "$out/forest.json" -Raw | ConvertFrom-Json
$forest
if ($forest.trees -le 0 -or $forest.batches -le 0) { throw "Empty forest in $out" }
$data=Get-Content "$out/edit.json" -Raw | ConvertFrom-Json
$data
$edits=Import-Csv "$out/edits.csv"
if ($edits.Count -ne 17 -or $edits[0].chunks -ne 4 -or $edits[12].chunks -ne 2) { throw "Unexpected chunk update sequence in $out" }
if (!$data.pass -or !(Test-Path "$out/Workshop.png")) { throw "Edit verification failed in $out" }

if ($CheckCook -or $StandardCook) {
    $terrain=@($edits | Select-Object -First 13)
    foreach ($row in $terrain) {
        if ($null -eq $row.worker_cooks) { throw "Missing collision telemetry in $out" }
        if ($CheckCook -and [int]$row.worker_cooks -eq 0) { throw "Collision comparison skipped in $out" }
        if ($StandardCook -and [int]$row.worker_cooks -ne 0) { throw "Expected standard collision in $out" }
    }
}
if ($Replay) {
    if ($OcclusionFrames -or $VisibilityProbe) {
        $settings=Get-Content "$out/occlusion.json" -Raw | ConvertFrom-Json
        if ($settings.tileQueries -ne [int]$TileQueries.IsPresent -or
            ($OcclusionFrames -and ($settings.frames -ne $OcclusionFrames -or $settings.holdReset -ne ($OcclusionFrames-1))) -or
            $settings.queries -ne [int](!$NoQueries) -or $settings.probe -ne [int]$VisibilityProbe.IsPresent) {
            throw "Unexpected visibility settings in $out"
        }
    }
    if ($VisibilityProbe) {
        foreach ($frame in @(29..34)+@(55)+@(60..64)+@(80)+@(86..106)+@(125)) {
            if (!(Test-Path ("$out/View{0:D3}.png" -f $frame))) { throw "Missing camera frame $frame in $out" }
        }
        foreach ($step in 11..14) {
            if (!(Test-Path "$out/Edit$step.png")) { throw "Missing edit frame $step in $out" }
        }
    }
    Add-Type -AssemblyName System.Drawing
    $capture=[Drawing.Bitmap]::new("$out/Workshop.png")
    try {
        if ($capture.Width -ne $width -or $capture.Height -ne $Height) {
            throw "Wrong replay resolution $($capture.Width)x$($capture.Height)"
        }
    } finally { $capture.Dispose() }
    if ($Insights -and (Get-Item "$out/Replay.utrace").Length -lt 1024) { throw "Missing Insights data" }
    $frames=Import-Csv "$out/play.csv"
    $present=Import-Csv "$out/presentation.csv"
    if ($present.Count -ne 17 -or $frames[-1].step -ne 23 -or $frames[-1].live_tiles -ne 9) {
        throw "Incomplete replay in $out"
    }
    for ($i=0; $i -lt $edits.Count; $i++) {
        $row=$edits[$i]
        if ([double]$present[$i].collision_ms -ne [double]$row.total_ms -or
            [double]$present[$i].fence_ms -lt [double]$row.total_ms -or
            [int]$row.collision_faces -le 0 -or [int]$row.collision_vertices -gt [int]$row.render_vertices) {
            throw "Invalid collision or presentation data for edit $i in $out"
        }
    }
    $stats=foreach ($phase in 'startup','edits','flight','teleport','return') {
        $rows=@($frames | Where-Object {
            $n=[int]$_.step
            switch ($phase) {
                'startup' { $n -eq 0 }
                'edits' { $n -ge 1 -and $n -le 19 }
                'flight' { $n -in 20,21 }
                'teleport' { $n -eq 22 }
                'return' { $n -eq 23 }
            }
        })
        if (!$rows) { throw "Missing phase $phase" }
        $t=@($rows | ForEach-Object { [double]$_.frame_ms } | Sort-Object)
        $g=@($rows | ForEach-Object { [double]$_.gpu_ms } | Sort-Object)
        [pscustomobject]@{phase=$phase; height=$Height; frames=$t.Count;
            median=$t[[int][Math]::Floor($t.Count*.5)]; p95=$t[[int][Math]::Ceiling($t.Count*.95)-1]
            p99=$t[[int][Math]::Ceiling($t.Count*.99)-1]; worst=$t[-1]
            gpuMedian=$g[[int][Math]::Floor($g.Count*.5)]}
    }
    $stats | Export-Csv "$out/summary.csv" -NoTypeInformation
    $stats | Format-Table
}

if ($CheckRemesh) {
    $reuse=@(Import-Csv "$out/reuse.csv")
    $partial=@($reuse | Where-Object { $_.path -eq 'partial' -and [int]$_.reused -gt 0 })
    $exact=@($reuse | Where-Object path -eq exact)
    if (!$partial.Count -or !$exact.Count -or ($reuse | Where-Object {
        [int]$_.errors -or [int]$_.reused -gt [int]$_.coarse -or [long]$_.cache_bytes -gt 192MB
    })) { throw "Missing reuse coverage or incorrect cached vertices in $out" }
    $scores=($partial | Measure-Object scores_reused -Sum).Sum
    $flips=($reuse | Measure-Object flips_reused -Sum).Sum
    $splits=($reuse | Measure-Object projected -Sum).Sum
    if (!$scores -or !$flips -or !$splits -or ($reuse | Where-Object {
        [int]$_.score_errors -or [int]$_.projection_errors -or [int]$_.flip_errors -or
        [int]$_.scores_reused -gt [int]$_.first_edges -or [int]$_.projected -gt [int]$_.projection_candidates -or
        [int]$_.flips_reused -gt [int]$_.flip_candidates
    })) { throw "Missing refinement coverage or incorrect edge results in $out" }
    "Verified $scores reused edge scores, $splits split projections and $flips skipped flip evaluations"
    $checked=($partial | Measure-Object -Property reused -Sum).Sum
    "Validated $checked coarse vertices across $($partial.Count) chunks and observed $($exact.Count) exact hits"
}

if ($CheckTransfer -or $HostMesh) {
    $transfers=@(Import-Csv "$out/transfer.csv")
    if (!$transfers) { throw "No terrain transfers in $out" }
    $last=@{}
    foreach ($row in $transfers) {
        if ([int]$row.status -ne 0) { throw "Transfer failed in $out with status $($row.status)" }
        if ($HostMesh) {
            if ([int]$row.bytes -ne 0) { throw "Unexpected GPU path in $out" }
            continue
        }
        if ([int]$row.mask -ne 0) {
            if ([long]$row.validation_bytes -le 0 -or [long]$row.bytes -le 0 -or [int]$row.slot -notin 0,1,2,3,4 -or
                ([long]$row.fence % 2) -ne 1) { throw "Invalid GPU transfer in $out" }
            $last[$row.slot]=[long]$row.fence
        }
    }
    if ($CheckTransfer -and ($last.Count -lt 3 -or !($transfers | Where-Object {[int]$_.generated_mask -ne 0}) -or
        ($transfers | Where-Object {[int]$_.host_mesh_bytes -gt 0}) -or
        !($transfers | Where-Object {[int]$_.mask -ne [int]$_.generated_mask}) -or
        !($transfers | Where-Object {[int]$_.fence -gt 1}))) { throw "Incomplete GPU coverage in $out" }
}

param([ValidateSet('Development','Shipping')][string]$Configuration='Development',
      [switch]$CompareModes,[switch]$TreeProbe,[switch]$Matrix,[switch]$Diagnostics,[switch]$Buffers,[string]$Extra='')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$archive=$Configuration
$exe="$root/Saved/Packages/$archive/Windows/SdfCraft.exe"
if (!(Test-Path $exe)) { throw "Package $archive first" }
$base=(New-Item -ItemType Directory "$root/Saved/Lighting/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $base
$cases=[ordered]@{ Cascades='' }
if ($CompareModes) {
    if ($Matrix -or $Diagnostics -or $Buffers -or $Extra -match '-Sdf(Software|Raster)') {
        throw 'CompareModes runs its own three presets'
    }
    $TreeProbe=$true
    $cases=[ordered]@{Hardware=''; Software='-SdfSoftware'; Raster='-SdfRaster'}
}
if ($Matrix) {
    $cases.NoTrees='-SdfNoTreeShadows'
    $cases.NoClouds='-SdfNoCloudShadows'
    $cases.Virtual='-ExecCmds="r.Shadow.Virtual.Enable 1"'
    $cases.NoAO='-ExecCmds="r.AmbientOcclusionLevels 0"'
}
if ($Diagnostics) {
    $cases=[ordered]@{}
    $gi='-ExecCmds="r.DynamicGlobalIlluminationMethod 1,r.ReflectionMethod 1'
    $cases.Lumen=$gi+'"'
    $cases.LumenNoAO=$gi+',r.AmbientOcclusionLevels 0"'
    $cases.LumenScene=$gi+',r.Lumen.Visualize 3"'
    $cases.Reflections=$gi+',r.Lumen.Visualize 4"'
}
if ($Buffers) {
    $ue=if ($env:UE_ROOT) { $env:UE_ROOT } else { "$env:USERPROFILE/Epic Games/UE_5.9" }
    $exe="$ue/Engine/Binaries/Win64/UnrealEditor.exe"
    $cases=[ordered]@{}
    foreach ($target in 'SceneDepth','Velocity') {
        $cases[$target]="`"$root/SdfCraft.uproject`" -game -ExecCmds=`"ShowFlag.VisualizeBuffer 1,r.BufferVisualizationTarget $target`""
    }
}
if (($Matrix -or $Diagnostics -or $Buffers) -and $Configuration -ne 'Development') {
    throw 'Renderer overrides use the Development console.'
}
if ($TreeProbe -or $Diagnostics) { $Extra+=' -SdfTreeProbe' }
foreach ($name in $cases.Keys) {
    $out=(New-Item -ItemType Directory "$base/$name").FullName
    $flags="$($cases[$name]) -d3d12 -windowed -ResX=1280 -ResY=720 -NoVSync -nosplash -unattended -nosound -SdfLightTest=`"$out`" -abslog=`"$out/run.log`" $Extra"
    $process=Start-Process -FilePath $exe -ArgumentList $flags -PassThru -WindowStyle Hidden
    if ($CompareModes) {
        # The packaged launcher starts the actual game as a child process.
        $timer=[Diagnostics.Stopwatch]::StartNew()
        $samples=while (!$process.HasExited -and $timer.Elapsed.TotalSeconds -lt 150) {
            $game=Get-Process -Name "SdfCraft-Win64-$Configuration","SdfCraft" -ErrorAction SilentlyContinue |
                Where-Object { $_.Path -like "$root*\Binaries\Win64\*" -and $_.StartTime -ge $process.StartTime } |
                Sort-Object WorkingSet64 -Descending | Select-Object -First 1
            if ($game -and !$process.HasExited) {
                $gpu=Get-Counter "\GPU Process Memory(pid_$($game.Id)_*)\Dedicated Usage" -ErrorAction SilentlyContinue
                if ($gpu) {
                    [pscustomobject]@{ms=$timer.ElapsedMilliseconds; bytes=($gpu.CounterSamples.CookedValue | Measure-Object -Sum).Sum}
                }
            }
            Start-Sleep -Milliseconds 250
        }
        if ($samples) { $samples | Export-Csv "$out/gpu.csv" }
        if (!$process.HasExited) { throw "Lighting timed out PID $($process.Id)" }
    }
    if (!$process.WaitForExit(150000)) { throw "Lighting timed out PID $($process.Id)" }
    if ($process.ExitCode -ne 0) { throw "Lighting exited with $($process.ExitCode)" }
    $times=@(Import-Csv "$out/frames.csv" | Where-Object { [int]$_.step -ge 11 } | ForEach-Object { [double]$_.ms } | Sort-Object)
    if ($times.Count -lt 100) { throw "Incomplete frame trace" }
    [pscustomobject]@{Preset=$name; Frames=$times.Count; Median=$times[[int]($times.Count*.5)]; P95=$times[[int]($times.Count*.95)]}
    if ($CompareModes) {
        $report=Get-Content "$out/renderer.json" -Raw | ConvertFrom-Json
        if ($report.mode -ne $name) { throw "Expected $name but got $($report.mode)" }
        $edits=@(Import-Csv "$out/edits.csv" | Select-Object -First 16 | ForEach-Object { [double]$_.total_ms } | Sort-Object)
        if ($edits.Count -lt 16) { throw "Incomplete edit trace in $out" }
        $peak=if ($samples) { [math]::Round(($samples.bytes | Measure-Object -Maximum).Maximum/1MB,1) }
        $summary=[ordered]@{mode=$name; readyMs=$report.readyMs; terrainProxiesSubmitted=$report.terrainProxiesSubmitted
            medianMs=$times[[int]($times.Count*.5)]; p95Ms=$times[[int]($times.Count*.95)]
            editMedianMs=($edits[7]+$edits[8])/2; samplePeakMiB=$peak}
        $summary | ConvertTo-Json | Set-Content "$out/summary.json"
        Write-Output ($summary | ConvertTo-Json -Compress)
    }
    if ($Buffers -and !(Select-String -Path "$out/run.log" -Pattern "r.BufferVisualizationTarget =" -Quiet)) { throw "Buffer override unavailable" }
    if ((Get-Content "$out/result.txt") -ne 'pass') { throw "Light check failed in $out" }
    foreach ($label in 'Noon','Dusk','Midnight','Tunnel','Wall','Pair','Removed','Restored','Cut','Undo') {
        if ((Get-Item "$out/$label.png").Length -lt 1000) { throw "Missing $label" }
    }
    if ($TreeProbe -or $Diagnostics) {
        foreach ($label in 'Tree','TreeMined','TreeUndo') {
            if ((Get-Item "$out/$label.png").Length -lt 1000) { throw "Missing $label" }
            Get-Content "$out/$label.txt"
        }
    }
    if ($name -in 'LumenScene','Reflections') {
        $mode=if ($name -eq 'LumenScene') { 3 } else { 4 }
        if (!(Select-String -Path "$out/run.log" -SimpleMatch -Pattern "r.Lumen.Visualize = `"$mode`"" -Quiet)) {
            throw "Missing Lumen visualization override in $out"
        }
        & "$PSScriptRoot/CheckLumen.ps1" -Directory $out -Trees
    }
}

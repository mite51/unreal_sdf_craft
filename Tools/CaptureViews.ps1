param([ValidateSet('Development','Shipping','Editor')][string]$Configuration='Development',[switch]$WaterProbe,[switch]$WaterTiming,
      [switch]$SurfaceProbe,[switch]$DetailProbe,[switch]$MoonProbe,[switch]$FXAA)
$ErrorActionPreference='Stop'
if ($MoonProbe -and ($DetailProbe -or $SurfaceProbe -or $WaterProbe -or $WaterTiming)) { throw 'Run the moon probe separately' }
if ($DetailProbe -and ($SurfaceProbe -or $WaterProbe -or $WaterTiming)) { throw 'Run the detail probe separately' }
if ($SurfaceProbe -and ($WaterProbe -or $WaterTiming)) { throw 'Run the surface and basin probes separately' }
if ($FXAA -and (!$SurfaceProbe -or $Configuration -ne 'Development')) { throw 'FXAA comparison requires the Development surface probe' }
$root=Split-Path $PSScriptRoot
$exe="$root/Saved/Packages/$Configuration/Windows/SdfCraft.exe"
$out=(New-Item -ItemType Directory "$root/Saved/Views/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $out
$flags='-d3d12 -windowed -ResX=1280 -ResY=720 -NoVSync -nosplash -unattended -nosound -SdfMaxFPS=120'
if ($Configuration -eq 'Editor') {
    $ue=if ($env:UE_ROOT) { $env:UE_ROOT } else { "$env:USERPROFILE/Epic Games/UE_5.9" }
    $exe="$ue/Engine/Binaries/Win64/UnrealEditor.exe"
    $flags="`"$root/SdfCraft.uproject`" -game -abslog=`"$out/run.log`" $flags"
    if ($MoonProbe) {
        $plugin="$root/Plugins/SdfTerrain"
        $built=(Get-Item "$plugin/Binaries/Win64/UnrealEditor-SdfTerrain.dll").LastWriteTimeUtc
        foreach ($file in 'HillsideLight.cpp','TerrainStream.cpp') {
            if ((Get-Item "$plugin/Source/SdfTerrain/$file").LastWriteTimeUtc -gt $built) {
                throw "The editor plugin predates $file. Rebuild SdfCraftEditor before running the moon probe."
            }
        }
    }
}
$flags += " -SdfViews=`"$out`""
if ($WaterTiming) {
    $WaterProbe=$true
    $flags=$flags.Replace('-SdfMaxFPS=120','-SdfWaterTiming')
}
if ($WaterProbe) { $flags+=' -SdfWaterProbe' }
if ($SurfaceProbe) { $flags+=' -SdfSurfaceProbe' }
if ($DetailProbe) { $flags+=' -SdfDetailProbe' }
if ($MoonProbe) { $flags+=' -SdfMoonProbe' }
if ($FXAA) { $flags+=' -ExecCmds="r.AntiAliasingMethod 1"' }
$process=Start-Process -FilePath $exe -ArgumentList $flags -PassThru -WindowStyle Hidden
if (!$process.WaitForExit(150000)) { throw "Timed out waiting for views PID $($process.Id)" }
if ($process.ExitCode -ne 0) { throw "Capture exited with $($process.ExitCode)" }
if ($MoonProbe) {
    Add-Type -AssemblyName System.Drawing
    $brightness=@{}
    foreach ($time in '1730','1745','1800','1815','1817','1830','1845','1900','1910','1915','1930','2000','2200','0000','0500','0530','0545','0600','0615') {
        $frame=[System.Drawing.Bitmap]::new("$out/Valley$time.png")
        try {
            # Sample the hillside and buildings below the skyline, in display space.
            if ($frame.Width -ne 1280 -or $frame.Height -ne 720) { throw "Unexpected valley image size at $time" }
            $sum=0.0
            $count=0
            for ($y=280; $y -lt 677; $y+=8) {
                for ($x=60; $x -lt 1220; $x+=8) {
                    $p=$frame.GetPixel($x,$y)
                    $sum+=.2126*$p.R+.7152*$p.G+.0722*$p.B
                    $count++
                }
            }
            $brightness[$time]=$sum/$count
            [pscustomobject]@{Time=$time; MeanLuma=[Math]::Round($brightness[$time],2)}
        } finally { $frame.Dispose() }
    }
    if ($brightness['1910'] -le $brightness['1817']) {
        throw "The hillside darkened between 18:17 and 19:10 in $out"
    }
    if ($brightness['1930'] -le $brightness['1800'] -or $brightness['0500'] -le $brightness['0600']) {
        throw "Expected a brighter hillside under moonlight than at the horizon in $out"
    }
    return
}
if ($DetailProbe) {
    foreach ($shot in 'Sunset','Twilight','Night','BushNear','BushBack','Split','UnlitBank','LitBank','Torch') {
        if ((Get-Item "$out/$shot.png").Length -lt 1000) { throw "Missing view $shot" }
    }
    return
}
if ($SurfaceProbe) {
    $shots=@('Roots','Canopy','Underside','CastleSeam','CastleBelow','Slope','Ridge')
    $shots+=0..15 | ForEach-Object { 'Shadow{0:d2}' -f $_ }
    foreach ($shot in $shots) {
        if ((Get-Item "$out/$shot.png").Length -lt 1000) { throw "Missing view $shot" }
    }
    return
}
if ($WaterProbe) {
    Get-Content "$out/basins.csv"
    if ((Get-Content "$out/result.txt") -ne 'pass') { throw "Basin checks failed in $out" }
    $rows=Import-Csv "$out/basins.csv"
    if ($rows.Count -ne 12) { throw "Incomplete water sequence" }
    foreach ($row in $rows) {
        if ((Get-Item "$out/$($row.view).png").Length -lt 1000) { throw "Missing $($row.view)" }
    }
    & "$PSScriptRoot/CheckWater.ps1" -Directory $out
    if ($WaterTiming) {
        $frames=Import-Csv "$out/waterFrames.csv"
        foreach ($visible in 1,0) {
            $times=@($frames | Where-Object { [int]$_.visible -eq $visible } | ForEach-Object { [double]$_.ms } | Sort-Object)
            if ($times.Count -ne 360) { throw "Incomplete water timing trace" }
            [pscustomobject]@{WaterVisible=$visible; MedianMs=($times[179]+$times[180])/2; P95Ms=$times[341]}
        }
    }
    return
}
foreach ($view in 'Workshop','Bridge','Tunnel','Cove','Watchtower','Procedural','Classic','Generated','Original','MI_Water','MI_Water2','MI_Water3','MI_Basin') {
    if ((Get-Item "$out/$view.png").Length -lt 1000) { throw "Missing view $view" }
}

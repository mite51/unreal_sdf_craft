param([ValidateSet('Development','Shipping')][string]$Configuration='Development',[switch]$WaterProbe,[switch]$WaterTiming)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$exe="$root/Saved/Packages/$Configuration/Windows/SdfCraft.exe"
$out=(New-Item -ItemType Directory "$root/Saved/Views/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $out
$flags='-d3d12 -windowed -ResX=1280 -ResY=720 -NoVSync -nosplash -unattended -nosound -SdfMaxFPS=120'
$flags += " -SdfViews=`"$out`""
if ($WaterTiming) {
    $WaterProbe=$true
    $flags=$flags.Replace('-SdfMaxFPS=120','-SdfWaterTiming')
}
if ($WaterProbe) { $flags+=' -SdfWaterProbe' }
$process=Start-Process -FilePath $exe -ArgumentList $flags -PassThru -WindowStyle Hidden
if (!$process.WaitForExit(150000)) { throw "Timed out waiting for views PID $($process.Id)" }
if ($process.ExitCode -ne 0) { throw "Capture exited with $($process.ExitCode)" }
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

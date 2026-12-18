param([ValidateSet('Editor','Development','Shipping')][string]$Configuration='Editor',
      [ValidateRange(1,4)][int]$Radius=2,[switch]$Raster,
      [ValidateRange(1,32)][float]$LODScale=5,[ValidateRange(0,23.999)][float]$Hour=12,
      [ValidateRange(10,160)][float]$GrassDistance=80,
      [ValidateRange(640,3840)][int]$Width=1280,[ValidateRange(480,2160)][int]$Height=720)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$out=(New-Item -ItemType Directory "$root/Saved/Grass/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
$exe="$root/Saved/Packages/$Configuration/Windows/SdfCraft.exe"
$flags="-d3d12 -windowed -ResX=$Width -ResY=$Height -NoVSync -nosplash -unattended -nosound -SdfRadius=$Radius"
if($Configuration -eq 'Editor') {
    $ue=if($env:UE_ROOT) { $env:UE_ROOT } else { "$env:USERPROFILE/Epic Games/UE_5.9" }
    $exe="$ue/Engine/Binaries/Win64/UnrealEditor.exe"
    $flags="`"$root/SdfCraft.uproject`" -game -ini:Engine:[DevOptions.Shaders]:bAllowAsynchronousShaderCompiling=False $flags"
}
if($Raster) { $flags+=' -SdfRaster' }
$flags+=" -SdfGrassProbe -SdfViews=`"$out`" -abslog=`"$out/run.log`""
$lodValue=$LODScale.ToString([Globalization.CultureInfo]::InvariantCulture)
$hourValue=$Hour.ToString([Globalization.CultureInfo]::InvariantCulture)
$distanceValue=$GrassDistance.ToString([Globalization.CultureInfo]::InvariantCulture)
$flags+=" -SdfGrassHour=$hourValue -ExecCmds=`"sdf.GrassLODScale $lodValue,sdf.GrassDistance $distanceValue`""
Write-Output $out
$process=Start-Process -FilePath $exe -ArgumentList $flags -PassThru -WindowStyle Hidden
$deadline=(Get-Date).AddMinutes(3)
while(!$process.WaitForExit(1000)) {
    if((Get-Date) -gt $deadline) { throw "Grass probe timed out, PID $($process.Id), log $out/run.log" }
}
if($process.ExitCode -ne 0) { throw "Grass probe exited with $($process.ExitCode), log $out/run.log" }
if((Get-Content "$out/result.txt") -ne 'pass') { throw "Grass mining/undo checks failed in $out" }
$rows=Import-Csv "$out/grass.csv"
if($rows.Count -ne 7) { throw 'Incomplete grass captures' }
foreach($row in $rows) {
    if((Get-Item "$out/$($row.view).png").Length -lt 1000) { throw "Missing capture $($row.view)" }
}
$rows | Format-Table

# Profile the same route separately. Development traces are excluded from Shipping timings.
[CmdletBinding()]
param([switch]$Raster,[switch]$Previous,[ValidateSet('Late','Cook','Early')][string]$Launch)
if($Launch -and $Previous){throw 'Use -Launch Late for a startup control with current materials'}
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$name=if($Raster){'Raster'}else{'Enhanced'}
if($Previous){$name+='Old'}
if($Launch){$name+="-Launch$Launch"}
$dir=(New-Item -ItemType Directory "$root/Saved/Performance/Trace-$name-$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $dir
$game="$root/Saved/Packages/Development/Windows/SdfCraft"
$exe="$game/Binaries/Win64/SdfCraft.exe"
$flags='-d3d12 -windowed -ForceRes -unattended -nosound -nosplash -NoVSync -ResX=2560 -ResY=1440 -SdfRoute -SdfLoops=1'
if($Raster){$flags+=' -SdfRaster'}
if($Launch){
    $flags+=' -SdfLaunchOnly -UserDir="'+$dir+'/Profile"'
    if($Launch -ne 'Early'){$flags+=' -SdfNoEarlyPSO'}
    if($Launch -eq 'Late'){$flags+=' -SdfNoLaunchCook'}
}
if($Previous){$flags+=' -SdfSharedMaterial -SdfDynamicTerrain -SdfDistanceOrder'}
$flags+=' -SdfEditTest="'+$dir+'" -trace=cpu,gpu,frame,bookmark,loadtime -tracefile="'+$dir+'/Replay.utrace"'
$flags|Set-Content "$dir/flags.txt"
Get-FileHash $exe,"$game/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll"|ForEach-Object {$_.Hash+'  '+(Split-Path $_.Path -Leaf)}|Set-Content "$dir/binaries.txt"
$p=Start-Process -FilePath $exe -ArgumentList $flags -WorkingDirectory $dir -WindowStyle Hidden -PassThru
if(!$p.WaitForExit(180000) -or $p.ExitCode -ne 0){throw "Development replay failed, PID $($p.Id)"}
& "$PSScriptRoot/TraceEdits.ps1" -Directory $dir -Route -Launch:([bool]$Launch)

# Two fresh game processes per slot. This is a correctness replay, separate from frame timing.
[CmdletBinding()]
param([ValidateSet('Development','Shipping')][string]$Configuration='Shipping',
      [ValidateRange(1,10)][int]$Runs=2)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$package="$root/Saved/Packages/$Configuration/Windows"
$exe="$package/SdfCraft.exe"
$binary=if ($Configuration -eq 'Shipping') {'SdfCraft-Win64-Shipping.exe'} else {'SdfCraft.exe'}
$game="$package/SdfCraft/Binaries/Win64/$binary"
$dll="$package/SdfCraft/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll"
if (!(Test-Path -LiteralPath $exe) -or !(Test-Path -LiteralPath $game) -or !(Test-Path -LiteralPath $dll)) {
    throw "Package $Configuration before running the journey"
}
$base=(New-Item -ItemType Directory "$root/Saved/Journey/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $base
Get-FileHash -LiteralPath $game,$dll | ForEach-Object { $_.Hash+'  '+(Split-Path -Leaf $_.Path) } |
    Set-Content "$base/binaries.txt"
for ($i=1;$i -le $Runs;$i++) {
    $slot="$base/Run$i"
    $save="$slot/Create/forest-v4.sdf"
    foreach ($phase in 'Create','Reload') {
        $dir=(New-Item -ItemType Directory "$slot/$phase").FullName
        Write-Output $dir
        $flags="-SdfJourney -SdfEditTest=`"$dir`" -d3d12 -windowed -ForceRes -ResX=1280 -ResY=720 -NoVSync -nosplash -unattended -nosound"
        if ($phase -eq 'Reload') { $flags+=' -SdfJourneyReload' }
        if ($Configuration -eq 'Development') { $flags+=' -abslog="'+$dir+'/run.log"' }
        $proc=Start-Process -FilePath $exe -ArgumentList $flags -PassThru -WindowStyle Hidden
        $finished=$proc.WaitForExit(150000)
        $log=if (Test-Path "$dir/result.txt") { Get-Content "$dir/result.txt" -Tail 4 }
        elseif (Test-Path "$dir/journey.log") { Get-Content "$dir/journey.log" -Tail 4 }
        else { 'No journey log' }
        if (!$finished -or $proc.ExitCode -ne 0 -or @($log)[-1] -ne 'PASS') {
            throw "Run $i $phase failed (pid $($proc.Id), finished $finished, exit $($proc.ExitCode)). $log"
        }
        $hash=(Get-FileHash -LiteralPath $save).Hash
        if ($phase -eq 'Create') { $original=$hash }
        elseif ($original -ne $hash) { throw "Run $i rewrote the saved slot during reload" }
    }
}
& "$PSScriptRoot/CompareJourneyViews.ps1" -Directory $base
python "$PSScriptRoot/Parity/journey.py" $base $Runs
if ($LASTEXITCODE) { throw "Journey verification failed in $base" }

[CmdletBinding()]
param([ValidateSet('Development','Shipping','Editor')][string]$Configuration='Development',
      [ValidateRange(0,20)][int[]]$Radii=@(1,2,4),
      [ValidateRange(30,3600)][int]$TimeoutSeconds=300,
      [switch]$Raster,[switch]$Software,[switch]$Live)
$ErrorActionPreference='Stop'
if($Raster -and $Software){throw 'Select one lighting mode'}
$root=Split-Path $PSScriptRoot
$exe="$root/Saved/Packages/$Configuration/Windows/SdfCraft.exe"
if($Configuration -eq 'Editor'){
    $ue=if($env:UE_ROOT){$env:UE_ROOT}else{"$env:USERPROFILE/Epic Games/UE_5.9"}
    $exe="$ue/Engine/Binaries/Win64/UnrealEditor.exe"
}
if($Live){$Radii=@(1)}
if(!(Test-Path $exe)){throw "Package $Configuration first"}
$base=(New-Item -ItemType Directory "$root/Saved/Distance/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
$summaries=@()
foreach($radius in $Radii){
    $out=(New-Item -ItemType Directory "$base/Radius$radius").FullName
    $flags="-d3d12 -windowed -ResX=1280 -ResY=720 -NoVSync -nosplash -unattended -nosound -SdfFreeze -SdfRadius=$radius -SdfDistanceCapture=""$out"""
    if($Configuration -eq 'Editor'){$flags="""$root/SdfCraft.uproject"" -game $flags -abslog=""$out/run.log"""}
    if($Live){$flags+=' -SdfDistanceProbe'}
    Write-Output $out
    if($Raster){$flags+=' -SdfRaster'}
    if($Software){$flags+=' -SdfSoftware'}
    $process=Start-Process $exe -ArgumentList $flags -PassThru -WindowStyle Hidden
    if(!$process.WaitForExit($TimeoutSeconds*1000)){throw "Radius $radius timed out; process $($process.Id) may still be running. Stop it before another capture."}
    if($process.ExitCode -ne 0 -or !(Test-Path "$out/distance.csv")){throw "Radius $radius failed in $out"}
    $rows=@(Import-Csv "$out/distance.csv")
    $ready=@($rows | Where-Object ready -eq '1')
    $actual=[int]$rows[-1].radius
    if(!$Live -and $actual -ne $radius){
        throw "Requested radius $radius was reduced to $actual. Inspect memory headroom in $out/distance.csv."
    }
    if($Live){
        $sequence=@($ready | ForEach-Object { [int]$_.resident_tiles } | Get-Unique)
        if(($sequence -join ',') -ne '9,81,25,81'){throw "Unexpected live tile counts in $out"}
        foreach($name in 'Initial','Expanded','Overview','Moved','Reduced','Restored'){
            if(!(Test-Path "$out/$name.png")){throw "Missing $name.png in $out"}
        }
        # The sunlit grass in front of the workshop stays in the same place
        # across the resize. A wrapped lighting page turns this patch black.
        Add-Type -AssemblyName System.Drawing
        foreach($name in 'Initial','Expanded','Restored'){
            $image=[System.Drawing.Bitmap]::new("$out/$name.png")
            try {
                $green=0
                for($y=610;$y -lt 690;$y+=4){
                    for($x=780;$x -lt 1100;$x+=4){
                        $pixel=$image.GetPixel($x,$y)
                        if($pixel.G -gt 45 -and $pixel.G -gt $pixel.R){$green++}
                    }
                }
                if($green -lt 800){throw "Missing lit grass in $out/$name.png"}
            } finally { $image.Dispose() }
        }
        Write-Output "Live radius check passed ($sequence)"
        return
    }
    if($ready.Count -lt 720 -or [int]$ready[-1].resident_tiles -ne (2*$radius+1)*(2*$radius+1)){throw "Incomplete radius $radius capture"}
    # Discard 120 ready frames, then summarize 600 steady frames.
    $steady=@($ready | Select-Object -Last 600)
    $sorted=@($steady | ForEach-Object {[double]$_.frame_ms} | Sort-Object)
    $summaries += [pscustomobject]@{
        radius=$radius; tiles=(2*$radius+1)*(2*$radius+1); width_m=(2*$radius+1)*64
        ready_ms=[double]$ready[0].elapsed_ms
        median_ms=($sorted[299]+$sorted[300])/2; p95_ms=$sorted[569]; p99_ms=$sorted[593]
        worst_ms=($rows | ForEach-Object {[double]$_.frame_ms} | Measure-Object -Maximum).Maximum
        peak_process_mib=($rows | ForEach-Object {[double]$_.process_mib} | Measure-Object -Maximum).Maximum
        peak_commit_mib=($rows | ForEach-Object {[double]$_.process_commit_mib} | Measure-Object -Maximum).Maximum
        min_free_commit_mib=($rows | ForEach-Object {[double]$_.free_commit_mib} | Measure-Object -Minimum).Minimum
        peak_gpu_mib=($rows | ForEach-Object {[double]$_.gpu_used_mib} | Measure-Object -Maximum).Maximum
        trees=[int]$steady[-1].trees
    }
}
$summaries | Export-Csv "$base/summary.csv" -NoTypeInformation
$summaries | Format-Table
Write-Output $base

[CmdletBinding()]
param([ValidateSet('Development','Shipping')][string]$Configuration='Development',
      [ValidateRange(1,20)][int]$Radius=4,
      [ValidateRange(8,20)][int]$DetailRadius=8,
      [ValidateSet(720,1440,2160)][int]$Height=720,
      [ValidateRange(0,1024)][int[]]$Cards=@(300,128,0),
      [ValidateRange(1,10)][int]$Rounds=1,
      [ValidateRange(0,24)][double]$Hour=12,
      [switch]$Views,[switch]$Trace,[switch]$Software,[switch]$Raster,[switch]$SimulationProbe,
      [switch]$Overlooks,[switch]$FullBranches,[switch]$ResizeDetail)
$ErrorActionPreference='Stop'
if($Trace -and ($Views -or $Configuration -ne 'Development')){throw 'Trace a Development timing run separately'}
if($Software -and $Raster){throw 'Choose one renderer'}
if($SimulationProbe -and $Radius -lt 6){throw 'Use radius 6 or higher so the remote site and both sides of the seam stay visible during the teleport checks'}
if(($Views -or $Overlooks) -and $Height -ne 720){throw 'Use 720p for the matched screenshots'}
if($Overlooks -and ($Trace -or $Views -or $SimulationProbe)){throw 'Overlooks use a separate fixed-camera route'}
if($ResizeDetail -and (!$Overlooks -or $Radius -le $DetailRadius+2)){throw 'ResizeDetail needs Overlooks and at least three outer rings'}
$root=Split-Path $PSScriptRoot
$game="$root/Saved/Packages/$Configuration/Windows/SdfCraft"
$binary=if($Configuration -eq 'Shipping'){'SdfCraft-Win64-Shipping.exe'}else{'SdfCraft.exe'}
$exe="$game/Binaries/Win64/$binary"
$base=(New-Item -ItemType Directory "$root/Saved/Flight/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $base
Get-FileHash $exe,"$game/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll" | ForEach-Object {
    $_.Hash+'  '+(Split-Path $_.Path -Leaf)
} | Set-Content "$base/binaries.txt"
$width=[int]($Height*16/9)
for($round=1;$round -le $Rounds;$round++){
    $order=$Cards.Clone()
    if($round%2 -eq 0){[array]::Reverse($order)}
    foreach($limit in $order){
        $name=if($limit){"Cards$limit"}else{'Project'}
        $dir=(New-Item -ItemType Directory "$base/$name-$round").FullName
        $flags="-d3d12 -windowed -ForceRes -NoVSync -nosplash -unattended -nosound -ResX=$width -ResY=$Height -SdfFreeze -SdfHour=$Hour -SdfRadius=$Radius -SdfFlight -SdfDistanceCapture=`"$dir`" -UserDir=`"$dir/Profile`" -abslog=`"$dir/run.log`""
        $flags+=" -SdfDetailRadius=$DetailRadius"
        if($limit){$flags+=" -SdfFlightCards=$limit"}
        if($Views){$flags+=' -SdfFlightViews'}
        if($Overlooks){$flags+=' -SdfHorizonViews'}
        if($ResizeDetail){$flags+=' -SdfResizeDetail'}
        if($FullBranches){$flags+=' -SdfFullBranches'}
        if($SimulationProbe){$flags+=' -SdfSimulationProbe'}
        if($Trace){$flags+=" -trace=cpu,gpu,frame,bookmark -tracefile=`"$dir/Replay.utrace`""}
        if($Software){$flags+=' -SdfSoftware'}
        if($Raster){$flags+=' -SdfRaster'}
        $flags | Set-Content "$dir/flags.txt"
        Write-Output $dir
        $p=Start-Process -FilePath $exe -ArgumentList $flags -WorkingDirectory $dir -WindowStyle Hidden -PassThru
        if(!$p.WaitForExit(150000)){throw "Timed out, check PID $($p.Id) in $dir"}
        if($p.ExitCode -ne 0){throw "Flight failed in $dir"}
        if($Configuration -eq 'Development'){
            $log=Get-Content -LiteralPath "$dir/run.log" -Raw
            if($log -match 'Ensure condition failed|Terrain radius reduced|Dynamic ray tracing instance skipped'){
                throw "Renderer diagnostic or radius reduction in $dir/run.log"
            }
            if($log -notmatch 'Terrain light peak (\d+) bricks' -or [int]$Matches[1] -gt 400){
                throw "Missing or oversized cave light window in $dir/run.log"
            }
        }
        $rows=Import-Csv "$dir/flight.csv"
        $sample=(Import-Csv "$dir/simulation.csv")[-1]
        $terrain=(Import-Csv "$dir/horizon.csv")[-1]
        if([int]$terrain.invalid -ne 0 -or [int]$terrain.detail -ne [Math]::Min($DetailRadius,$Radius) -or
            ($Radius -gt $DetailRadius+2 -and [int]$terrain.coarse -eq 0)){
            throw "Invalid detail transitions in $dir"
        }
        if($sample.stage -ne 'finish' -or [int]$sample.missed_ground -ne 0 -or
           [int]$sample.simulated -ne (2*[Math]::Min(3,$Radius)+1)*(2*[Math]::Min(3,$Radius)+1)){
            throw "Invalid collision window in $dir"
        }
        if($SimulationProbe){
            if((Import-Csv "$dir/probe.csv").Count -ne 13){throw "Incomplete simulation checks in $dir"}
            $rows=$rows | Where-Object phase -ne 'probe'
        }
        $last=$rows[-1]
        if([int]$last.radius -ne $Radius -or [int]$last.resident -ne (2*$Radius+1)*(2*$Radius+1) -or
           $last.ready -ne '1' -or ($limit -and [int]$last.cards -ne $limit) -or
           (!$Overlooks -and ($last.phase -ne 'landed' -or [double]$last.x -gt -1 -or
           [int]$last.committed -le [int]$last.resident))){
            throw "Invalid budget, landing or residency in $dir"
        }
        if($Views -or $Overlooks){
            . "$PSScriptRoot/ReadReplayImage.ps1"
            $shots=if($Overlooks){0..3 | ForEach-Object {"Overlook$_"}}else{
                (@(1..31 | ForEach-Object {$_*30}) + @(338,608,819,827)) | ForEach-Object {"Flight$($_.ToString('0000'))"}
            }
            foreach($shot in $shots){
                $pixels=Read-ReplayImage "$dir/$shot.png"
                $min=765
                $max=0
                for($i=0; $i -lt $pixels.Length; $i+=4*509){
                    $value=[int]$pixels[$i]+$pixels[$i+1]+$pixels[$i+2]
                    $min=[Math]::Min($min,$value)
                    $max=[Math]::Max($max,$value)
                }
                if($max-$min -lt 12){throw "Blank view $shot in $dir"}
            }
        }
    }
}
if($Views -and $Cards -contains 300 -and $Cards.Count*$Rounds -gt 1){
    & "$PSScriptRoot/CompareStreamingViews.ps1" -Directory $base -Flight
}
if(!$Views -and !$Overlooks){
    python "$PSScriptRoot/SummarizeFlight.py" $base
    if($LASTEXITCODE){throw 'Invalid flight measurements'}
}

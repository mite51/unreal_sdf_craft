# Compare the recorded journey from the same eye, target and vertical FOV.
param([string]$Source=(Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'minecraft_sdf'),
      [string]$Slot="$PSScriptRoot/Parity/fixtures/workshop-v4.sdf")
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$exe=(Get-Item "$Source/build/Release/minecraft_sdf.exe").FullName
$base=(New-Item -ItemType Directory "$root/Saved/WorkshopSource/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $base
Copy-Item -LiteralPath $Slot -Destination "$base/forest-v4.sdf"
Get-FileHash -LiteralPath $exe,"$base/forest-v4.sdf"|ForEach-Object {$_.Hash+'  '+(Split-Path $_.Path -Leaf)}|Set-Content "$base/binaries.txt"
$views=[ordered]@{
    Workshop=@(22.2,57.4,-288,16,53.3,-300)
    Bridge=@(2,55,-311,-6,51.5,-324.8)
    Tunnel=@(11,51.4,-303.4,11.5,51.5,-297)
    Watchtower=@(4.5,59.5,-311.5,-10,55.5,-331)
    Cove=@(-40,51,-214,-43,45,-227)
    DryTunnel=@(-39.5,42.1,-215,-35.65,42.15,-215)
    Procedural=@(22.2,57.4,-288,16,53.3,-300)
    Classic=@(22.2,57.4,-288,16,53.3,-300)
    Generated=@(22.2,57.4,-288,16,53.3,-300)
}
foreach($name in $views.Keys){
    $x,$y,$z,$u,$v,$w=$views[$name]
    $a=$u-$x
    $b=$v-$y
    $c=$w-$z
    $yaw=[Math]::Atan2($a,-$c)*180/[Math]::PI
    $pitch=[Math]::Atan2($b,[Math]::Sqrt($a*$a+$c*$c))*180/[Math]::PI
    $pack=switch($name){Procedural{0}Classic{1}Generated{3}default{2}}
    $flags="--world ""$base/forest-v4.sdf"" --radius 8 --prefab-trees --pos $x $y $z --yaw $yaw --pitch $pitch --smoke 36 --materials $pack --screenshot ""$base/$name.png"""
    $flags.Replace($base,'.')|Add-Content "$base/commands.txt"
    $p=Start-Process -FilePath $exe -WorkingDirectory $base -ArgumentList $flags -WindowStyle Hidden -PassThru -RedirectStandardOutput "$base/$name.log" -RedirectStandardError "$base/$name.err"
    if(!$p.WaitForExit(90000) -or $p.ExitCode -ne 0 -or !(Test-Path "$base/$name.png") -or
        (Select-String -Path "$base/$name.err" -Pattern 'Unable to read' -Quiet)){
        Get-Content "$base/$name.err" -Tail 6
        throw "Reference capture failed for $name"
    }
    Write-Output $name
}
if((Get-FileHash $Slot).Hash -ne (Get-FileHash "$base/forest-v4.sdf").Hash){throw 'Source changed the test slot'}

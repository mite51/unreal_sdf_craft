# Fixed 1280x720 workshop camera. The cut removes the pier between door and window.
param([Parameter(Mandatory)][string]$Directory,[switch]$Trees)
$ErrorActionPreference='Stop'
$Directory=(Resolve-Path -LiteralPath $Directory).Path
Add-Type -AssemblyName System.Drawing
function Measure-WorkshopPier([string]$Label) {
    $image=[System.Drawing.Bitmap]::new((Join-Path $Directory "$Label.png"))
    try {
        if ($image.Width -ne 1280 -or $image.Height -ne 720) { throw "Unexpected size in $Directory" }
        $total=0.0
        for ($y=420;$y -lt 480;$y+=2) {
            for ($x=573;$x -lt 603;$x+=2) {
                $p=$image.GetPixel($x,$y)
                $total+=($p.R*0.21+$p.G*0.72+$p.B*0.07)
            }
        }
        [math]::Round($total/450,2)
    } finally { $image.Dispose() }
}
$before=Measure-WorkshopPier Noon
$cut=Measure-WorkshopPier Cut
$undo=Measure-WorkshopPier Undo
Write-Output "Workshop pier luma in $Directory  $before -> $cut -> $undo"
if ($before -lt 40 -or $cut -gt .65*$before -or [math]::Abs($undo-$before) -gt .3*$before) {
    throw "Missing or stale workshop surface cache in $Directory"
}

if ($Trees) {
    # The gold crown and tall sapling project against unobstructed blue sky.
    # Test both silhouettes in the Lumen diagnostic views.
    $image=[System.Drawing.Bitmap]::new((Join-Path $Directory 'Noon.png'))
    try {
        $gold=0
        $green=0
        for ($y=135;$y -lt 175;$y+=2) {
            for ($x=0;$x -lt 24;$x+=2) {
                $a=$image.GetPixel(130+$x,$y)
                $b=$image.GetPixel(325+$x,$y)
                if ($a.R -gt $a.B+15) { $gold++ }
                if ($b.G -gt $b.B+15) { $green++ }
            }
        }
        # Near-black bands on the sunlit cliff indicate missing surface cache samples.
        $black=0
        for ($x=840;$x -lt 1260;$x+=2) {
            for ($y=4;$y -lt 200;$y+=2) {
                $c=$image.GetPixel($x,$y)
                if (($c.R+$c.G+$c.B) -lt 30) { $black++ }
            }
        }
        Write-Output "Cliff near-black samples $black/20580"
        if ($black -gt 205) { throw "Cliff surface cache coverage below 99% in $Directory" }
        Write-Output "Forest coverage $gold/240 gold, $green/240 green"
        if ($gold -lt 60 -or $green -lt 60) { throw "Missing tree coverage in $Directory" }
    } finally { $image.Dispose() }
}

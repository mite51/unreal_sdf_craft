param([Parameter(Mandatory)][string]$Before, [Parameter(Mandatory)][string]$After)
$ErrorActionPreference='Stop'
$a=Import-Csv "$Before/tiles.csv"
$b=Import-Csv "$After/tiles.csv"
if ($a.Count -ne 12 -or $b.Count -ne $a.Count) { throw 'Expected two full 12-tile traces' }
for ($i=0;$i -lt $a.Count;$i++) {
    foreach($key in 'tile_x','tile_z','generated','resident','vertices','tree_vertices','indices'){
        if ($a[$i].$key -ne $b[$i].$key) { throw "Mismatch on tile $i for $key" }
    }
}
Add-Type -AssemblyName System.Drawing
$old=[Drawing.Bitmap]::FromFile((Resolve-Path "$Before/Hillside.png").Path)
$new=[Drawing.Bitmap]::FromFile((Resolve-Path "$After/Hillside.png").Path)
try {
    if ($old.Size -ne $new.Size) { throw 'Resolution changed' }
    $errorSum=0L
    $large=0
    for ($y=0;$y -lt $old.Height;$y++) {
        for ($x=0;$x -lt $old.Width;$x++) {
            $p=$old.GetPixel($x,$y)
            $q=$new.GetPixel($x,$y)
            $delta=[Math]::Abs([int]$p.R-$q.R)+[Math]::Abs([int]$p.G-$q.G)+[Math]::Abs([int]$p.B-$q.B)
            $errorSum+=$delta
            if ($delta -gt 30) { $large++ }
        }
    }
    [pscustomobject]@{
        MatchingTileCounts=$a.Count
        MeanAbsoluteChannelDifference=$errorSum/(3.0*$old.Width*$old.Height)
        PixelsOverTenMeanLevels=$large
        TotalPixels=$old.Width*$old.Height
    }
} finally {
    $old.Dispose()
    $new.Dispose()
}

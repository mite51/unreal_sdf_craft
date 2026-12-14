# Check for motion in the water at the same frozen time and camera.
param([Parameter(Mandatory)][string]$Directory)
$ErrorActionPreference='Stop'
$Directory=(Resolve-Path -LiteralPath $Directory).Path
Add-Type -AssemblyName System.Drawing
function Measure-CoveMotion([string]$First,[string]$Second) {
    $a=[System.Drawing.Bitmap]::new("$Directory/$First.png")
    $b=[System.Drawing.Bitmap]::new("$Directory/$Second.png")
    try {
        $count=0
        $sum=0
        $changed=0
        for ($y=370;$y -lt 670;$y+=5) {
            for ($x=320;$x -lt 910;$x+=5) {
                $p=$a.GetPixel($x,$y)
                $q=$b.GetPixel($x,$y)
                $diff=[Math]::Abs($p.R-$q.R)+[Math]::Abs($p.G-$q.G)+[Math]::Abs($p.B-$q.B)
                $sum+=$diff
                if ($diff -gt 9) { $changed++ }
                $count++
            }
        }
        [pscustomobject]@{pose=$First; meanChannelDelta=[math]::Round($sum/(3*$count),3)
            changed=$changed; samples=$count}
    } finally { $a.Dispose(); $b.Dispose() }
}
$results=@((Measure-CoveMotion Cove Ripples),(Measure-CoveMotion Dusk DuskLater))
$results | ConvertTo-Json | Set-Content "$Directory/motion.json"
$results
foreach ($row in $results) {
    if ($row.changed -lt $row.samples*.01) { throw "Little or no visible water motion at $($row.pose)" }
}

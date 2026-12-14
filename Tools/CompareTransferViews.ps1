# Compare the fixed camera after returning from the replay.
param([Parameter(Mandatory)][string]$Directory)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
$root=Split-Path $PSScriptRoot
$rows=Import-Csv "$Directory/results.csv"
if ($rows.Count -ne 4) { throw 'Expected four completed replays' }
function Measure-WorkshopDifference($first,$second) {
    $a=[Drawing.Bitmap]::new("$root/Saved/EditTests/$($first.folder)/Workshop.png")
    $b=[Drawing.Bitmap]::new("$root/Saved/EditTests/$($second.folder)/Workshop.png")
    try {
        if ($a.Size -ne $b.Size) { throw 'Output size mismatch' }
        $total=0L
        $large=0
        $count=0
        for($y=0;$y -lt $a.Height;$y+=5) {
            for($x=0;$x -lt $a.Width;$x+=5) {
                $p=$a.GetPixel($x,$y)
                $q=$b.GetPixel($x,$y)
                $diff=[Math]::Abs([int]$p.R-$q.R)+[Math]::Abs([int]$p.G-$q.G)+[Math]::Abs([int]$p.B-$q.B)
                $total+=$diff
                if ($diff -gt 30) { $large++ }
                $count++
            }
        }
        [pscustomobject]@{from=$first.mode; to=$second.mode; samples=$count; meanAbsoluteChannelDelta=$total/(3.0*$count); pixelsOverTen=$large}
    } finally { $a.Dispose(); $b.Dispose() }
}
$results=@(
    Measure-WorkshopDifference $rows[0] $rows[3]
    Measure-WorkshopDifference $rows[1] $rows[2]
    Measure-WorkshopDifference $rows[0] $rows[1]
    Measure-WorkshopDifference $rows[3] $rows[2]
)
$results | Export-Csv "$Directory/images.csv"
$results

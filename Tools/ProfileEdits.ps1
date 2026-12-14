# Profile the Development workshop. Complete all timing runs before starting Insights exports.
[CmdletBinding()]
param([ValidateSet('Occlusion')][string]$Comparison='Occlusion',
      [ValidateRange(1,8)][int]$Rounds=2,[string]$EngineRoot=$env:UE_ROOT,[switch]$TileQueries)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$base=(New-Item -ItemType Directory "$root/Saved/Insights/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $base
$game="$root/Saved/Packages/Development/Windows/SdfCraft"
$paths=@("$game/Binaries/Win64/SdfCraft.exe","$game/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll")
Get-FileHash -LiteralPath $paths | ForEach-Object { $_.Hash+'  '+(Split-Path -Leaf $_.Path) } | Set-Content "$base/binaries.txt"
foreach ($trace in $true,$false) {
    for ($i=1;$i -le $Rounds;$i++) {
        $order=@('One','Two')
        if ($i%2 -eq 0) { [array]::Reverse($order) }
        foreach ($mode in $order) {
            $frames=if ($mode -eq 'One') {1} else {2}
            $label=if ($trace) { $mode } else { $mode+'Bare' }
            $name=$label+$i
            Write-Output $name
            & "$PSScriptRoot/TestEdits.ps1" -Replay -Configuration Development -Height 1440 -Insights:$trace -OcclusionFrames $frames -TileQueries:$TileQueries *> "$base/$name.log"
            $dir=Get-Content "$base/$name.log" -First 1
            [PSCustomObject]@{run=$name;mode=$label;directory=$dir} |
                Export-Csv -NoTypeInformation -Append -LiteralPath "$base/captures.csv"
        }
    }
}
foreach ($run in Import-Csv -LiteralPath "$base/captures.csv") {
    if ($run.mode -notlike '*Bare') {
        & "$PSScriptRoot/TraceEdits.ps1" -Directory $run.directory -EngineRoot $EngineRoot
    }
}
python "$PSScriptRoot/Parity/insights_report.py" $base
if ($LASTEXITCODE) { throw "Insights report failed in $base" }
Get-Content "$base/results/summary.csv"

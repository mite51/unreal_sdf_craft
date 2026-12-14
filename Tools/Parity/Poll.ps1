param([Parameter(Mandatory)][string]$Directory)
$ErrorActionPreference='Stop'
$root=(Get-Item "$PSScriptRoot/../..").FullName
$base=(Get-Item $Directory).FullName
$work="$root/Intermediate/Parity"
& "$PSScriptRoot/build.cmd" poll
if ($LASTEXITCODE) {throw 'Polling control build failed'}
$out=(New-Item -ItemType Directory "$base/poll").FullName
$old=@{}
foreach ($k in 'ADAPTIVE_WORKERS','EDIT_PACING','INCREMENTAL','INCREMENTAL_REFINE','SOURCE_WAIT') {
    $old[$k]=[Environment]::GetEnvironmentVariable("SDF_$k")
}
try {
    $env:SDF_ADAPTIVE_WORKERS='2'
    $env:SDF_EDIT_PACING='0'
    $env:SDF_INCREMENTAL='1'
    $env:SDF_INCREMENTAL_REFINE='1'
    $rows=foreach ($i in 1..4) {
        $order=@('Sleep','Yield','Event')
        if ($i%2 -eq 0) {[array]::Reverse($order)}
        foreach ($label in $order) {
            $path="$out/$label$i.csv"
            # Event and Sleep share the same binary. Only the wait setting changes.
            $env:SDF_SOURCE_WAIT=if ($label -eq 'Event') {'1'} else {'0'}
            $variant=if ($label -eq 'Yield') {'Yield'} else {'Sleep'}
            & "$work/$variant/Native.exe" "$base/auditUE" $path
            if ($LASTEXITCODE) {throw "Polling replay failed $label$i"}
            $data=Import-Csv $path
            if ($data.Count -ne 14 -or $data[0].generated -ne 196) {throw 'Incomplete sampling'}
            [pscustomobject]@{mode=$label;run=$i;chunks=$data[0].generated;source_ms=$data[0].source_ms}
        }
    }
    $rows | Export-Csv "$out/poll.csv"
    $rows | Format-Table
} finally {
    foreach ($k in $old.Keys) {[Environment]::SetEnvironmentVariable("SDF_$k",$old[$k])}
}

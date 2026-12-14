param([Parameter(Mandatory)][string]$Directory)
$ErrorActionPreference='Stop'
$root=(Get-Item "$PSScriptRoot/../..").FullName
$work="$root/Intermediate/Parity"
$base=(Get-Item $Directory).FullName
$old=$env:SDF_AUDIT
try {
    foreach ($name in 'Native','Vulkan') {
        $out=(New-Item -ItemType Directory "$base/audit$name").FullName
        $env:SDF_AUDIT=$out
        & "$work/$name.exe" "$base/auditUE" "$out/times.csv" *> "$out/run.log"
        if ($LASTEXITCODE) {Get-Content "$out/run.log" -Tail 8; throw "$name failed"}
    }
} finally { $env:SDF_AUDIT=$old }
python "$PSScriptRoot/check.py" $base
if ($LASTEXITCODE) {throw 'Parity checks failed'}

param([Parameter(Mandatory)][string]$Directory)
$ErrorActionPreference='Stop'
$root=(Get-Item "$PSScriptRoot/../..").FullName
$exe="$root/Intermediate/Parity/Windows/SdfCraft.exe"
$out=(New-Item -ItemType Directory -Path $Directory).FullName
$previous=$env:SDF_AUDIT
$shrubs=$env:SDF_LEGACY_SHRUBS
try {
    $env:SDF_AUDIT=$out
    $env:SDF_LEGACY_SHRUBS='1'
    $flags='-d3d12 -windowed -ForceRes -ResX=2560 -ResY=1440 -NoVSync -nosplash -unattended -nosound -SdfReplay -SdfEditTest="'+$out+'"'
    $process=Start-Process -FilePath $exe -ArgumentList $flags -PassThru -WindowStyle Hidden
} finally {
    $env:SDF_AUDIT=$previous
    $env:SDF_LEGACY_SHRUBS=$shrubs
}
if (!$process.WaitForExit(120000) -or $process.ExitCode -ne 0) {throw "Capture failed in $out"}
if (!(Get-Content "$out/edit.json" -Raw | ConvertFrom-Json).pass -or (Get-Content "$out/actions.csv").Count -ne 14) {
    throw "Replay actions or landing did not validate in $out"
}
Get-Content "$out/actions.csv"

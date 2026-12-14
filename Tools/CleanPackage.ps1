# Export just source inputs, without reusing a project Intermediate, DLL or cooked data.
param([ValidateSet('Development','Shipping')][string]$Configuration='Shipping')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$dest=Join-Path $root "Intermediate/RC$(Get-Date -Format yyMMddHHmmss)"
New-Item -ItemType Directory -Path $dest | Out-Null
Write-Output $dest
$paths=git -C $root -c core.quotePath=false ls-files --cached --others --exclude-standard -- Config Content Native Plugins Source Tools SdfCraft.uproject
if ($LASTEXITCODE -ne 0 -or !$paths) { throw 'Unable to enumerate project source files' }
$manifest=foreach ($name in $paths) {
    $file=Join-Path $root $name
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { continue }
    $out=Join-Path $dest $name
    New-Item -ItemType Directory -Force -Path (Split-Path $out) | Out-Null
    Copy-Item -LiteralPath $file -Destination $out
    "$((Get-FileHash -LiteralPath $out).Hash)  $name"
}
$manifest | Set-Content "$dest/inputs.sha256"
& "$dest/Tools/Package.ps1" -Configuration $Configuration

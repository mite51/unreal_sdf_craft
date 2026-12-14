param([string]$EngineRoot=$env:UE_ROOT,
      [ValidateSet('Development','Shipping')][string]$Configuration='Development',
      [switch]$SkipNative,[switch]$LightingDiagnostics)
$ErrorActionPreference='Stop'
if (!$EngineRoot) { $EngineRoot="$env:USERPROFILE/Epic Games/UE_5.9" }
$batch="$EngineRoot/Engine/Build/BatchFiles"
$root=Split-Path $PSScriptRoot
$project="$root/SdfCraft.uproject"
$version=Get-Content "$EngineRoot/Engine/Build/Build.version" -Raw | ConvertFrom-Json
if ($version.MajorVersion -ne 5 -or $version.MinorVersion -ne 9) { throw 'Expected UE 5.9' }
if (!$SkipNative) { & "$PSScriptRoot/BuildNative.ps1" }
& "$batch/Build.bat" SdfCraftEditor Win64 Development "-Project=$project" -WaitMutex
if ($LASTEXITCODE) { throw 'Editor build failed' }
$archive=$Configuration
if ($LightingDiagnostics) {
    if ($Configuration -ne 'Development') { throw 'The lighting probe requires Development' }
    # Distance fields are now cooked for every build. Keep the old switch usable.
}
& "$batch/RunUAT.bat" BuildCookRun "-project=$project" -noP4 -platform=Win64 "-clientconfig=$Configuration" -build -cook -map=/Engine/Maps/Entry -stage -pak -archive "-archivedirectory=$root/Saved/Packages/$archive" -unattended -utf8output
if ($LASTEXITCODE) { throw 'Packaging failed' }

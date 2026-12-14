# Interactive streaming and render diagnostics, independent of frame benchmarks.
[CmdletBinding()]
param([ValidateSet('Development','Shipping')][string]$Configuration='Development',
      [ValidateSet('Stress','Motion','Release','Diagnostics','Buffers','All')][string]$Suite='All',
      [switch]$WithSource)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
if($Configuration -eq 'Shipping' -and $Suite -notin 'Stress','Motion','Release'){throw 'Choose Stress, Motion or Release for Shipping'}
if($WithSource -and $Suite -notin 'Motion','Release','All'){throw 'Source comparison requires Motion, Release or All'}
$package="$root/Saved/Packages/$Configuration/Windows"
$game="$package/SdfCraft.exe"
$ue=if($env:UE_ROOT){$env:UE_ROOT}else{"$env:USERPROFILE/Epic Games/UE_5.9"}
$base=(New-Item -ItemType Directory "$root/Saved/StreamingChecks/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $base
$cases=[ordered]@{}
if($Suite -in 'Stress','Release','All'){
    $cases.Direct='-SdfStress -SdfCheckTransfer -SdfCheckCook'
    $cases.Host='-SdfStress -SdfHostMesh'
    $cases.Recovery='-SdfStress'
}
if($Suite -in 'Motion','Release','All'){
    $cases.Match='-SdfMotion -SdfMatch'
    $cases.Hardware='-SdfMotion'
    $cases.Reference='-SdfMotion -SdfNoQueries'
    $cases.Software='-SdfMotion -SdfSoftware'
    $cases.Raster='-SdfMotion -SdfRaster'
}
if($Suite -in 'Diagnostics','All'){
    foreach($backend in 'Software','Hardware'){
        $option=if($backend -eq 'Software'){'-SdfSoftware'}else{''}
        $cases[$backend+'Scene']="-SdfMotion -SdfPass $option -ExecCmds=""r.Lumen.Visualize 3"""
        $cases[$backend+'Reflections']="-SdfMotion -SdfPass $option -ExecCmds=""r.Lumen.Visualize 4"""
    }
    $cases.NoShadows='-SdfMotion -SdfPass -ExecCmds="ShowFlag.DynamicShadows 0"'
    $cases.NoTrees='-SdfMotion -SdfPass -SdfNoTreeShadows'
}
if($Suite -in 'Buffers','All'){
    foreach($name in 'SceneDepth','Velocity'){
        $cases[$name]="-SdfMotion -SdfPass -ExecCmds=""ShowFlag.VisualizeBuffer 1,r.BufferVisualizationTarget $name"""
    }
}
if(!(Test-Path -LiteralPath $game)){throw "Package $Configuration first"}
$files=@(Get-ChildItem "$package/SdfCraft/Binaries/Win64/SdfCraft*.exe") + @(Get-Item "$package/SdfCraft/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll")
if($cases.Contains('Velocity')){$files+=Get-Item "$root/Plugins/SdfTerrain/Binaries/Win64/UnrealEditor-SdfTerrain.dll"}
$files|Get-FileHash|ForEach-Object {$_.Hash+'  '+(Split-Path $_.Path -Leaf)}|Set-Content "$base/binaries.txt"
foreach($name in $cases.Keys){
    Write-Output $name
    $out=(New-Item -ItemType Directory "$base/$name").FullName
    if($name -eq 'Match'){Copy-Item "$PSScriptRoot/Parity/fixtures/workshop-v4.sdf" "$out/forest-v4.sdf"}
    $exe=$game
    $flags=$cases[$name]
    if($name -in 'SceneDepth','Velocity'){
        $exe="$ue/Engine/Binaries/Win64/UnrealEditor.exe"
        $flags="""$root/SdfCraft.uproject"" -game $flags"
    }
    $flags+=" -SdfEditTest=""$out"" -d3d12 -windowed -ResX=1280 -ResY=720 -NoVSync -nosplash -unattended -nosound"
    if($Configuration -eq 'Development'){$flags+=" -abslog=""$out/run.log"""}
    $process=Start-Process -FilePath $exe -ArgumentList $flags -PassThru -WindowStyle Hidden
    if(!$process.WaitForExit(150000)){throw "Timeout for $name in $out, launcher $($process.Id)"}
    if($process.ExitCode -ne 0 -or !(Test-Path "$out/result.txt") -or (Get-Content "$out/result.txt" -Tail 1) -ne 'PASS'){
        if(Test-Path "$out/journey.log"){Get-Content "$out/journey.log" -Tail 6}
        throw "$name failed in $out, exit $($process.ExitCode)"
    }
}

if($WithSource){
    $record=@(& "$PSScriptRoot/CaptureWorkshopSource.ps1")
    Copy-Item -LiteralPath $record[0] -Destination "$base/Source" -Recurse
}
& "$PSScriptRoot/CompareStreamingViews.ps1" -Directory $base
$names=@($cases.Keys)
python "$PSScriptRoot/Parity/streaming.py" $base @names
if($LASTEXITCODE){throw "Streaming checks failed in $base"}

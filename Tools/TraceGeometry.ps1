# Development only. Export UE's GPU geometry manager scope separately from
# D3D12 CPU build submissions and the scene (TLAS) pass.
param([Parameter(Mandatory)][string]$Directory,[string]$EngineRoot=$env:UE_ROOT)
$ErrorActionPreference='Stop'
if (!$EngineRoot) { $EngineRoot="$env:USERPROFILE/Epic Games/UE_5.9" }
$dir=(Resolve-Path $Directory).Path
$exe="$EngineRoot/Engine/Binaries/Win64/UnrealInsights.exe"
if (!(Test-Path "$dir/Replay.utrace")) { throw 'Run TestEdits -Replay -Insights first' }
$timers='RayTracingGeometry,RayTracingScene,BuildAccelerationStructure_BottomLevel,D3D12::BuildRaytracingAccelerationStructure,FRayTracingGeometryManager::ProcessBuildRequests,Slate_FlushFontCache,FlushRenderingCommands,FEngineLoop::Tick'
$dest=$dir.Replace('\','/')+'/events.csv'
if ($dest.Contains(' ')) { $dest='\"'+$dest+'\"' }
$cmd="TimingInsights.ExportTimingEvents $dest -columns=ThreadId,ThreadName,TimerId,TimerName,StartTime,EndTime,Duration,Depth -timers=$timers"
$flags='-OpenTraceFile="'+$dir+'/Replay.utrace" -ABSLOG="'+$dir+'/analysis.log" -AutoQuit -NoUI -ExecOnAnalysisCompleteCmd="'+$cmd+'"'
$proc=Start-Process -FilePath $exe -ArgumentList $flags -WorkingDirectory $dir -WindowStyle Hidden -PassThru
if(!$proc.WaitForExit(120000) -or $proc.ExitCode -ne 0) { throw 'Insights analysis failed' }
& python "$PSScriptRoot/SummarizeGeometry.py" "$dir"
if ($LASTEXITCODE) { throw 'Incomplete or inconsistent trace' }
Import-Csv "$dir/geometry.csv" | Format-Table

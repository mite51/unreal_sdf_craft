# Run against an instrumented Development replay from TestEdits -Replay -Insights.
param([Parameter(Mandatory)][string]$Directory,[string]$EngineRoot=$env:UE_ROOT,[switch]$Route,[switch]$Launch)
$ErrorActionPreference='Stop'
if (!$EngineRoot) { $EngineRoot="$env:USERPROFILE/Epic Games/UE_5.9" }
$dir=(Resolve-Path -LiteralPath $Directory).Path
$exe="$EngineRoot/Engine/Binaries/Win64/UnrealInsights.exe"
if (!(Test-Path -LiteralPath "$dir/Replay.utrace")) { throw 'Missing Development Replay.utrace' }


function Export-EditTiming([string]$Name,[hashtable]$Reports) {
    $commands=foreach ($key in $Reports.Keys) {
        $dest=$dir.Replace('\','/')+"/$key.csv"
        'TimingInsights.ExportTimingEvents "'+$dest+'" -columns=ThreadId,ThreadName,TimerId,TimerName,StartTime,EndTime,Duration,Depth '+$Reports[$key]
    }
    $response="$dir/$Name.rsp"
    [IO.File]::WriteAllLines($response,[string[]]$commands)
    $flags='-OpenTraceFile="'+$dir+'/Replay.utrace" -ABSLOG="'+$dir+'/'+$Name+'.log" -AutoQuit -NoUI -ExecOnAnalysisCompleteCmd="@='+$response+'"'
    $start=[DateTime]::UtcNow
    $proc=Start-Process -FilePath $exe -ArgumentList $flags -WorkingDirectory $dir -WindowStyle Hidden -PassThru
    if (!$proc.WaitForExit(150000) -or $proc.ExitCode -ne 0) { throw "Insights failed exporting $Name" }
    foreach ($key in $Reports.Keys) {
        $file=Get-Item -LiteralPath "$dir/$key.csv"
        if (!$file.Length -or $file.LastWriteTimeUtc -lt $start) { throw "No fresh $key export" }
    }
}
if($Launch){
    Export-EditTiming 'startup' @{
        'startup-scopes'='-timers=Sdf_*,FEngineLoop::Tick,FMaterialPSOPrecacheCollectionTask,*CreateGraphicsPipelineState*,*CreateComputePipelineState*,*PSOPrecache*,M_TreePrefab,M_SolidTerrain,*FlushFont*,*FlushCache*,Sync_RenderingThread,WaitForVisibilityTasks'
    }
    return
}
Export-EditTiming 'edit-events' @{'edit-events'='-timers=Sdf_*,FEngineLoop::Tick'}
$events=Import-Csv -LiteralPath "$dir/edit-events.csv"
if($Route){
    $markers=@($events|Where-Object TimerName -eq 'Sdf_FrameSample'|Sort-Object {[double]$_.StartTime})
    $ticks=@(Import-Csv "$dir/play.csv")
    if($markers.Count -ne ($ticks.Count+1)){throw "Frame sample mismatch. Found $($markers.Count) markers and $($ticks.Count) intervals"}
    $peak=0
    $sun=-1
    $poses=Import-Csv "$dir/route.csv"
    for($i=0;$i -lt $ticks.Count;$i++){
        if([double]$ticks[$i].frame_ms -gt [double]$ticks[$peak].frame_ms){$peak=$i}
        if($sun -lt 0 -and $poses[[int]$ticks[$i].step-1].phase -eq 'sun'){$sun=$i}
    }
    if($sun -lt 0){throw 'No daylight interval'}
    $threads='-threads=GameThread,RenderThread*,RHIThread*,GPU0-*'
    Export-EditTiming 'route-window' @{
        'hitch'="-startTime=$($markers[[Math]::Max(0,$peak-2)].StartTime) -endTime=$($markers[[Math]::Min($peak+4,$ticks.Count)].EndTime)"
        'sun'="$threads -startTime=$($markers[$sun+80].StartTime) -endTime=$($markers[$sun+180].EndTime)"
    }
    [ordered]@{index=$peak;start=$markers[$peak].StartTime;end=$markers[$peak+1].StartTime;frame=$ticks[$peak]}|
        ConvertTo-Json | Set-Content "$dir/hitch.json"
    return
}
$dispatch=$events | Where-Object TimerName -eq 'Sdf_EditDispatch' | Select-Object -First 1
$end=$events | Where-Object TimerName -eq 'Sdf_Present_14' | Select-Object -Last 1
if (!$dispatch -or !$end) { throw 'Missing Sdf edit scopes. Rebuild the Development game and record a full workshop replay.' }
$culture=[Globalization.CultureInfo]::InvariantCulture
$lo=([double]$dispatch.StartTime-0.1).ToString('F6',$culture)
$hi=([double]$end.EndTime+0.1).ToString('F6',$culture)
Export-EditTiming 'edit-window' @{
    'edit-threads'="-threads=GameThread,RenderThread*,RHIThread*,GPU0-Graphics0 -startTime=$lo -endTime=$hi"
    'edit-visibility'="-timers=*Visibility*,*Occlusion*,*Relevance*,*DynamicMesh*,*Query*,*Fence*,*Present*,*WaitForGPU*,*WaitForFrame*,*WaitForCommand* -startTime=$lo -endTime=$hi"
}
python "$PSScriptRoot/Parity/insights.py" $dir
if ($LASTEXITCODE) { throw "Unmatched workshop timing data in $dir" }

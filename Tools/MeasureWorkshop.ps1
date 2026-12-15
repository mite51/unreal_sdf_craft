# Sequential runs. Start in a clean PowerShell 7 process on an idle machine.
[CmdletBinding()]
param([ValidateSet('Window','Arrival','Play','Check','Audit','Schedule','Memory','Profile','Coverage','Steady','Launch')][string]$Suite='Play',
      [ValidateRange(1,8)][int]$Rounds=2,[ValidateRange(1,20)][int]$Loops=2,
      [ValidateRange(1,1000)][int]$Reps=40,[int[]]$Heights=@(1080,1440),[switch]$FreshProfiles)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$src=(Get-Item "$root/../minecraft_sdf").FullName
$pkg="$root/Saved/Packages/Shipping/Windows/SdfCraft"
$ue="$pkg/Binaries/Win64/SdfCraft-Win64-Shipping.exe"
if($Suite -eq 'Memory'){
    $pkg="$root/Saved/Packages/Development/Windows/SdfCraft"
    $ue="$pkg/Binaries/Win64/SdfCraft.exe"
}
$vk="$root/Intermediate/Parity/Route.exe"
$original="$root/Intermediate/Parity/Reference/Release/minecraft_sdf.exe"
if($Suite -in 'Arrival','Profile','Coverage'){$original="$root/Intermediate/Parity/Arrival.exe"}
$runtime="$root/Intermediate/Parity/Reference/Release/RuntimeTerrainBench.exe"
$fixture="$root/Measurements/Parity/step0.sdf"
$base=(New-Item -ItemType Directory "$root/Saved/Performance/$Suite-$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
Write-Output $base
$overrides=@(Get-ChildItem Env: | Where-Object Name -like 'SDF_*')
if($overrides){throw "Remove benchmark overrides first: $($overrides.Name)"}
Get-FileHash -LiteralPath $ue,"$pkg/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll",$vk,$original,$runtime,$fixture,"$root/Plugins/SdfTerrain/Source/SdfTerrain/WorkshopRoute.h" |
    ForEach-Object {$_.Hash+'  '+(Split-Path $_.Path -Leaf)} | Set-Content "$base/binaries.txt"
[ordered]@{suite=$Suite;rounds=$Rounds;loops=$Loops;reps=$Reps;heights=$Heights
    cpu=(Get-CimInstance Win32_Processor).Name;gpu=(nvidia-smi --query-gpu=name,driver_version,memory.total --format=csv,noheader)
    ramGiB=[math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory/1GB,1)
    os=[environment]::OSVersion.VersionString;commit=(git -C $src rev-parse HEAD)
    freshProfiles=[bool]$FreshProfiles;cache='Pre-existing compiled shaders and driver caches. Each measurement starts a new process.'} |
    ConvertTo-Json|Set-Content "$base/environment.json"
function Invoke-Measurement([string]$Name,[string]$Exe,[string]$Flags,[string]$Expected,[switch]$Sample) {
    Write-Output $Name
    $dir=(New-Item -ItemType Directory "$base/$Name").FullName
    $argsText=$Flags.Replace('{dir}',$dir)
    "$Name $Flags"|Add-Content "$base/order.txt"
    $timer=[Diagnostics.Stopwatch]::StartNew()
    # Match the pinned source world's tree and shrub populations.
    try {
        if($Exe -eq $ue){$env:SDF_LEGACY_SHRUBS='1'}
        $p=Start-Process -FilePath $Exe -ArgumentList $argsText -WorkingDirectory $dir -WindowStyle Hidden -PassThru -RedirectStandardOutput "$dir/stdout.log" -RedirectStandardError "$dir/stderr.log"
    } finally { $env:SDF_LEGACY_SHRUBS=$null }
    $launched=$p.StartTime.ToUniversalTime()
    $timeout=if($Suite -in 'Arrival','Profile','Schedule','Coverage'){90000}else{[math]::Max(180000,45000*$Loops)}
    if($Sample){
        $samples=while(!$p.HasExited -and $timer.ElapsedMilliseconds -lt $timeout){
            $p.Refresh()
            $ram=$p.WorkingSet64
            $cpu=$p.TotalProcessorTime.TotalMilliseconds
            $time=$timer.ElapsedMilliseconds
            $gpu=Get-Counter "\GPU Process Memory(pid_$($p.Id)_*)\Dedicated Usage" -ErrorAction SilentlyContinue
            if($ram){
                $bytes=if($gpu){($gpu.CounterSamples.CookedValue | Measure-Object -Sum).Sum}
                [pscustomobject]@{ms=$time;cpu_ms=$cpu;ram_bytes=$ram;dedicated_bytes=$bytes}
            }
            if(!$p.HasExited){Start-Sleep -Milliseconds 300}
        }
        $samples|Export-Csv "$dir/resources.csv"
    }
    if(!$p.WaitForExit([int][math]::Max(0.0,$timeout-$timer.Elapsed.TotalMilliseconds))){
        # Only this owned child. A stalled process must never overlap the next measurement.
        if(!$p.HasExited){$p.Kill();$p.WaitForExit()}
        throw "Timeout for $Name, PID $($p.Id)"
    }
    $timer.Stop()
    $totalCpu=$p.TotalProcessorTime.TotalMilliseconds
    $pickup=if(Test-Path "$dir/startup.json"){((Get-Item "$dir/startup.json").CreationTimeUtc-$launched).TotalMilliseconds}
    [ordered]@{startup_file_ms=$pickup;wall_ms=$timer.Elapsed.TotalMilliseconds;cpu_ms=$totalCpu;exit=$p.ExitCode;pid=$p.Id} |
        ConvertTo-Json | Set-Content "$dir/process.json"
    if($p.ExitCode -ne 0 -or !(Test-Path "$dir/$Expected")){
        foreach($file in 'failure.txt','stderr.log','stdout.log'){
            if(Test-Path "$dir/$file"){Get-Content "$dir/$file" -Tail 4}
        }
        throw "Failed $Name in $dir, exit $($p.ExitCode)"
    }
}
$flags='-d3d12 -windowed -ForceRes -unattended -nosound -nosplash'
$play="$flags -NoVSync -SdfEditTest=""{dir}"""
for($round=1;$round -le $Rounds;$round++){
    if($Suite -eq 'Launch'){
        $order='Enhanced','Raster','Forest'
        $modes='Late','Cook','Early'
        if($round%2 -eq 0){[array]::Reverse($order);[array]::Reverse($modes)}
        foreach($preset in $order){
            foreach($mode in $modes){
                $name="$preset-$mode-$round"
                $opt=switch($mode){
                    'Late' {'-SdfNoEarlyPSO -SdfNoLaunchCook'}
                    'Cook' {'-SdfNoEarlyPSO'}
                    default {''}
                }
                if($FreshProfiles){
                    $profileDir="$base/Profiles/$name"
                    if(Test-Path $profileDir){throw 'Expected an empty user profile'}
                    $opt+=" -UserDir=""$profileDir"""
                }
                if($preset -eq 'Forest'){
                    Invoke-Measurement $name $ue "$flags $opt -VSync -ResX=1280 -ResY=720 -SdfArrival=""{dir}""" 'arrival.json'
                }else{
                    if($preset -eq 'Raster'){$opt+=' -SdfRaster'}
                    Invoke-Measurement $name $ue "$play $opt -SdfRoute -SdfLaunchOnly -SdfLoops=1 -ResX=2560 -ResY=1440" 'Workshop.png'
                }
            }
        }
    }
    if($Suite -eq 'Memory'){
        Invoke-Measurement "Soak$round" $ue "$play -SdfRoute -SdfRouteMemory -SdfLoops=$Loops -ResX=2560 -ResY=1440" 'memory.csv' -Sample
    }
    if($Suite -eq 'Schedule'){
        $order='Single','Ahead'
        if($round%2 -eq 0){[array]::Reverse($order)}
        foreach($mode in $order){
            $option=if($mode -eq 'Single'){'-SdfSingleTile'}else{''}
            Invoke-Measurement "$mode$round" $ue "$flags -VSync -ResX=1280 -ResY=720 -SdfArrival=""{dir}"" $option" 'arrival.json'
        }
    }
    if($Suite -in 'Arrival','Profile','Coverage'){
        $userDir=''
        if($Suite -eq 'Profile'){
            # First use and repeat in one private game profile. The OS and
            # graphics driver retain their own caches in both processes.
            $userDir="-UserDir=""$base/Local"""
            if($round -eq 1 -and (Test-Path "$base/Local")){throw 'Profile must start empty'}
        }
        $order='Vulkan','Unreal'
        if($Suite -eq 'Coverage'){$order='Vulkan','Previous','Distance','Unreal'}
        if($round%2 -eq 0){[array]::Reverse($order)}
        foreach($engine in $order){
            if($engine -ne 'Vulkan'){
                $option=switch($engine){
                    'Previous' {'-SdfDistanceOrder -SdfSharedMaterial -SdfDynamicTerrain'}
                    'Distance' {'-SdfDistanceOrder'}
                    default {''}
                }
                Invoke-Measurement "$engine$round" $ue "$flags $option $userDir -VSync -ResX=1280 -ResY=720 -SdfArrival=""{dir}""" 'arrival.json'
                if($Suite -eq 'Profile'){
                    Get-ChildItem "$base/Local/Saved" -File -Filter '*.upipelinecache'|
                        Select-Object Name,Length,CreationTimeUtc,LastWriteTimeUtc,@{n='SHA256';e={(Get-FileHash $_.FullName).Hash}}|
                        ConvertTo-Json|Set-Content "$base/Unreal$round/cache.json"
                }
            }else{
                Invoke-Measurement "Vulkan$round" $original '--baseline --gpu-sources --gpu-terrain --prefab-trees --forest-arrival --radius 8 --pos 20.5 53.4 -290.5 --yaw -29.357754 --pitch -9.888166 --smoke 2' 'stdout.log'
            }
        }
    }
    if($Suite -in 'Window','Check'){
        $scenes=if($Suite -eq 'Check'){@('hillside','showcase')}else{@('hillside','mountain','showcase')}
        $n=if($Suite -eq 'Check'){2}else{$Reps}
        foreach($scene in $scenes){
            $order=if($Suite -eq 'Check'){@('Unreal')}elseif($round%2 -eq 1){@('Vulkan','Unreal')}else{@('Unreal','Vulkan')}
            foreach($engine in $order){
                if($engine -eq 'Unreal'){
                    # A forced remesh must rebuild even unchanged adaptive chunks.
                    try {
                        $env:SDF_INCREMENTAL='0'
                        Invoke-Measurement "$engine-$scene-$round" $ue "$play -SdfNoPrefetch -SdfWindow=$scene -SdfReps=$n -SdfProcedural -SdfRaster -ResX=960 -ResY=540" 'Steady.png'
                    }finally{ $env:SDF_INCREMENTAL=$null }
                }else{
                    Invoke-Measurement "$engine-$scene-$round" $runtime "gpu64 $scene $n" 'stdout.log'
                }
            }
        }
    }
    if($Suite -in 'Play','Check','Audit','Steady'){
        if($Suite -in 'Check','Audit'){$Heights=@(720);$Loops=1}
        foreach($h in $Heights){
            $w=[int]($h*16/9)
            $order='Vulkan','Raster','Enhanced'
            if($Suite -eq 'Steady'){$order='Vulkan','RasterOld','Raster','EnhancedOld','Enhanced'}
            $auditFlag=''
            if($Suite -eq 'Audit'){$order='Vulkan','Enhanced';$auditFlag='audit'}
            if(($round%2) -eq 0){[array]::Reverse($order)}
            foreach($engine in $order){
                $name="$engine-$h-$round"
                if($engine -eq 'Vulkan'){
                    Invoke-Measurement $name $vk """$fixture"" ""{dir}"" $h $Loops $auditFlag" 'Workshop.png' -Sample
                }else{
                    $option=if($engine -like 'Raster*'){'-SdfRaster'}else{''}
                    if($engine -like '*Old'){$option+=' -SdfSharedMaterial -SdfDynamicTerrain -SdfDistanceOrder'}
                    if($Suite -eq 'Audit'){$option='-SdfRouteAudit'}
                    Invoke-Measurement $name $ue "$play -SdfRoute -SdfLoops=$Loops -ResX=$w -ResY=$h $option" 'Workshop.png' -Sample
                }
            }
        }
    }
}

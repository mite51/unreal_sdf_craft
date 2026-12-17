param([ValidateSet('Development','Shipping','Editor')][string]$Configuration='Development', [ValidateRange(0,1000)][int]$MaxFPS=0,
      [Alias('Watermill','test_scene')][switch]$TestScene,
      [switch]$Software,[switch]$Raster,[switch]$Benchmark, [switch]$Empty,[switch]$NoPrefetch,[switch]$NoEarlyFonts,
      [ValidateRange(0,20)][int]$Radius=1,[ValidateRange(8,20)][int]$DetailRadius=8)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
if ($TestScene -and !$PSBoundParameters.ContainsKey('Configuration')) { $Configuration='Editor' }
$exe="$root/Saved/Packages/$Configuration/Windows/SdfCraft.exe"
$flags='-d3d12 -windowed -ResX=960 -ResY=540 -NoVSync -nosplash'
if ($Configuration -eq 'Editor') {
    $ue=if ($env:UE_ROOT) { $env:UE_ROOT } else { "$env:USERPROFILE/Epic Games/UE_5.9" }
    $exe="$ue/Engine/Binaries/Win64/UnrealEditor.exe"
    $flags="`"$root/SdfCraft.uproject`" -game $flags"
} elseif (!(Test-Path $exe)) { throw "Package $Configuration first" }
if ($TestScene) {
    if ($Benchmark -or $Empty) { throw 'test_scene requires an interactive terrain world' }
    $flags+=' -SdfTestScene'
}
$flags+=" -SdfRadius=$Radius -SdfDetailRadius=$DetailRadius"
if ($Raster -and $Software) { throw 'Select one lighting mode' }
if ($Software) { $flags += " -SdfSoftware" }
if ($Raster) { $flags += " -SdfRaster" }
if ($MaxFPS) { $flags += " -SdfMaxFPS=$MaxFPS" }
if ($Empty) { $flags += " -SdfEmpty" }
if ($NoEarlyFonts) { $flags+=' -SdfNoEarlyFonts' }
if ($NoPrefetch) { $flags+=' -SdfNoPrefetch' }
if (!$Benchmark) {
    Start-Process -FilePath $exe -ArgumentList $flags
    return
}
$out=(New-Item -ItemType Directory "$root/Saved/Measurements/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
$flags += " -unattended -nosound -SdfBench=`"$out`""
$launchTimer=[Diagnostics.Stopwatch]::StartNew()
$process=Start-Process -FilePath $exe -ArgumentList $flags -PassThru -WindowStyle Hidden
$started=$process.StartTime.ToUniversalTime()
if (!$process.WaitForExit(180000)) { throw "Timed out waiting for benchmark PID $($process.Id)" }
$launchTimer.Stop()
$launchTimer.Elapsed.TotalMilliseconds.ToString('F3',[Globalization.CultureInfo]::InvariantCulture) | Set-Content "$out/process_ms.txt"
if (Test-Path "$out/startup.json") {
    # Written after the first component submission or collision queueing.
    $pickup=((Get-Item "$out/startup.json").CreationTimeUtc-$started).TotalMilliseconds
    $pickup.ToString('F3',[Globalization.CultureInfo]::InvariantCulture) | Set-Content "$out/launch_to_pickup_ms.txt"
}
if ($process.ExitCode -ne 0) { throw "Benchmark exited with $($process.ExitCode)" }
$data=Get-Content "$out/frames.json" -Raw | ConvertFrom-Json
if ($data.frame_ms.Count -ne 600 -or $data.width -ne 960 -or $data.height -ne 540) { throw "Invalid capture in $out" }
if ($data.cuda_device -lt 0) { throw 'D3D12 adapter has no matching CUDA device or DLL failed to load' }
if (!$Empty -and $data.sharing_probe -ne 0) { throw "D3D12/CUDA sharing failed with code $($data.sharing_probe)" }
if (!$Empty -and ($data.tiles_submitted -lt 12 -or $data.crossing_ms -le 0)) { throw "Seam crossing incomplete" }
if ((Get-Item "$out/$($data.scene).png").Length -lt 64) { throw 'Missing screenshot' }
$sorted=@($data.frame_ms | Sort-Object)
$summary=[ordered]@{
    configuration=$Configuration
    scene=$data.scene
    device_prepare_ms=$data.device_prepare_ms
    first_submit_ms=$data.first_submit_ms
    max_submit_ms=$data.max_submit_ms
    crossing_ms=$data.crossing_ms
    tiles_submitted=$data.tiles_submitted
    worst_stream_frame_ms=($data.streaming_ms | Measure-Object -Maximum).Maximum
    sharing_probe=$data.sharing_probe
    cuda_device=$data.cuda_device
    gpu=(nvidia-smi --query-gpu=name,driver_version,pci.bus_id --format=csv,noheader)
    process_ms=$launchTimer.Elapsed.TotalMilliseconds
    median_ms=($sorted[299]+$sorted[300])/2
    p95_ms=$sorted[569]
    p99_ms=$sorted[593]
    worst_ms=$sorted[-1]
    worst_frame=[array]::IndexOf($data.frame_ms,$sorted[-1])
}
$summary | ConvertTo-Json | Set-Content "$out/summary.json"
$summary
Write-Output $out

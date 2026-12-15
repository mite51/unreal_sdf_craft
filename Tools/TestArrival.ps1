param([ValidateSet('Development','Shipping')][string]$Configuration='Shipping',
      [ValidateRange(1,10)][int]$Runs=2,[switch]$NoPrefetch,[switch]$NoEarlyFonts)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$exe="$root/Saved/Packages/$Configuration/Windows/SdfCraft.exe"
for ($i=0;$i -lt $Runs;$i++) {
    $out=(New-Item -ItemType Directory "$root/Saved/Arrival/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
    Write-Output $out
    $flags='-d3d12 -windowed -ResX=1280 -ResY=720 -VSync -nosplash -unattended -nosound'
    $flags += " -SdfArrival=`"$out`""
    if ($NoEarlyFonts) { $flags+=' -SdfNoEarlyFonts' }
    if ($NoPrefetch) { $flags+=' -SdfNoPrefetch' }
    $launchTimer=[Diagnostics.Stopwatch]::StartNew()
    # This fixture compares the same 49 visible forest chunks as minecraft_sdf.
    $previous=$env:SDF_LEGACY_SHRUBS
    try {
        $env:SDF_LEGACY_SHRUBS='1'
        $process=Start-Process -FilePath $exe -ArgumentList $flags -PassThru -WindowStyle Hidden
    } finally { $env:SDF_LEGACY_SHRUBS=$previous }
    $started=$process.StartTime.ToUniversalTime()
    if (!$process.WaitForExit(120000)) { throw "Timed out waiting for arrival test PID $($process.Id)" }
    $launchTimer.Stop()
    $launchTimer.Elapsed.TotalMilliseconds.ToString('F3',[Globalization.CultureInfo]::InvariantCulture) | Set-Content "$out/process_ms.txt"
    if (Test-Path "$out/startup.json") {
        # Written after the first component submission or collision queueing.
        $pickup=((Get-Item "$out/startup.json").CreationTimeUtc-$started).TotalMilliseconds
        $pickup.ToString('F3',[Globalization.CultureInfo]::InvariantCulture) | Set-Content "$out/launch_to_pickup_ms.txt"
    }
    if ($process.ExitCode -ne 0) { throw "Arrival exited with $($process.ExitCode)" }
    $data=Get-Content "$out/arrival.json" -Raw | ConvertFrom-Json
    $data
    if ($data.visible -ne 49 -or $data.allMs -lt $data.halfMs -or $data.firstMs -le 0) { throw "Invalid arrival in $out" }
}

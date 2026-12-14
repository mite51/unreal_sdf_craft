# Run against a packaged game. Keep performance tests sequential.
param([ValidateSet('Development','Shipping')][string]$Configuration='Shipping',
      [switch]$Quick)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$exe="$root/Saved/Packages/$Configuration/Windows/SdfCraft.exe"
if (!(Test-Path $exe)) { throw "Package $Configuration first" }
$report=New-Item -ItemType Directory "$root/Saved/Release/$(Get-Date -Format yyyyMMdd-HHmmss-fff)"
$report.FullName
$game="$root/Saved/Packages/$Configuration/Windows/SdfCraft"
$bins=@(Get-ChildItem "$game/Binaries/Win64/SdfCraft*.exe") + @(Get-ChildItem $game -Filter SdfCuda.dll -Recurse)
if ($bins.Count -lt 2) { throw "Missing game or CUDA binary" }
$bins | ForEach-Object { "$((Get-FileHash -LiteralPath $_.FullName).Hash)  $($_.Name)" } |
    Set-Content "$report/binaries.sha256"
$cases=[ordered]@{
    Empty=@('Launch',@{Benchmark=$true;Empty=$true})
    Stream=@('Launch',@{Benchmark=$true})
    Edit=@('TestEdits',@{MaxFPS=120})
    Water=@('CaptureViews',@{WaterProbe=$true})
    Lighting=@('TestLighting',@{TreeProbe=$true;Extra='-SdfMaxFPS=120'})
}
if (!$Quick) {
    $cases.StreamRepeat=@('Launch',@{Benchmark=$true})
    $cases.Arrival=@('TestArrival',@{Runs=2})
    $cases.Water=@('CaptureViews',@{WaterTiming=$true})
    $cases.Lighting=@('TestLighting',@{CompareModes=$true})
    $cases.Replay1080=@('TestEdits',@{Replay=$true;Height=1080})
    $cases.Replay1440=@('TestEdits',@{Replay=$true;Height=1440})
    $cases.Views=@('CaptureViews',@{})
    $cases.Journey=@('TestJourney',@{})
    $cases.Streaming=@('TestStreaming',@{Suite='Release'})
    $cases.LightingRepeat=@('TestLighting',@{CompareModes=$true})
}
$paths=[ordered]@{}
foreach ($key in $cases.Keys) {
    $name,$options=$cases[$key]
    $base=if ($name -eq 'Launch') {'Measurements'} elseif ($name -eq 'TestEdits') {'EditTests'} elseif ($name -eq 'TestStreaming') {'StreamingChecks'} else { $name.Replace('Test','').Replace('Capture','') }
    $existing=@()
    if (Test-Path "$root/Saved/$base") {
        $existing=@(Get-ChildItem "$root/Saved/$base" -Directory -Name)
    }
    & "$PSScriptRoot/$name.ps1" -Configuration $Configuration @options *> "$report/$key.log"
    $dirs=@(Get-ChildItem "$root/Saved/$base" -Directory | Where-Object { $_.Name -notin $existing } | Sort-Object Name)
    if ($dirs.Count -ne [Math]::Max(1,[int]$options.Runs)) { throw "Unexpected directory count for $key in Saved/$base" }
    $paths[$key]=@($dirs | ForEach-Object { "$base/$($_.Name)" })
    $paths | ConvertTo-Json | Set-Content "$report/runs.json"
    Write-Output "$key passed in $($paths[$key] -join ', ')"
}
if (!$Quick) {
    & "$PSScriptRoot/CompareStreaming.ps1" -Before "$root/Saved/$($paths.Stream[0])" -After "$root/Saved/$($paths.StreamRepeat[0])" |
        ConvertTo-Json | Set-Content "$report/stream.json"
}

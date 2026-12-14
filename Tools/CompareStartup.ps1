param([ValidateSet('Shipping','Development')][string]$Configuration='Shipping',
      [ValidateSet('Both','Prefetch','Fonts')][string]$Control='Both')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$dir=(New-Item -ItemType Directory "$root/Saved/Startup/$(Get-Date -Format yyyyMMdd-HHmmss-fff)").FullName
$dir
$results=@()
foreach($test in 'Stream','Arrival','Replay') {
    $bucket=@{Stream='Measurements'; Arrival='Arrival'; Replay='EditTests'}[$test]
    $i=0
    foreach($off in $true,$false,$false,$true) {
        $i++
        $before=@()
        if(Test-Path "$root/Saved/$bucket") { $before=@(Get-ChildItem "$root/Saved/$bucket" -Directory -Name) }
        $argsTest=@{Configuration=$Configuration; NoPrefetch=($off -and $Control -ne 'Fonts')
            NoEarlyFonts=($off -and $Control -ne 'Prefetch')}
        $log="$dir/$test$i.log"
        switch($test) {
            Stream  { & "$PSScriptRoot/Launch.ps1" @argsTest -Benchmark *> $log }
            Arrival { & "$PSScriptRoot/TestArrival.ps1" @argsTest -Runs 1 *> $log }
            Replay  { & "$PSScriptRoot/TestEdits.ps1" @argsTest -Height 1440 -Replay *> $log }
        }
        $new=@(Get-ChildItem "$root/Saved/$bucket" -Directory | Where-Object { $_.Name -notin $before })
        if ($new.Count -ne 1) { throw "Missing $test output" }
        $path=$new[0].FullName
        $startup=Get-Content "$path/startup.json" -Raw | ConvertFrom-Json
        if ([bool]$startup.prefetched -eq $argsTest.NoPrefetch) { throw "Unexpected launch mode $path" }
        $first=$half=$all=$worst=$cross=$null
        switch($test) {
            Stream {
                $s=Get-Content "$path/summary.json" -Raw | ConvertFrom-Json
                $first=$s.first_submit_ms; $worst=$s.worst_stream_frame_ms; $cross=$s.crossing_ms
                if ($i -eq 1) { $referencePath=$path }
                if ($i -eq 2) {
                    & "$PSScriptRoot/CompareStreaming.ps1" -Before $referencePath -After $path |
                        ConvertTo-Json | Set-Content "$dir/geometry.json"
                }
            }
            Arrival {
                $a=Get-Content "$path/arrival.json" -Raw | ConvertFrom-Json
                $first=$a.firstMs; $half=$a.halfMs; $all=$a.allMs; $worst=$a.worstMs
            }
            Replay {
                $worst=(Import-Csv "$path/summary.csv" | Where-Object phase -eq startup).worst
                $all=(Get-Content "$path/forest.json" -Raw | ConvertFrom-Json).readyMs
            }
        }
        $launch=[double](Get-Content "$path/launch_to_pickup_ms.txt")
        $target=if($null -eq $all) { $first } else { $all }
        $row=[pscustomobject]@{test=$test; run=$i; earlyFonts=[int](!$argsTest.NoEarlyFonts); prefetch=$startup.prefetched; path="$bucket/$($new[0].Name)"
            launchToReadyEstimate=[math]::Round($launch-$startup.pickupMs+$target,2); process=[double](Get-Content "$path/process_ms.txt"); dispatch=$startup.dispatchMs; worker=$startup.workerMs
            ready=$startup.readyMs; pickup=$startup.pickupMs; first=$first; half=$half; all=$all; worst=$worst; crossing=$cross}
        $results+=$row
        $results | Export-Csv "$dir/times.csv" -NoTypeInformation
        $row
    }
}

param([Parameter(Mandatory)][string]$Directory,[ValidateRange(2,20)][int]$Runs=4,[switch]$FrameControl)
$ErrorActionPreference='Stop'
$root=(Get-Item "$PSScriptRoot/../..").FullName
$work="$root/Intermediate/Parity"
$base=(Get-Item $Directory).FullName
python "$PSScriptRoot/check.py" $base
if ($LASTEXITCODE) {throw 'Parity checks failed'}
$pkg="$root/Saved/Packages/Shipping/Windows/SdfCraft"
$files=@("$work/Vulkan.exe","$work/stock/Native.exe","$work/stock/SdfCuda.dll",
         "$pkg/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll","$pkg/Binaries/Win64/SdfCraft-Win64-Shipping.exe")
$hashes=Get-FileHash -LiteralPath $files
if ($hashes[2].Hash -ne $hashes[3].Hash) {throw 'Native DLL differs from Shipping'}
$folder=if ($FrameControl) {'control'} else {'timing'}
$times=(New-Item -ItemType Directory "$base/$folder").FullName
$hashes | ForEach-Object { "$($_.Hash)  $($_.Path.Substring($root.Length+1))" } | Set-Content "$times/binaries.txt"
$old=@{}
foreach ($key in 'EDIT_PIPELINE','EDIT_FPS','SOURCE_WAIT','AUDIT','COMPARE_CLIP','TEST_CLIP_RETRY','REMESH_TRACE','VERIFY_INCREMENTAL',
                  'ADAPTIVE_WORKERS','EDIT_PACING','GPU_PACING','PAIR_PACING','INCREMENTAL','INCREMENTAL_REFINE') {
    $old[$key]=[Environment]::GetEnvironmentVariable("SDF_$key")
}
try {
    foreach ($key in $old.Keys) { [Environment]::SetEnvironmentVariable("SDF_$key",[NullString]::Value) }
    if ($FrameControl) { $env:SDF_EDIT_FPS='0'; $env:SDF_EDIT_PIPELINE='0' } # Isolate the global frame cap.
    for ($i=1;$i -le $Runs;$i++) {
        $order=@('Vulkan','SerialFull','Serial','Pair','Unpaced','Shipping')
        if ($FrameControl) { $order=@('Unpaced','Cap60') }
        if ($i%2 -eq 0) {[array]::Reverse($order)}
        foreach ($name in $order) {
            $env:SDF_ADAPTIVE_WORKERS=if ($name -like 'Serial*') {'1'} else {'2'}
            $env:SDF_EDIT_PACING=if ($name -eq 'Shipping') {'1'} else {'0'}
            $env:SDF_GPU_PACING='1'
            $env:SDF_PAIR_PACING='1'
            $env:SDF_INCREMENTAL=if ($name -eq 'SerialFull') {'0'} else {'1'}
            $env:SDF_INCREMENTAL_REFINE='1'
            $run="$name$i"
            Add-Content "$times/order.txt" $run
            Write-Output $run
            if ($name -in 'Shipping','Unpaced','Cap60') {
                $limit=if ($name -eq 'Cap60') {60} else {0}
                & "$root/Tools/TestEdits.ps1" -Configuration Shipping -Height 1440 -Replay -MaxFPS $limit *> "$times/$run.log"
                $from=Get-Content "$times/$run.log" -First 1
                $out=New-Item -ItemType Directory "$times/$run"
                foreach ($file in 'edit.json','forest.json','edits.csv','presentation.csv','transfer.csv','play.csv','summary.csv') {
                    Copy-Item -LiteralPath "$from/$file" -Destination $out.FullName
                }
            } else {
                $exe=if ($name -eq 'Vulkan') {"$work/Vulkan.exe"} else {"$work/stock/Native.exe"}
                & $exe "$base/auditUE" "$times/$run.csv" *> "$times/$run.log"
                if ($LASTEXITCODE) {throw "Replay failed at $run"}
            }
        }
    }
} finally {
    foreach ($key in $old.Keys) {[Environment]::SetEnvironmentVariable("SDF_$key",$old[$key])}
}

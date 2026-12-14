# Measure visual changes separately. Water, clouds, particles and Lumen can vary by frame.
param([Parameter(Mandatory)][string]$Directory)
$ErrorActionPreference='Stop'
. "$PSScriptRoot/ReadReplayImage.ps1"
if (!('JourneyPixels' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
public static class JourneyPixels {
    public static double[] Compare(byte[] saved, byte[] restored) {
        long total=0;
        int large=0;
        for (int i=0; i<saved.Length; i+=4) {
            int delta=0;
            for (int c=0; c<3; ++c) delta+=Math.Abs(saved[i+c]-restored[i+c]);
            total+=delta;
            if (delta>96) ++large;
        }
        double count=saved.Length/4;
        return new double[] {Math.Round(total/(3*count),4), Math.Round(100*large/count,4)};
    }
}
'@
}
$rows=foreach ($run in Get-ChildItem $Directory -Filter 'Run*' -Directory | Sort-Object Name) {
    foreach ($view in 'Workshop','Tunnel','Bridge','Watchtower','Cove','DryTunnel') {
        $saved=Read-ReplayImage "$($run.FullName)/Create/$view.png"
        $returned=Read-ReplayImage "$($run.FullName)/Reload/$view.png"
        $delta=[JourneyPixels]::Compare($saved,$returned)
        [pscustomobject]@{run=$run.Name;view=$view;mean_abs_rgb=$delta[0];over_32_pct=$delta[1]}
    }
}
$rows | Export-Csv "$Directory/views.csv"

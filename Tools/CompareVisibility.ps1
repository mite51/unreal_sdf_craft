param([Parameter(Mandatory)][string]$Directory)
$ErrorActionPreference='Stop'
$base=(Resolve-Path -LiteralPath $Directory).Path
$out=(New-Item -ItemType Directory "$base/results" -Force).FullName
Copy-Item "$base/binaries.txt" $out
$paths=@{}
$policy=$null
$names='Reference','ReferenceRepeat','One1','One2','Two1','Two2'
foreach ($row in Import-Csv "$base/captures.csv") {
    $paths[$row.run]=$row.directory
    $settings=Get-Content "$($row.directory)/occlusion.json" -Raw | ConvertFrom-Json
    $testTiles=if ($null -eq $settings.tileQueries) { 1 } else { $settings.tileQueries }
    if ($null -eq $policy) { $policy=$testTiles }
    if ($policy -ne $testTiles) { throw 'Mixed terrain query policies' }
    $depth=if ($row.run -like 'Two*') {2} else {1}
    if ($settings.frames -ne $depth -or $settings.holdReset -ne ($depth-1) -or
        $settings.queries -ne [int]($row.run -notlike 'Reference*') -or $settings.probe -ne 1) {
        throw "Unexpected visibility settings for $($row.run)"
    }
    Copy-Item "$($row.directory)/occlusion.json" "$out/$($row.run).json"
}
. "$PSScriptRoot/ReadReplayImage.ps1"
if (!('VisibilityDelta' -as [type])) {
    Add-Type -TypeDefinition @'
using System;

public class VisibilityDelta {
    public string Frame, Mode;
    public double RepeatMAE, ReferenceRepeatMAE, NoQueryMAE;
    public int VsReferencePixels, VsReferencePeak, SinglePixels, SinglePeak, RepeatPixels, RepeatPeak, PeakX, PeakY;
    static int Diff(byte[] x, byte[] y, int i) {
        return Math.Abs(x[i]-y[i])+Math.Abs(x[i+1]-y[i+1])+Math.Abs(x[i+2]-y[i+2]);
    }
    // Require agreement in *all four* outside controls. A disagreement
    // within the candidate pair may be transient, so count those separately.
    public static VisibilityDelta Measure(string frame,string mode,int w,int h,
            byte[] a, byte[] b, byte[] c, byte[] d, byte[] e, byte[] f) {
        var m = new VisibilityDelta { Frame=frame, Mode=mode };
        int cols=(w+31)/32;
        int[] repeat=new int[cols*((h+31)/32)],single=new int[repeat.Length],vsReference=new int[repeat.Length];
        long self=0,baseDiff=0,reference=0;
        for(int i=0;i<w*h*4;i+=4) {
            int ab=Diff(a,b,i);
            self+=ab;
            reference+=Diff(c,d,i);
            int ac=Diff(a,c,i),bc=Diff(b,c,i),ad=Diff(a,d,i),bd=Diff(b,d,i);
            baseDiff+=ac+bc+ad+bd;
            bool left=ac>96 && ad>96, right=bc>96 && bd>96;
            if(!(left || right)) continue;
            int x=i/4%w/32, y=i/4/w/32, k=x+y*cols;
            if(Diff(c,d,i)>30) continue;
            // Both modes may hide the same patch. Check directly against the
            // no-query pair before also testing for mode-specific outliers.
            if(left && right && ab<=30) {
                ++m.VsReferencePixels;
                m.VsReferencePeak=Math.Max(m.VsReferencePeak,++vsReference[k]);
            }
            if(Diff(e,f,i)>30 || Diff(c,e,i)>30 ||
               Diff(c,f,i)>30 || Diff(d,e,i)>30 || Diff(d,f,i)>30) continue;
            left=left && Diff(a,e,i)>96 && Diff(a,f,i)>96;
            right=right && Diff(b,e,i)>96 && Diff(b,f,i)>96;
            if(left && right && ab<=30) {
                ++m.RepeatPixels;
                if(++repeat[k]>m.RepeatPeak) {
                    m.RepeatPeak=repeat[k]; m.PeakX=x*32; m.PeakY=y*32;
                }
            } else if(left || right) {
                ++m.SinglePixels;
                m.SinglePeak=Math.Max(m.SinglePeak,++single[k]);
            }
        }
        m.ReferenceRepeatMAE=Math.Round(reference/(3.0*w*h),5);
        m.RepeatMAE=Math.Round(self/(3.0*w*h),5);
        m.NoQueryMAE=Math.Round(baseDiff/(12.0*w*h),5);
        return m;
    }
}
'@
}
$frames=Get-ChildItem -LiteralPath $paths.Reference -Filter '*.png' | Sort-Object Name
if ($frames.Count -ne 40) { throw "Expected 40 views in $($paths.Reference)" }
$rows=foreach ($file in $frames) {
    $p=@{}
    foreach ($name in $names) {
        $p[$name]=Read-ReplayImage "$($paths[$name])/$($file.Name)"
    }
    [VisibilityDelta]::Measure($file.BaseName,'One',1280,720,$p.One1,$p.One2,$p.Reference,$p.ReferenceRepeat,$p.Two1,$p.Two2)
    [VisibilityDelta]::Measure($file.BaseName,'Two',1280,720,$p.Two1,$p.Two2,$p.Reference,$p.ReferenceRepeat,$p.One1,$p.One2)
}
$rows | Export-Csv "$out/visibility.csv" -NoTypeInformation
$rows | Sort-Object VsReferencePixels -Descending | Select-Object -First 8 | Format-Table
$template=Get-Content "$PSScriptRoot/Parity/visibility.html" -Raw -Encoding UTF8
$urls=foreach ($name in $names) {
    [Uri]::new($out+'\').MakeRelativeUri([Uri]::new($paths[$name])).ToString()
}
$template.Replace('__DATA__',($rows | ConvertTo-Json -Compress)).Replace('__PATHS__',($urls | ConvertTo-Json -Compress)) |
    Set-Content "$out/index.html" -Encoding UTF8

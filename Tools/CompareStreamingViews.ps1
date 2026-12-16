param([Parameter(Mandatory)][string]$Directory,[switch]$Flight)
$ErrorActionPreference='Stop'
$Directory=(Resolve-Path -LiteralPath $Directory).Path
. "$PSScriptRoot/ReadReplayImage.ps1"
if(!('ReplayRegion' -as [type])){
Add-Type -TypeDefinition @'
using System;
public class ReplayRegion {
    public double MAE, LumaA, LumaB;
    public int SkyA, SkyB;
    public int Over32, Peak32, PeakX, PeakY, Changed;
    public static ReplayRegion Compare(byte[] a, byte[] b, int x, int y, int w, int h) {
        var m=new ReplayRegion();
        int[] counts=new int[40*23];
        for(int row=y;row<y+h;row++)for(int col=x;col<x+w;col++){
            int i=(1280*row+col)*4;
            int delta=Math.Abs(a[i]-b[i])+Math.Abs(a[i+1]-b[i+1])+Math.Abs(a[i+2]-b[i+2]);
            m.LumaA+=a[i]*.07+a[i+1]*.72+a[i+2]*.21;
            m.LumaB+=b[i]*.07+b[i+1]*.72+b[i+2]*.21;
            m.MAE+=delta;
            // Down-facing tree camera has ground behind the entire crown.
            if(a[i]>a[i+1]+25 && a[i]>a[i+2]+35)m.SkyA++;
            if(b[i]>b[i+1]+25 && b[i]>b[i+2]+35)m.SkyB++;
            if(delta>0)m.Changed++;
            if(delta<=96)continue;
            m.Over32++;
            int n=++counts[row/32*40+col/32];
            if(n>m.Peak32){m.Peak32=n;m.PeakX=col/32*32;m.PeakY=row/32*32;}
        }
        m.MAE=Math.Round(m.MAE/(3*w*h),5);
        m.LumaA=Math.Round(m.LumaA/(w*h),3);
        m.LumaB=Math.Round(m.LumaB/(w*h),3);
        return m;
    }
}
'@
}
function Compare-ReplayRegion($Folder,$Before,$After,$Other=$Folder,$Region='Frame'){
    $a=Read-ReplayImage "$Directory/$Folder/$Before.png"
    $b=Read-ReplayImage "$Directory/$Other/$After.png"
    $bounds=switch ($Region) {
        Pier {573,420,30,60}
        Crown {510,230,260,260}
        default {0,0,1280,720}
    }
    $d=[ReplayRegion]::Compare($a,$b,$bounds[0],$bounds[1],$bounds[2],$bounds[3])
    [pscustomobject]@{mode=$Folder;control=$Other;before=$Before;after=$After;region=$Region;mae=$d.MAE;
        skyBefore=$d.SkyA;skyAfter=$d.SkyB;meanBefore=$d.LumaA;meanAfter=$d.LumaB;changed=$d.Changed;over32=$d.Over32;peak=$d.Peak32;x=$d.PeakX;y=$d.PeakY}
}
$rows=foreach($dir in Get-ChildItem $Directory -Directory){
    if($Flight){
        if($dir.Name -eq 'Cards300-1'){continue}
        foreach($f in Get-ChildItem $dir.FullName -Filter 'Flight*.png'){
            Compare-ReplayRegion $dir.Name $f.BaseName $f.BaseName 'Cards300-1'
        }
        continue
    }
    if(!(Test-Path "$($dir.FullName)/WallBase.png")){continue}
    $name=$dir.Name
    foreach($target in 'Wall','Tree'){
        $region=if($target -eq 'Wall'){'Pier'}else{'Crown'}
        foreach($pair in 'Base/Cut','Base/Undo','Cut/Reload','CutFirst/Cut','UndoFirst/Undo','ReloadFirst/Reload'){
            $b,$a=$pair.Split('/')
            Compare-ReplayRegion $name "$target$b" "$target$a" $name $region
        }
    }
    Compare-ReplayRegion $name Move00 Move16
    Compare-ReplayRegion $name TreeBase TreeCut
    Compare-ReplayRegion $name TreeUndo TreeReload
    if(Test-Path "$($dir.FullName)/Dusk.png"){
        foreach($pair in 'Dusk/Lit','Dusk/Dark','Lit/Restored','Water00/Water40'){
            $b,$a=$pair.Split('/')
            Compare-ReplayRegion $name $b $a
        }
    }
    if($name -eq 'Hardware' -and (Test-Path "$Directory/Reference/WallBase.png")){
        foreach($f in Get-ChildItem $dir.FullName -Filter '*.png'){
            if($f.BaseName -match '^(Move|Wall|Tree)'){
                Compare-ReplayRegion $name $f.BaseName $f.BaseName Reference
            }
        }
    }
    if($name -in 'NoShadows','NoTrees' -and (Test-Path "$Directory/Hardware/WallBase.png")){
        foreach($v in 'WallBase','WallCut','WallUndo','WallReload','TreeBase','TreeCut','TreeUndo','TreeReload','Move16'){
            Compare-ReplayRegion $name $v $v Hardware
        }
    }
}
if($rows){$rows|Export-Csv "$Directory/deltas.csv"}
elseif($Flight){throw 'Compare flight views with a Cards300-1 reference and at least one other run'}

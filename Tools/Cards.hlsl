// Shared by the depth cutout and lit surface paths.
float4 CardTexel=1;
if (Layers.y>7.5 && Layers.x>7.5) {
    float variant=fmod(round(Top.y),4.);
    float family=round(Layers.x)-8;
    float2 q=clamp(Coords,.005,.995);
    if (Mode>.5 && Mode<1.5 && round(Top.x)!=1 && round(Top.x)!=4) {
        float layer=19+family*4+variant;
        float2 tile=float2(fmod(layer,8.),floor(layer/8.));
        CardTexel=Texture2DSample(Classic,ClassicSampler,(tile+q)/8.);
    } else {
        float2 cuv=(float2(fmod(variant,2.),floor(variant*.5))+q)*.5;
        float layer=round(Top.x)==1?28:(round(Top.x)==4 || Mode<.5?24+family:round(Layers.x)+(Mode>2.5?12:0));
        float2 tile=float2(fmod(layer,8.),floor(layer/8.));
        CardTexel=Texture2DSample(Forest,ForestSampler,(tile+cuv)/float2(8.,4.));
    }
    float lod=log2(max(1.,length(fwidth(Coords))*256.));
    CardTexel.a=saturate(CardTexel.a*(1+.25*lod));
}

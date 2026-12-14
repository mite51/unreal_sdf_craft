// Each resident chunk owns a 256 x 128 page in a toroidal 12 x 12 atlas.
struct CaveAtlas {
    float2 fetch(Texture2D tex, SamplerState smp, float3 q) {
        if(q.z>=128) return float2(1,0);
        if(q.z<0) return 0;
        float2 page=round(frac(floor(q.xy/16.)/12.)*12.);
        float2 cell=q.xy-16.*floor(q.xy/16.);
        float2 uv=(page*float2(256,128)+float2(cell.x+cell.y*16,q.z)+.5)/float2(3072,1536);
        float2 data=round(tex.SampleLevel(smp,uv,0).rg*255.);
        // A wrapped page can refer to a different edge of the streamed grid.
        if(any(floor(data/16.)!=floor(frac(floor(q.xy/16.)/16.)*16.))) return 0;
        return frac(data/16.)*float2(16./15.,16./13.);
    }
};
CaveAtlas atlas;
float3 samplePos=Pos*.01;
float2 light=float2(1,0);
if (FieldEnabled>.5 && round(Layers.y)!=8 && round(Layers.x)!=80) {
    // Reconstruct the air side of the surface. Weight by distance to
    // cell centers and discard samples behind the tangent plane.
    float3 plane=normalize(cross(ddx(samplePos),ddy(samplePos))+1e-9);
    plane*=sign(dot(plane,Norm));
    float3 base=floor(samplePos+plane*.48-.5);
    float2 sum=0;
    float total=0;
    [unroll] for(int i=0;i<8;++i) {
        float3 q=base+float3(i&1,(i>>1)&1,(i>>2)&1);
        float3 r=q+.5-samplePos;
        float3 w=saturate(1-abs(r-plane*.48));
        float weight=w.x*w.y*w.z*saturate(dot(r,plane)*6);
        float2 value=atlas.fetch(LightMap,LightMapSampler,q);
        sum+=weight*value*value;
        total+=weight;
    }
    light=sqrt(sum/max(total,.001));
}

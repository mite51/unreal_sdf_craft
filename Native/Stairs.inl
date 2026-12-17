// Extrusion along local X. The landing is at -Z, the foot at +Z.
// params: outer half extents, tread count, fraction of height climbed,
// edge radius. The remaining height is a solid base below the last step.
SDF_HD SDF_INLINE float stairSegment2(float along,float across,float length) {
    float end=along-sdfClampf(along,0.f,length);
    return end*end+across*across;
}

SDF_EVAL_QUAL float sdStairs(float3 p,const float* a) {
    float count=sdfClampf(floorf(a[3]+.5f),1.f,128.f);
    float run=2.f*a[2]/count;
    float rise=2.f*a[1]*sdfClampf(a[4],.001f,1.f)/count;
    float r=sdfClampf(a[5],0.f,.49f*fminf(a[0],fminf(run,rise)));
    float u=p.z+a[2]+r, v=a[1]-p.y-r;
    float depth=2.f*a[2], bottom=2.f*(a[1]-r);
    float end=(count-1.f)*rise;

    // Shorten only the outside faces for the bevel. The tread pitch stays
    // fixed so even long runs meet the material joints and both landings.
    float d2=stairSegment2(u-2*r,v-bottom,depth-2*r);
    d2=fminf(d2,stairSegment2(v,u-2*r,bottom));
    d2=fminf(d2,stairSegment2(v-end,u-depth,bottom-end));
    // Each L is a translation by (run,rise). For any point on the first
    // L its projection along that vector is in [0,1]. The nearest copy
    // must therefore be in the projected interval or one of its neighbors.
    float t=(u*run+v*rise)/(run*run+rise*rise);
    float index=sdfClampf(floorf(t),0.f,count-1.f);
    for(int j=-1;j<=1;++j) {
        float i=index+j;
        if(i<0 || i>=count) continue;
        float x=u-i*run, y=v-i*rise;
        float inset=i==0 ? 2*r : 0.f;
        d2=fminf(d2,stairSegment2(x-inset,y,run-inset));
        if(i<count-1.f) d2=fminf(d2,stairSegment2(y,x-run,rise));
    }
    float step=sdfClampf(floorf(u/run),0.f,count-1.f);
    bool inside=u>=2*r && u<=depth && v>=step*rise && v<=bottom;
    float2 d=make_float2(fabsf(p.x)-a[0]+r,(inside ? -1.f : 1.f)*sqrtf(d2));
    return len2(max2(d,0.f))+fminf(fmaxf(d.x,d.y),0.f)-r;
}

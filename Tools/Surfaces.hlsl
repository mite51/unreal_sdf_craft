// UE custom material expression. Work in source block units.
struct Surface {
    float noise(float2 p) {
        float3 h = frac(float3(p.xyx)*.1031);
        h += dot(h,h.yzx+33.33);
        return frac((h.x+h.y)*h.z);
    }
    float3 sampleLayer(Texture2D tex, SamplerState ss, float id, float2 p) {
        float2 tile = float2(fmod(id,8),floor(id/8));
        float2 scale = float2(.125,.25);
        // Clamp the mip footprint inside its own tile even at projection seams.
        float level=clamp(log2(512*max(.002,max(length(ddx(p)),length(ddy(p))))),0,5);
        float pad=exp2(ceil(level))*.0011;
        float2 uv=(tile+clamp(frac(p),pad,1-pad))*scale;
        return tex.SampleLevel(ss,uv,level).rgb;
    }
    float3 pack(float id, float2 uv, float mode, Texture2D a, SamplerState sa, Texture2D b, SamplerState sb) {
        if (mode>2.5) return sampleLayer(a,sa,id+11,uv);
        if (mode>1.5) return sampleLayer(a,sa,id,uv);
        float2 cell=floor(uv*16.);
        float n=noise(cell);
        if (mode>.5) return b.SampleLevel(sb,(float2(fmod(id,8.),floor(id/8.))+frac((cell+.5)/16.))/8.,0).rgb;
        float3 c=float3(.13,.15,.17);
        if(id<1.5) c=float3(.105,.235,.035);
        else if(id<2.5) c=float3(.22,.11,.055);
        else if(id==4) c=float3(.76,.51,.23);
        else if(id==5) c=float3(.15,.066,.024)*(.86+.2*sin(uv.x*36+n));
        else if(id==6) c=float3(.47,.27,.13)*(.87+.17*sin(length(frac(uv)-.5)*65));
        else if(id==7) c=float3(.16,.29,.085);
        else if(id==8) c=float3(.37,.17,.065)*(.65+.35*smoothstep(0,.04,frac(uv.y*4)));
        else if(id==9) c=float3(.76,.84,.96);
        else if(id==10) {
            float2 brick=uv*float2(2,4);
            brick.x+=.5*fmod(floor(brick.y),2);
            c=lerp(float3(.36,.32,.27),float3(.36,.085,.046),smoothstep(.01,.06,min(frac(brick.x),frac(brick.y))));
        }
        return c*(.78+.21*n+.25*noise(floor(uv*4)));
    }
};
Surface S;
float3 p=Pos*.01;
float3 axis=abs(Norm);
float2 uv=axis.z>max(axis.x,axis.y)?p.xy:(axis.x>axis.y?float2(p.y,-p.z):float2(p.x,-p.z));
float raw=round(Layers.x), finish=round(Layers.y);
float id=fmod(raw,16);
#ifndef SDF_PREFAB_ONLY
if(raw==80) {
    float2 q=(p.xy-float2(-43,-223))/float2(8,7);
    float wave=sin(18*p.y+sin(3*p.x))+sin(13*p.x+2*sin(5*p.y));
    float rim=smoothstep(.35,.93,length(q)+.015*wave);
    return lerp(float3(.006,.125,.16),float3(.028,.33,.26),rim)+.018*wave;
}
#endif
#ifndef SDF_SOLID_ONLY
#ifndef SDF_PREFAB_ONLY
if (finish==8)
#endif
{
    float3 tint=pow(max(.02,Tint.rgb*2),2.2);
    if (id>=8) return CardTexel.rgb*tint*1.65;
    // Unified large trunks have world-projected bark and no bark UVs.
    // Cut sides and caps share trunk-local ring coordinates.
    float2 tuv=id>=6 || (id<4 && round(Top.x)==2) ? uv : Coords;
    if (Mode>1.5) return S.sampleLayer(Forest,ForestSampler,id+(Mode>2.5?12:0),tuv)*tint*(id>=6?1.55:1.);
    if (Mode>.5) return Classic.SampleLevel(ClassicSampler,(float2(fmod(id+11,8.),floor((id+11)/8.))+frac(tuv))/8.,0).rgb*tint*1.35;
    float wood=id>=6?7:(id>=4?6:5);
    float3 tree=S.pack(wood,tuv,Mode,Ground,GroundSampler,Classic,ClassicSampler);
    if(id==1) tree=lerp(tree,float3(.63,.60,.52),.68);
    return tree*tint*(id>=6?1.55:1.);
}
#endif
#ifndef SDF_PREFAB_ONLY
// U=-2 marks heightfield caps. V is the non-sand fraction at the same
// shared corners as Spread. Grass and snow cover the base below, so
// normalize sand against only the uncovered part to avoid a rock rim.
bool cap=Coords.x < -1.5 && finish<=2;
float sand=cap ? saturate((1.-Coords.y)/max(.001,1.-Spread.x-Spread.y)) : 0.;
float3 sandTint=float3(.91,.68,.42);
float3 c;
if (sand>=1.) {
    c=S.pack(4,p.xy,Mode,Ground,GroundSampler,Classic,ClassicSampler)*sandTint;
} else if (cap && (id==3 || (id==2 && Spread.x>0) || sand>0.)) {
    float3 w=axis*axis;
    w*=w;
    w/=max(.001,w.x+w.y+w.z);
    c=.74*(w.x*S.pack(3,float2(p.y,-p.z),Mode,Ground,GroundSampler,Classic,ClassicSampler)
          +w.y*S.pack(3,float2(p.x,-p.z),Mode,Ground,GroundSampler,Classic,ClassicSampler)
          +w.z*S.pack(3,p.xy,Mode,Ground,GroundSampler,Classic,ClassicSampler));
    if (sand>0.) c=lerp(c,S.pack(4,p.xy,Mode,Ground,GroundSampler,Classic,ClassicSampler)*sandTint,sand);
} else {
    c=S.pack(id,uv,Mode,Ground,GroundSampler,Classic,ClassicSampler);
}
float style=floor(raw/16);
if(style==1) {
    float2 size=float2(1.45,.74);
    float2 course=uv/size;
    float footprint=length(fwidth(uv));
#ifdef SDF_MILL
    // Local metres from each flight's upper landing (WatermillSdf.h).
    // The porch has three 50 cm treads, the castle has 24 at 1/3 m.
    float3 porch=float3(p.x+8.,p.y+324.,50.-p.z);
    float3 gate=float3(p.x+2.5,p.y+350.,57.-p.z);
    bool houseSteps=abs(porch.x)<=1.276 && porch.y>0 && porch.y<=1.501 && porch.z>=-.001 && porch.z<=1.001;
    bool castleSteps=abs(gate.x)<=2.001 && gate.y>0 && gate.y<=8.001 && gate.z>=-.001 && gate.z<=10.001;
    if(houseSteps || castleSteps) {
        footprint=length(fwidth(p));
        float3 local=houseSteps ? porch : gate;
        float run=houseSteps ? .5 : 1./3.;
        float width=houseSteps ? .85 : 1.;
        float rise=1./3.;
        if(axis.x>max(axis.y,axis.z)) {
            // Keep the exposed side courses level with the risers.
            size=float2(2.*run,rise);
            course=local.yz/size;
        } else {
            // Unfold the tread and its front into one course. The nosing
            // lands inside a stone, with the joint at the next inside corner.
            size=float2(width,run+rise);
            course=float2(local.x/width+(houseSteps ? .5 : 0.),(local.y+local.z)/size.y);
        }
    }
#endif
    course.x+=.5*fmod(floor(course.y),2);
    float2 edge=min(frac(course),1-frac(course))*size;
    float bevel=smoothstep(.006,.028+min(footprint,.033),min(edge.x,edge.y));
    c=lerp(float3(.095,.09,.08),float3(.50,.47,.39)*(.56+.65*dot(c,float3(.21,.72,.07))+.21*S.noise(floor(course))),bevel);
}
#ifdef SDF_MILL
// The mill kit uses the cloth surface channel for glazed roofing.
if(style==2) {
    float2 tile=float2(axis.x>axis.y ? p.y : p.x,p.z)*float2(2.5,3.);
    tile.x+=.5*fmod(floor(tile.y),2.);
    float2 edge=frac(tile);
    float glaze=.75+.25*S.noise(floor(tile))+.19*sin(3.14159*edge.x);
    c=float3(.012,.128,.45)*glaze*(.5+.5*smoothstep(0,.09,min(edge.x,edge.y)));
}
if(id==9 && !cap) c=float3(.82,.68,.45)*(.94+.06*S.noise(floor(p.xy*24)));
#else
if(style==2) c=float3(.42,.014,.027)*(.82+.14*cos(uv.x*13)+.04*cos(uv.x*30));
#endif
if(style==3) c=float3(.90,.48,.075)*(.85+.15*c.r);
if(style==4) c=float3(1,.46,.055);
float grain=S.noise(floor(p.xy*19+p.z*4));
if (finish>0 && !cap) {
    float depth=min(Top.x/256.,.75*Coords.y);
    float tip=clamp(.72+(grain-.5)*.45+(finish==2?.035:.11)*sin(dot(p.xy,float2(67,89))),.32,.97);
    float fade=max(.001,fwidth(Coords.x));
    float mask=Coords.x<0?1:(1-smoothstep(tip*depth-fade,tip*depth+fade,Coords.x))*smoothstep(0,.027,Coords.y);
    float3 coat=S.pack(round(Top.y),Coords.x<0?p.xy:uv,Mode,Ground,GroundSampler,Classic,ClassicSampler);
    if(finish==3) coat=lerp(coat*.5,lerp(float3(.036,.075,.019),float3(.115,.17,.046),grain),.65);
    if(finish==1 && Mode<.5) coat*=.75+Texture2DSample(Grass,GrassSampler,frac(uv*2)).g;
    c=lerp(c,coat,mask);
}
float2 fringe=smoothstep(.08,.92,Spread+(grain-.5)*.14)*Tint.rg;
if (cap) {
    fringe*=smoothstep(float2(.47,.37),float2(.70,.58),axis.zz);
}
float3 grass=S.pack(0,p.xy,Mode,Ground,GroundSampler,Classic,ClassicSampler);
if (cap && Mode<.5) grass*=.75+Texture2DSample(Grass,GrassSampler,frac(p.xy*2)).g;
c=lerp(c,grass,fringe.x);
c=lerp(c,S.pack(9,p.xy,Mode,Ground,GroundSampler,Classic,ClassicSampler),fringe.y);
float meadow=.5+.25*sin(.46*p.x+.38*p.y)+.25*sin(.77*p.y-.23*p.x);
float grassWeight=!cap && finish==1 && Coords.x<0 ? 1. : fringe.x;
if (Mode!=1) c*=lerp(float3(1,1,1),lerp(float3(.59,.72,.73),float3(.93,.88,.55),meadow),grassWeight);
// The two 128-row atlas pages follow the flood grids in TerrainStream.
bool bridge=p.y < -270.;
float2 cell=(p.xy-(bridge?float2(-11.5,-333.8):float2(-55,-234)))*5.;
float height=p.z-(bridge?48.25:42.4);
if(ShoreEnabled>.5 && height<.5 && height>-4.1 && all(cell>=0.) &&
   all(cell<(bridge?float2(60,100):float2(120,110)))) {
    float2 st=(cell+float2(0,bridge?128:0))/float2(128,256);
    float wet=Texture2DSampleLevel(Shore,ShoreSampler,st,0).r;
    float tide=height+.06*(grain-.5)+.022*sin(dot(p.xy,float2(9.,5.)));
    c*=lerp(float3(1,1,1),float3(.42,.56,.61),wet*(1.-smoothstep(.03,.36,tide)));
    // Gradual absorption on submerged sand and rock, with broken sun glints.
    float depth=saturate(-height*.7);
    float2 q=p.xy*4.;
    float glint=pow(saturate(1.-abs(sin(q.x+sin(q.y))+cos(q.y*1.4+sin(q.x*1.2)))),7.);
    c=lerp(c,c*float3(.25,.93,.94)+float3(.008,.13,.126)*(1.+glint),wet*depth);
}
if(!cap && id==3 && style==0) {
    float3 facet=abs(normalize(cross(ddx(p),ddy(p))+1e-9));
    c*=.59+.18*facet.z+.07*facet.x;
}
if(id==4 && style==0 && !cap) c*=sandTint;
return c*max(.008,max(light.x*light.x,light.y*.7));
#endif

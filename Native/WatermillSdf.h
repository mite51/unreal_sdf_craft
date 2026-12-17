#pragma once

#include "SdfNative.h"
#include "sdf_world.h"
#include <algorithm>
#include <cmath>
#include <vector>

// Recipe dimensions are metres in local right/up/front order.
namespace MillSdf
{
constexpr float Pi=3.14159265359f;

struct Recipe
{
    const SdfBlock& block;
    std::vector<SDFPrimitive> shapes;
    float4 turn;

    explicit Recipe(const SdfBlock& b):block(b),turn(quatFromAxisAngle(0,1,0,-b.Turn*Pi*.5f))
    {
        build();
        for(auto& p:shapes) computePrimitiveAABB(p);
    }

    SDFPrimitive& shape(PrimitiveType type, int mat, Vec3 pos, float4 rot=quatIdentity())
    {
        if(block.Form==MillForm::Assembly && (block.Part<=MillPart::LoftDoors || block.Part==MillPart::Gable))
            pos.z+=.4f;
        auto center=rotateVector(make_float3(pos.x,pos.y,pos.z),turn);
        if(block.Form==MillForm::Unit || block.Form==MillForm::Hole)
            center=center+make_float3(.5f,0,.5f);
        auto p=makeDefaultSDF(type,{center.x+block.X,center.y+block.Z,center.z+block.Y},
                              uint8_t(mat),SDF_UNION,0.f);
        p.rotation=quatMul(turn,rot);
        shapes.push_back(p);
        return shapes.back();
    }

    void box(int mat,Vec3 pos,Vec3 size,float angle=0,float tilt=0)
    {
        auto& p=shape(SDF_BOX,mat,pos,quatFromEulerDeg(tilt,0,angle));
        p.rounding=.026f;
        p.params[0]=size.x*.5f-p.rounding;
        p.params[1]=size.y*.5f-p.rounding;
        p.params[2]=size.z*.5f-p.rounding;
    }

    void stairs(Vec3 center,float width,float depth,int count,float climb,float base=0,bool inverted=false)
    {
        // Roll about the flight's run, then apply the block's grid turn.
        auto& p=shape(SDF_STAIRS,ASHLAR,center,inverted ? make_float4(0,0,1,0) : quatIdentity());
        p.params[0]=width*.5f;
        p.params[1]=(climb+base)*.5f;
        p.params[2]=depth*.5f;
        p.params[3]=float(count);
        p.params[4]=climb/(climb+base);
        p.params[5]=.026f;
    }

    void cylinder(int mat,Vec3 pos,float radius,float length,float4 rotation)
    {
        auto& p=shape(SDF_CYLINDER,mat,pos,rotation);
        p.params[0]=length*.5f;
        p.params[1]=radius;
    }

    void arch(float x,float y,float z,float r,float depth)
    {
        for(int i=-3;i<=3;++i)
        {
            float angle=i*Pi/7;
            box(ASHLAR,{x-r*sinf(angle),y+r*cosf(angle),z},{r*.51f,.32f,depth},i*180.f/7);
        }
    }

    // Pivot about the cell centre, including on quarter turns.
    void unit()
    {
        using P=MillPart;
        switch(block.Part)
        {
        case P::Wall: case P::Window:
            box(SNOW,{0,.5f,-.1f},{1,1,.32f});
            if(block.Part==P::Window)
            {
                box(LOG,{0,.5f,.1f},{1,1,.3f});
                box(AMBER_GLASS,{0,.5f,.25f},{.71f,.74f,.26f});
                box(LOG,{0,.5f,.32f},{.2f,.88f,.34f});
            }
            break;
        case P::Entry:
            // Each square panel is a separate block, including its cross rail.
            box(PLANKS,{0,.5f,-.1f},{1,1,.38f});
            box(LOG,{0,.5f,.16f},{1,.26f,.3f});
            box(GILT,{0,.5f,.35f},{.22f,.22f,.26f});
            break;
        case P::Post: box(LOG,{0,.5f,0},{1,1,1}); break;
        case P::Beam:
            box(SNOW,{0,.34f,-.1f},{1,.68f,.32f});
            box(LOG,{0,.84f,-.1f},{1,.32f,.55f});
            break;
        case P::Brace: box(PLANKS,{0,.5f,.18f},{1.2f,.21f,.24f},45); break;
        case P::Floor: box(PLANKS,{0,.84f,0},{1,.32f,1}); break;
        case P::Plinth: box(ASHLAR,{0,.5f,-.1f},{1,1,.65f}); break;
        case P::Corner: box(ASHLAR,{0,.5f,0},{1,1,1}); break;
        case P::Steps:
            stairs({0,.5f,0},1,1,block.Detail&2 ? 4 : 3,1,0,(block.Detail&2)!=0);
            break;
        case P::RoofSlope: case P::RoofHigh:
        {
            const float h=block.Part==P::RoofHigh ? .75f : .25f;
            box(CRIMSON_CLOTH,{0,h*.5f,0},{1,h,1});
            box(CRIMSON_CLOTH,{.25f,h+.125f,0},{.5f,.25f,1});
            break;
        }
        case P::RoofBase: box(CRIMSON_CLOTH,{0,.75f,0},{1,.5f,1}); break;
        case P::Ridge: cylinder(CRIMSON_CLOTH,{0,.3f,0},.3f,1,quatFromAxisAngle(1,0,0,Pi*.5f)); break;
        case P::Chimney: box(ASHLAR,{0,.5f,0},{.76f,1,.76f}); break;
        case P::Lantern:
            box(LOG,{0,.86f,.06f},{.21f,.19f,.7f});
            box(AMBER_GLASS,{0,.54f,.29f},{.37f,.54f,.37f});
            box(LOG,{0,.24f,.26f},{.46f,.16f,.46f});
            break;
        case P::Pavers: box(ASHLAR,{0,.125f,0},{1,.25f,1}); break;
        default: break;
        }
    }

    void cut(Vec3 pos,Vec3 size,float angle=0)
    {
        box(AIR,pos,size,angle);
        shapes.back().operation=SDF_SUBTRACT;
    }

    // Metres relative to the centre of the ground floor. The inside cut
    // leaves 35 cm of plaster. Add the upper floor after hollowing the shell.
    void house()
    {
        using P=MillPart;
        const bool wide=block.Detail>=1;
        const float Peak=wide ? 10.f : 9.1f;
        constexpr float Root2=1.41421356237f;
        const auto alongZ=quatFromAxisAngle(1,0,0,Pi*.5f);
        switch(block.Part)
        {
        case P::Plinth:
            box(ASHLAR,{0,-.5f,0},{wide?8.f:6.f,1,8});
            break;
        case P::Steps:
            stairs({0,-.5f,4.75f},2.55f,1.5f,3,1);
            break;
        case P::Floor:
            box(PLANKS,{0,2.86f,0},{wide?7.f:4.8f,.28f,wide?7.f:6.8f});
            if(block.Detail==2)
            {
                cut({-.5f,2.86f,-2.5f},{3.f,.7f,1.f});
                box(PLANKS,{0,5.90f,0},{7,.20f,7});
            }
            break;
        case P::Chimney:
            box(ASHLAR,{1.5f,5.25f,2},{.86f,10.5f,.86f});
            box(ASHLAR,{1.5f,10.5f,2},{1.12f,.32f,1.12f});
            cut({1.5f,10.52f,2},{.48f,.9f,.48f});
            break;
        case P::Citadel:
            // Local origin is the back left corner at courtyard level.
            cut({9.5f,12,7.5f},{19.04f,25,15.04f});
            box(ASHLAR,{9.5f,-4.5f,7.5f},{19,9,15});
            stairs({9.5f,-5.f,19.f},4,8,24,8,2);
            // The walkable layout supplies cell-owned decks with stairwells.
            // Keep the full slabs for earlier saves and their primitive IDs.
            if(!block.Detail) box(ASHLAR,{9.5f,11.80f,4.5f},{7,.4f,5});
            for(float x:{2.5f,16.5f})
            {
                if(!block.Detail) box(ASHLAR,{x,7.80f,12.5f},{3,.4f,3});
                auto& roof=shape(SDF_CONE,CRIMSON_CLOTH,{x,13,2.5f});
                roof.params[0]=6;
                roof.params[1]=31.5f;
                cylinder(GILT,{x,16.f,2.5f},.14f,1.f,quatIdentity());
            }
            break;
        case P::Wall:
            box(SNOW,{0,4.6f,0},{5.5f,9.2f,7.5f});
            cut({0,4.7f,0},{4.8f,9.4f,6.8f});
            break;
        case P::Post:
            for(int s:{-1,1})
            {
                for(int t:{-1,1})
                    box(LOG,{2.75f*s,3.4f,3.75f*t},{.5f,6.8f,.5f});
                for(int t:{-1,1})
                {
                    box(LOG,{1.125f*t,3,3.8f*s},{.25f,6,.21f});
                    box(LOG,{2.8f*s,3,1.2f*t},{.21f,6,.26f});
                }
                box(LOG,{0,7.6f,s*3.8f},{.26f,3.2f,.21f});
            }
            break;
        case P::Beam:
            for(int s:{-1,1})
                for(float h:{2.85f,5.85f})
                {
                    box(PLANKS,{0,h,s*3.83f},{5,.3f,.33f});
                    box(PLANKS,{s*2.83f,h,0},{.33f,.3f,7});
                }
            break;
        case P::Window:
        {
            // These windows are opaque glowing panels on the exterior.
            auto window=[&](bool side,int sign,float u,float h)
            {
                auto piece=[&](int mat,float depth,float w,float height,float thick)
                {
                    const float v=sign*((side ? 2.f : 3.f)+depth);
                    Vec3 pos=side ? Vec3{v,h,u} : Vec3{u,h,v};
                    Vec3 size=side ? Vec3{thick,height,w} : Vec3{w,height,thick};
                    box(mat,pos,size);
                };
                piece(LOG,.73f,1.06f,1.36f,.2f);
                piece(AMBER_GLASS,.82f,.76f,1.04f,.18f);
                piece(LOG,.89f,.19f,1.14f,.21f);
                piece(LOG,.89f,.86f,.19f,.21f);
            };
            for(float h:{1.43f,4.43f})
            {
                for(int s:{-1,1})
                {
                    for(float u:{-1.875f,1.875f}) window(false,s,u,h);
                    for(float u:{-2.36f,0.f,2.36f}) window(true,s,u,h);
                }
                if(h>3) window(false,1,0,h);
            }
            break;
        }
        case P::Entry:
            cut({0,1.17f,3.6f},{2.f,2.36f,.82f});
            for(int s:{-1,1})
            {
                box(PLANKS,{s*.5f,1.16f,3.57f},{1.f,2.32f,.38f});
                box(LOG,{s*.20f,1.2f,3.84f},{.22f,.44f,.30f});
            }
            box(LOG,{0,2.41f,3.81f},{2.f,.22f,.31f});
            break;
        case P::RoofSlope:
            // Both cutters' lower faces satisfy y = Peak - abs(x). Execute
            // before adding roofing so they can never bite the other slope.
            if(!block.Detail) for(int s:{-1,1})
                cut({s*(2.f+3.f/Root2),Peak-2.f+3.f/Root2,0},{12,6,8.3f},-45.f*s);
            for(int s:{-1,1})
            {
                // Stop the panel ends on either side of the ridge centre.
                const float run=wide?4.5f:3.5f, thickness=.30f;
                box(CRIMSON_CLOTH,{s*(run*.5f+thickness/(2*Root2)),Peak-run*.5f+thickness/(2*Root2),0},
                    {run*Root2,thickness,8.96f},-45.f*s);
                for(int t:{-1,1})
                    box(PLANKS,{s*(run*.5f-.03f),Peak-run*.5f-.15f,t*4.27f},{(run-.02f)*Root2,.28f,.34f},-45.f*s);
            }
            cylinder(CRIMSON_CLOTH,{0,Peak+.17f,0},.25f,9,alongZ);
            break;
        default: break;
        }
    }

    void build()
    {
        using P=MillPart;
        if(block.Form==MillForm::House) { house(); return; }
        if(block.Form==MillForm::Unit) { unit(); return; }
        if(block.Form==MillForm::Hole)
        {
            auto& p=shape(SDF_BOX,AIR,{0,.5f,0});
            p.operation=SDF_SUBTRACT;
            p.rounding=0;
            // Overlap neighbouring cuts slightly to avoid internal zero surfaces.
            p.params[0]=p.params[1]=p.params[2]=.501f;
            return;
        }
        const auto across=quatFromAxisAngle(0,0,1,Pi*.5f);
        const auto front=quatFromAxisAngle(1,0,0,Pi*.5f);
        switch(block.Part)
        {
        case P::Wall: case P::Window: case P::Entry: case P::LoftDoors:
            if(block.Form==MillForm::Assembly) box(SNOW,{0,1.5f,0},{2,3,.32f});
            else box(SNOW,{0,1.5f,0},{2.04f,3.04f,.32f});
            if(block.Part==P::Window)
            {
                box(LOG,{0,1.53f,.18f},{1.36f,1.48f,.26f});
                box(AMBER_GLASS,{0,1.53f,.32f},{.98f,1.11f,.19f});
                box(LOG,{0,1.53f,.45f},{.21f,1.24f,.26f});
                box(LOG,{0,1.53f,.45f},{1.1f,.21f,.26f});
                box(ASHLAR,{0,.79f,.29f},{1.55f,.2f,.46f});
            }
            else if(block.Part==P::Entry)
            {
                box(PLANKS,{0,.85f,.2f},{1.57f,1.75f,.26f});
                cylinder(PLANKS,{0,1.62f,.2f},.78f,.26f,front);
                arch(0,1.62f,.23f,.87f,.5f);
                for(int s:{-1,1})
                {
                    box(ASHLAR,{s*.87f,.83f,.23f},{.32f,1.7f,.5f});
                    box(GILT,{s*.16f,1,.37f},{.14f,.22f,.16f});
                    for(float h:{.42f,1.51f}) box(LOG,{s*.5f,h,.35f},{.5f,.14f,.15f});
                }
            }
            else if(block.Part==P::LoftDoors)
            {
                box(PLANKS,{0,1.12f,.2f},{1.65f,2.3f,.28f});
                for(float h:{.16f,2.16f}) box(LOG,{0,h,.35f},{1.82f,.2f,.18f});
                box(LOG,{0,1.14f,.38f},{2.42f,.17f,.16f},52);
            }
            break;
        case P::Post:
            if(block.Form==MillForm::Assembly) box(LOG,{.4f,.5f,.4f},{.8f,1,.8f});
            else box(LOG,{0,1.5f,0},{.36f,3.06f,.36f});
            break;
        case P::Beam: box(PLANKS,{0,-.14f,0},{2.08f,.32f,.49f}); break;
        case P::Brace: box(PLANKS,{0,1.33f,(block.Turn==2?-1.f:1.f)*(block.Form==MillForm::Assembly?.62f:.22f)},{2.92f,.23f,.24f},52); break;
        case P::Floor: box(PLANKS,{0,-.15f,0},{2.04f,.32f,2.04f}); break;
        case P::Plinth: box(ASHLAR,{0,.5f,0},{2.04f,1.04f,.55f}); break;
        case P::Corner: box(ASHLAR,{0,.5f,0},{.68f,1.04f,.68f}); break;
        case P::Steps:
            stairs({0,.5f,.76f},2.2f,1.12f,3,1);
            break;
        case P::Gable:
        {
            // Fill only above the eaves so mining the storey below opens
            // a real hole. The sloped rafters conceal the ends of each course.
            for(int i=0;i<12;++i)
                box(SNOW,{0,.125f+i*.25f,0},{5.75f-i*.5f,.31f,.32f});
            box(LOG,{0,1.44f,.17f},{.25f,2.94f,.26f});
            box(PLANKS,{0,1,.17f},{4,.22f,.25f});
            for(int s:{-1,1}) box(LOG,{s*1.5f,1.5f,.16f},{4.3f,.36f,.44f},-45.f*s);
            break;
        }
        case P::RoofSlope:
            box(PLANKS,{-1.75f,1.25f,0},{4.98f,.25f,2.04f},45);
            box(CRIMSON_CLOTH,{-1.9f,1.4f,0},{5.01f,.27f,2.04f},45);
            break;
        case P::Ridge: cylinder(CRIMSON_CLOTH,{0,.27f,0},.3f,2.05f,front); break;
        case P::Dormer:
            box(SNOW,{0,.91f,-.73f},{1.65f,1.85f,1.72f});
            box(LOG,{0,.98f,.14f},{1.2f,1.4f,.29f});
            box(AMBER_GLASS,{0,.98f,.29f},{.86f,1.06f,.22f});
            for(int s:{-1,1}) box(CRIMSON_CLOTH,{s*.5f,2,-.78f},{1.49f,.26f,2.55f},-39.f*s);
            break;
        case P::Chimney:
            box(ASHLAR,{0,1.2f,0},{.76f,2.44f,.76f});
            box(ASHLAR,{0,2.42f,0},{.95f,.22f,.95f});
            break;
        case P::Lantern:
            box(LOG,{0,.32f,.23f},{.21f,.19f,.7f});
            box(AMBER_GLASS,{0,0,.43f},{.37f,.54f,.37f});
            box(LOG,{0,-.3f,.43f},{.46f,.16f,.46f});
            break;
        case P::Hoist:
            box(LOG,{0,-.17f,.72f},{.29f,.27f,1.75f});
            cylinder(LOG,{0,-1,1.33f},.16f,1.78f,quatIdentity());
            box(PLANKS,{0,-2,1.33f},{.85f,.86f,.85f});
            box(LOG,{0,-2,1.76f},{1.07f,.14f,.15f},45);
            break;
        case P::Wheel:
            cylinder(LOG,{0,0,0},.21f,2.65f,across);
            cylinder(PLANKS,{0,0,0},.43f,1.54f,across);
            for(int s:{-1,1})
            {
                auto& rim=shape(SDF_TORUS,LOG,{s*.61f,0,0},across);
                rim.params[0]=1.98f; rim.params[1]=.18f;
                for(int i=0;i<4;++i) box(PLANKS,{s*.61f,0,0},{.31f,3.96f,.3f},0,i*45.f);
            }
            for(int i=0;i<16;++i)
            {
                float a=Pi*i/8;
                box(PLANKS,{0,2*cosf(a),2*sinf(a)},{1.42f,.51f,.28f},0,i*22.5f);
            }
            break;
        case P::AxleSupport:
            box(ASHLAR,{0,-1.81f,0},{.56f,3.62f,.82f});
            cylinder(ASHLAR,{0,0,0},.42f,.62f,across);
            break;
        case P::Bridge:
            for(int i=-2;i<=2;++i)
            {
                float x=i*1.9f,h=.76f-.034f*x*x;
                box(ASHLAR,{x,h-.32f,0},{2.03f,.71f,2.4f},-3.85f*x);
                for(int s:{-1,1}) box(PLANKS,{x,h+.78f,s*1.11f},{2.03f,.32f,.32f},-3.85f*x);
            }
            for(int i=-3;i<=3;++i)
                for(int s:{-1,1}) box(LOG,{i*1.5f,.99f-.0765f*i*i,s*1.11f},{.24f,1.08f,.24f});
            for(int s:{-1,1}) box(ASHLAR,{s*4.12f,-1.36f,0},{1.22f,2.9f,2.35f});
            break;
        case P::Market:
            for(int s:{-1,1})
            {
                for(int i=-3;i<=3;i+=2) box(ASHLAR,{i*1.25f,1,s*1.4f},{.51f,2.12f,.55f});
                for(int i=-1;i<=1;++i) arch(i*2.5f,2,s*1.4f,1.13f,.55f);
                box(LOG,{0,3.23f,s*1.4f},{8.2f,.32f,.55f});
                box(BRICK,{0,3.96f,s*1.04f},{8.8f,.32f,2.51f},0,s*26.f);
            }
            for(int i=-1;i<=1;++i)
            {
                box(PLANKS,{i*2.5f,.52f,.91f},{1.85f,1.06f,.8f});
                box(AMBER_GLASS,{i*2.5f,2.5f,1.21f},{.32f,.48f,.32f});
            }
            break;
        case P::Pavers: box(ASHLAR,{.5f,-.05f,.5f},{1.02f,.25f,1.02f}); break;
        case P::Riverbank:
            for(int s:{-1,1})
            {
                auto& rock=shape(SDF_ELLIPSOID,s==1?STONE:LEAVES,{s*.32f,s==1?-.13f:.14f,0});
                rock.params[0]=.65f; rock.params[1]=.61f; rock.params[2]=.54f;
            }
            break;
        case P::StairFlight: case P::Partition: case P::Rail: case P::Masonry:
        case P::ArrowLoop: case P::Standard: case P::Arch: case P::Citadel: case P::Deck:
        case P::RoofHigh: case P::RoofBase: case P::Count: break;
        }
    }
};

inline int nextId(const SDFState& scene)
{
    int id=1;
    for(const auto& p:scene.primitives) id=std::max(id,p.id+1);
    for(const auto& v:scene.voxelEdits) id=std::max(id,v.afterPrimId+1);
    return id;
}

inline void assemble(SDFState& scene,std::vector<SdfBlock>& plan)
{
    int id=nextId(scene);
    for(auto& b:plan)
    {
        if(b.IsPanelSlot()) { b.First=b.Count=0; continue; }
        Recipe recipe(b);
        b.First=id;
        b.Count=int(recipe.shapes.size());
        for(auto& p:recipe.shapes) { p.id=id++; scene.primitives.push_back(p); }
    }
}
}

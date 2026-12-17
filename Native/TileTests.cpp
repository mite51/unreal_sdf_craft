#include "SdfNative.h"
#include "world.h"
#include "trees/tree_prefab.h"
#include <cstdio>
#include <chrono>
#include <fstream>
#include <sstream>
#include <vector>
#include <cstring>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <map>

// Rasterize the workshop from above at 10 cm spacing. Ignore tree cover,
// so it cannot mask a missing terrain partition or a gap at x=16.
static void checkWorkshopCoverage(const SdfTileView& view)
{
    constexpr int size=160;
    std::array<float,size*size> heights{};
    for (int i=0; i<view.IndexCount; i+=3)
    {
        const auto& a=view.Vertices[view.Indices[i]];
        if (a.Layers[1]==8) continue;
        const auto* p=a.Position;
        const auto* q=view.Vertices[view.Indices[i+1]].Position;
        const auto* r=view.Vertices[view.Indices[i+2]].Position;
        const float dx=q[0]-p[0], dz=q[2]-p[2], ex=r[0]-p[0], ez=r[2]-p[2];
        const float det=dx*ez-dz*ex;
        if (std::abs(det)<1.e-9f) continue;
        const int xmin=std::max(0,int((std::min({p[0],q[0],r[0]})-8)*10));
        const int zmin=std::max(0,int((std::min({p[2],q[2],r[2]})-16)*10));
        const int xmax=std::min(size-1,int((std::max({p[0],q[0],r[0]})-8)*10));
        const int zmax=std::min(size-1,int((std::max({p[2],q[2],r[2]})-16)*10));
        for (int z=zmin; z<=zmax; ++z) for (int x=xmin; x<=xmax; ++x)
        {
            const float u=8+(x+.5f)/10-p[0], v=16+(z+.5f)/10-p[2];
            const float b=(u*ez-v*ex)/det, c=(v*dx-u*dz)/det;
            if (b<-.0001f || c<-.0001f || b+c>1.0001f) continue;
            auto& h=heights[z*size+x];
            h=std::max(h,p[1]+b*(q[1]-p[1])+c*(r[1]-p[1]));
        }
    }
    const auto gaps=std::count(heights.begin(),heights.end(),0.f);
    printf("Workshop uncovered=%d of %d, ground at original camera=%.3f\n",int(gaps),size*size,heights[135*size+125]);
    printf("New camera ground %.3f\n",heights[159*size+142]);
    if (gaps) throw std::runtime_error("Workshop coverage incomplete");
}

void compareScene(SdfSession* session, const std::filesystem::path& file);

// A hanging skirt can pass a top-down coverage test. Check each edge
// subdivision against the same 17 lattice samples on both sides.
using CastleProfile=std::array<float,17>;
static CastleProfile castleProfile(const SdfTileView& mesh,float x)
{
    CastleProfile h{};
    for (int i=0;i<mesh.VertexCount;++i) {
        const auto& v=mesh.Vertices[i];
        const auto* p=v.Position;
        if (v.Layers[1]==8 || p[0]!=x || p[2]<0 || p[2]>16 || p[2]!=int(p[2])) continue;
        auto& y=h[int(p[2])];
        if (y && y!=p[1]) throw std::runtime_error("Multiple heights on castle edge");
        y=p[1];
    }
    return h;
}

static void checkCastleEdge(const SdfTileView& mesh,float x,bool west,const CastleProfile& h)
{
    unsigned knots=0;
    double length=0;
    for (int i=0;i<mesh.IndexCount;++i) {
        const auto& v=mesh.Vertices[mesh.Indices[i]];
        const auto* p=v.Position;
        if (v.Layers[1]==8 || (west ? p[0]>x : p[0]<x)) continue;
        if (p[0]!=x || p[2]<0 || p[2]>16) throw std::runtime_error("Castle edge overlaps terrain");
        int k=std::min(int(p[2]),15);
        float y=h[k]+(h[k+1]-h[k])*(p[2]-k);
        if (!h[k] || !h[k+1] || std::abs(y-p[1])>.0001f)
            throw std::runtime_error("Castle edge leaves the ground profile");
        if (p[2]==int(p[2])) knots|=1u<<int(p[2]);
        const auto* q=mesh.Vertices[mesh.Indices[i-i%3+(i+1)%3]].Position;
        if (q[0]==x) length+=std::abs(q[2]-p[2]);
    }
    if (knots!=0x1ffff || std::abs(length-16)>.0001)
        throw std::runtime_error("Incomplete or duplicate castle edge");
    printf("Castle ground edge %.6f m across all 17 lattice samples\n",length);
}

static void checkCastleJoins(SdfSession* session)
{
    // At x=-16 an ordinary chunk meets an adaptive one. At x=0 two
    // independently refined chunks meet across a streaming tile boundary.
    SdfTileView stats{}, parts[16]{};
    if (auto e=SdfBuildParts(session,-1,-5,0x0c,&stats,parts)) throw std::runtime_error(e);
    if (parts[2].AdaptiveCount || !parts[3].AdaptiveCount)
        throw std::runtime_error("Castle transition missing");
    const auto left=castleProfile(parts[2],48);
    checkCastleEdge(parts[2],48,false,left);
    checkCastleEdge(parts[3],48,true,left);
    const auto right=castleProfile(parts[3],64);
    checkCastleEdge(parts[3],64,false,right);
    if (auto e=SdfBuildParts(session,0,-5,1,&stats,parts)) throw std::runtime_error(e);
    if (!parts[0].AdaptiveCount) throw std::runtime_error("Castle neighbor missing");
    checkCastleEdge(parts[0],0,true,right);
}

static void checkParts(SdfSession* session)
{
    using A=SdfAction;
    const auto file=std::filesystem::absolute("mill-parts-test.sdf");
    SdfCommand cmd{};
    cmd.File=file.c_str();
    const SdfBlock wall{MillPart::Window,-11,-321,50,0};
    const SdfBlock roof{MillPart::RoofSlope,-11,-325,56,2};
    cmd.TileCount=1;
    cmd.TileX[0]=-1;
    cmd.TileZ[0]=-6;
    cmd.InitialBlocks=&wall;
    cmd.InitialCount=1;
    auto check=[&](A action,const SdfBlock* expected,bool success=true)
    {
        cmd.Action=action;
        SdfResult r{};
        const SdfBlock* current=nullptr;
        if(SdfEdit(session,&cmd,&r)!=success || SdfGetBlocks(session,&current)!=(expected?1:0) ||
           (expected && !(*current==*expected)))
            throw std::runtime_error(std::string("Mill part history: ")+r.Message);
    };
    check(A::Watermill,&wall);
    // Verify the GPU terrain buffer itself contains the prefab. Aim from
    // within the same chunk so no unloaded neighbour is needed for the ray.
    auto window=[&](bool present)
    {
        SdfTileView tile{},chunks[16]{};
        if(auto error=SdfBuildParts(session,-1,-6,0x8000,&tile,chunks))
            throw std::runtime_error(error);
        const auto& c=chunks[15];
        int glass=0;
        for(int i=0;i<c.VertexCount;++i) if(c.Vertices[i].Layers[0]==68) ++glass;
        const float eye[]={-11,-320.25f,51.5f},dir[]={0,-1,0};
        SdfPartHit hit{};
        const bool owns=SdfTracePart(session,eye,dir,&hit) && hit.Index==0;
        if((glass>0)!=present || owns!=present || !c.AdaptiveCount)
            throw std::runtime_error("Window SDF geometry and pick disagreed");
    };
    window(true);
    cmd.Origin[0]=-11; cmd.Origin[1]=51.5f; cmd.Origin[2]=-320.25f;
    cmd.Direction[2]=-1;
    check(A::Cut,&wall);
    window(false);
    check(A::Undo,&wall);
    window(true);
    cmd.Block={MillPart::Entry,-10,-321,51,2};
    check(A::PlacePart,&wall,false);
    // New panels fit inside one cell of depth. A mine must leave the other
    // half of the window and both the upper and lower courses pickable.
    SdfBlock panel{MillPart::Window,-11,-320,50,2,0,0,MillForm::Assembly};
    cmd.InitialBlocks=&panel;
    check(A::Watermill,&panel);
    const SdfBlock* blocks=nullptr;
    SdfGetBlocks(session,&blocks);
    auto cell=blocks[0];
    cell.X=-11; cell.Y=-321; cell.Z=51;
    auto edit=[&](A a,int count,bool success=true)
    {
        cmd.Action=a;
        SdfResult r{};
        if(SdfEdit(session,&cmd,&r)!=success || SdfGetBlocks(session,&blocks)!=count)
            throw std::runtime_error(std::string("Cell history: ")+r.Message);
    };
    auto verify=[&](int expected)
    {
        SdfTileView tile{},chunks[16]{};
        if(auto error=SdfBuildParts(session,-1,-6,0x8000,&tile,chunks))
            throw std::runtime_error(error);
        auto ray=[&](float x,float z)
        {
            const float eye[]={x,-321.5f,z},dir[]={0,1,0};
            SdfPartHit hit{};
            return SdfTracePart(session,eye,dir,&hit) ? hit.Index : -1;
        };
        if(ray(-10.7f,51.5f)!=expected || ray(-11.3f,51.5f)!=0 ||
           ray(-10.7f,50.5f)!=0 || ray(-10.7f,52.5f)!=0)
            throw std::runtime_error("Cell edit affected neighbouring window geometry");
    };
    verify(0);
    cmd.Block=cell;
    edit(A::MinePart,2);
    verify(-1);
    edit(A::MinePart,2,false);
    // A cut face must target the adjacent intact cell, not the cutter.
    const float inside[]={-10.5f,-320.4f,51.5f},left[]={-1,0,0};
    SdfPartHit side{};
    if(!SdfTracePart(session,inside,left,&side) || side.Index!=0 ||
       side.Cell[0]!=-12 || side.Cell[1]!=-321 || side.Cell[2]!=51)
        throw std::runtime_error("Exposed face lost original owner");
    cmd.Block.X=-12;
    edit(A::MinePart,3);
    const float other[]={-11.3f,-321.5f,51.5f},forward[]={0,1,0};
    if(SdfTracePart(session,other,forward,&side) && side.Index>=0)
        throw std::runtime_error("Second mine left window material");
    edit(A::Undo,2);
    verify(-1);
    edit(A::Undo,1);
    verify(0);
    edit(A::Redo,2);
    verify(-1);
    cmd.Block={MillPart::Wall,-11,-321,51,2,0,0,MillForm::Unit};
    edit(A::PlacePart,3);
    verify(2);
    edit(A::PlacePart,3,false);
    edit(A::Save,3);
    cmd.Block=blocks[2];
    edit(A::MinePart,2);
    verify(-1);
    edit(A::Load,3);
    verify(2);
    edit(A::Undo,2);
    cmd.Block=cell;
    edit(A::PlacePart,1);
    verify(0);
    cmd.Block=roof;
    edit(A::PlacePart,2);
    edit(A::PlacePart,2,false);
    // Two unit details can be authored in the same cell of the initial plan.
    // Replacing only the beam after mining the wall must survive a round trip.
    SdfBlock trim[]={{MillPart::Wall,-11,-321,51,0,0,0,MillForm::Unit},
                     {MillPart::Beam,-11,-321,51,0,0,0,MillForm::Unit}};
    cmd.InitialBlocks=trim;
    cmd.InitialCount=2;
    edit(A::Watermill,2);
    cmd.Block=blocks[0];
    edit(A::MinePart,3);
    cmd.Block=trim[1];
    edit(A::PlacePart,4);
    edit(A::Save,4);
    edit(A::Load,4);
    cmd.Block=blocks[3];
    edit(A::MinePart,3);
    // The four door panels should leave no residual shapes or cutter after
    // complete removal, even after saving and loading a partially mined door.
    SdfBlock door[4];
    for(int i=0;i<4;++i)
        door[i]={MillPart::Entry,-9+i%2,-325,50+i/2,0,0,0,MillForm::Unit};
    cmd.InitialBlocks=door;
    cmd.InitialCount=4;
    edit(A::Watermill,4);
    for(int i=3;i>=0;--i)
    {
        cmd.Block=blocks[i];
        cmd.Action=A::MinePart;
        SdfResult result{};
        if(!SdfEdit(session,&cmd,&result) || result.PrimitiveCount!=2+3*i ||
           SdfGetBlocks(session,&blocks)!=i)
            throw std::runtime_error("Door removal left residual primitives");
        if(i==3) { edit(A::Save,3); edit(A::Load,3); }
    }
    edit(A::Undo,1);
    edit(A::Redo,0);
    for(int part=0;part<int(MillPart::Count);++part)
        for(int turn=0;turn<4;++turn)
        {
            SdfBlock b{MillPart(part),-10,-321,51,turn};
            b.SelectForm();
            if(b.Form!=MillForm::Unit) continue;
            SdfPartLine lines[256];
            const int n=SdfPartOutline(&b,lines,256);
            if(n<=0 || n==256) throw std::runtime_error("Invalid unit preview");
            const int origin[]={b.X,b.Y,b.Z};
            for(int i=0;i<n;++i)
                for(const auto* end:{lines[i].A,lines[i].B})
                    for(int axis=0;axis<3;++axis)
                        if(end[axis]<origin[axis]-.001f || end[axis]>origin[axis]+1.001f)
                            throw std::runtime_error("Unit crosses grid boundary");
        }
    using P=MillPart;
    std::vector<SdfBlock> house;
    for(P part:{P::Plinth,P::Steps,P::Wall,P::Floor,P::Post,P::Beam,P::Window,P::Entry,P::RoofSlope})
        house.push_back({part,-8,-328,50,0,0,0,MillForm::House});
    cmd.InitialBlocks=house.data();
    cmd.InitialCount=int(house.size());
    edit(A::Watermill,9);
    edit(A::Save,9);
    edit(A::Load,9);
    int additions=0,cuts=0;
    for(int section=0;section<9;++section)
        for(int i=0;i<blocks[section].Count;++i)
        {
            SdfPartLine lines[64];
            bool cut=false;
            int n=SdfPrimitiveOutline(session,blocks[section].First+i,lines,64,&cut);
            if(blocks[section].Part==P::Steps ? n!=24 : (n!=12 && n!=52))
                throw std::runtime_error("Invalid house wireframe");
            if(cut) ++cuts; else ++additions;
        }
    if(cuts!=4 || additions!=122) throw std::runtime_error("Incorrect house operation counts");
    SdfTileView tile{},chunks[16]{};
    if(auto error=SdfBuildParts(session,-1,-6,0x8000,&tile,chunks))
        throw std::runtime_error(error);
    auto surface=[&](float x,float y,float z,bool down,P part)
    {
        const float eye[]={-8+x,-328+y,50+z},dir[]={0,down?0.f:-1.f,down?-1.f:0.f};
        SdfPartHit h{};
        if(!SdfTracePart(session,eye,dir,&h) || h.Index<0 || blocks[h.Index].Part!=part)
            throw std::runtime_error("Wrong surface at timber house joint");
        return h;
    };
    for(int side:{-1,1})
    {
        for(float x:{.4f,1.5f,2.5f,2.75f,3.f,3.35f})
        {
            auto hit=surface(side*x,0,11,true,P::RoofSlope);
            if(std::abs(hit.Point[2]-(59.1f+.3f*std::sqrt(2.f)-x))>.04f)
                throw std::runtime_error("Roof surface interrupted");
        }
        surface(side*2.75f,6,1,false,P::Post);
        surface(side*2.35f,6,.4f,false,P::Wall);
        surface(side*1.8f,4.05f,7.f,false,P::Wall);
    }
    surface(.5f,6,1.2f,false,P::Entry);
    // Check both storeys from the cavity. The glazing sits on intact plaster
    // and the interior cut must not erase the slab separating the rooms.
    for(float h:{1.43f,4.43f})
    {
        const auto inside=surface(1.875f,0,h,false,P::Wall);
        if(std::abs(inside.Point[1]+331.4f)>.03f)
            throw std::runtime_error("Window has a hole behind it");
        surface(1.875f,6,h,false,P::Window);
    }
    surface(0,0,4,true,P::Floor);
    surface(0,0,1,true,P::Plinth);
    // Keep the entire flight in one loaded chunk, well above the terrain.
    SdfBlock castle{P::Citadel,-14,-350,64,0,0,0,MillForm::House};
    cmd.InitialBlocks=&castle;
    cmd.InitialCount=1;
    edit(A::Watermill,1);
    edit(A::Save,1);
    edit(A::Load,1);
    SdfPartLine flight[160];
    bool subtract=false;
    if(blocks[0].Count!=10 || SdfPrimitiveOutline(session,blocks[0].First+2,flight,160,&subtract)!=150 || subtract)
        throw std::runtime_error("Castle steps must be one 24-tread solid");
    if(auto error=SdfBuildParts(session,-1,-6,0x8000,&tile,chunks))
        throw std::runtime_error(error);
    auto tread=[&](float x,int i) {
        float eye[]={x,-335.f+(i+.5f)/3.f,65.f},down[]={0,0,-1};
        SdfPartHit hit{};
        if(!SdfTracePart(session,eye,down,&hit) || hit.Index!=0)
            throw std::runtime_error("Missing stair pick");
        return hit.Point[2];
    };
    for(int i=0;i<24;++i)
        if(std::abs(tread(-4.5f,i)-(64.f-i/3.f))>.035f)
            throw std::runtime_error("Stair pitch changed");
    cmd.Block=blocks[0];
    cmd.Block.X=-5; cmd.Block.Y=-334; cmd.Block.Z=62;
    edit(A::MinePart,2);
    if(std::abs(tread(-4.5f,4)-62.f)>.035f || std::abs(tread(-3.5f,4)-(64.f-4.f/3))>.035f)
        throw std::runtime_error("Stair mining crossed a cell boundary");
    cmd.Block.Form=MillForm::Assembly;
    edit(A::PlacePart,1);
    if(std::abs(tread(-4.5f,4)-(64.f-4.f/3))>.035f)
        throw std::runtime_error("Stair repair failed");
    // Two upside-down unit stairs rise towards the open center of the gate.
    SdfBlock arch[]={{P::Steps,-4,-328,60,3,0,0,MillForm::Unit,2},
                     {P::Steps,-2,-328,60,1,0,0,MillForm::Unit,2}};
    cmd.InitialBlocks=arch;
    cmd.InitialCount=2;
    edit(A::Watermill,2);
    edit(A::Save,2);
    edit(A::Load,2);
    if(auto error=SdfBuildParts(session,-1,-6,0x8000,&tile,chunks))
        throw std::runtime_error(error);
    auto archHeight=[&](float x,int owner) {
        float eye[]={x,-327.5f,59.f},up[]={0,0,1};
        SdfPartHit hit{};
        if(!SdfTracePart(session,eye,up,&hit)) {
            if(owner==-1) return 0.f;
            throw std::runtime_error("Gate stair missing");
        }
        if(hit.Index!=owner) throw std::runtime_error("Incorrect gate stair owner");
        return hit.Point[2];
    };
    for(int i=0;i<4;++i) {
        float offset=(i+.5f)/4;
        for(int j=0;j<2;++j)
            if(std::abs(archHeight(j ? -1-offset : -4+offset,j)-(60.f+i*.25f))>.035f)
                throw std::runtime_error("Gate stairs face the wrong way");
    }
    archHeight(-2.5f,-1);
    cmd.Block=blocks[0];
    edit(A::MinePart,1);
    archHeight(-3.5f,-1);
    archHeight(-1.5f,0);
    cmd.Block=arch[0];
    edit(A::PlacePart,2);
    archHeight(-3.5f,1);
    // Generated cells participate in history without dirtying the SDF.
    SdfBlock hybrid[]={{P::Plinth,-8,-328,50,0,0,0,MillForm::House},
        {P::RoofSlope,-8,-328,50,0,0,0,MillForm::House,1},
        {P::Window,-10,-325,51,0,0,0,MillForm::Panel},
        {P::Entry,-8,-325,51,0,0,0,MillForm::Panel,3}};
    cmd.InitialBlocks=hybrid;
    cmd.InitialCount=4;
    edit(A::Watermill,4);
    for(int i:{2,3})
    {
        cmd.Block=blocks[i];
        cmd.Action=A::MinePart;
        SdfResult result{};
        if(!SdfEdit(session,&cmd,&result) || result.Chunks[0] || result.PrimitiveCount!=10 ||
           SdfGetBlocks(session,&blocks)!=4 || blocks[i].Form!=MillForm::Vacancy)
            throw std::runtime_error("Generated block remeshed terrain");
        edit(A::MinePart,4,false);
        edit(A::Save,4);
        edit(A::PlacePart,4);
        edit(A::PlacePart,4,false);
        edit(A::Load,4);
        if(blocks[i].Form!=MillForm::Vacancy) throw std::runtime_error("Missing vacancy");
        edit(A::Undo,4);
        if(!(blocks[i]==hybrid[i])) throw std::runtime_error("Missing panel variant");
    }
    std::filesystem::remove(file);
}

static void checkEditing(SdfSession* session)
{
    const auto file = std::filesystem::absolute("edit-test-v3.sdf");
    SdfCommand cmd{};
    cmd.File = file.c_str();
    cmd.TileCount = 2;
    cmd.TileX[0] = -1;
    cmd.TileZ[0] = cmd.TileZ[1] = -5;
    cmd.Origin[0] = .05f;
    cmd.Origin[1] = 115;
    cmd.Origin[2] = -306.5f;
    cmd.Direction[1] = -1;
    SdfResult result{};
    auto act = [&](SdfAction action)
    {
        cmd.Action = action;
        if (!SdfEdit(session,&cmd,&result)) throw std::runtime_error(result.Message);
        printf("action=%d floor=%.1f hit=%.3f dirty=%d primitives=%d voxels=%d\n",
            int(action),result.Floor,result.Hit[1],result.DirtyMask,result.PrimitiveCount,result.VoxelCount);
        return result;
    };
    auto rebuild = [&]()
    {
        for (int x : {-1,0})
        {
            SdfTileView view{};
            if (auto e=SdfBuild(session,x,-5,&view)) throw std::runtime_error(e);
            if (x==0) checkWorkshopCoverage(view);
            for (int i=0; i<view.IndexCount; ++i)
                if (view.Indices[i]>=unsigned(view.VertexCount)) throw std::runtime_error("Invalid adaptive index");
        }
    };
    using A = SdfAction;
    const int count = act(A::Workshop).PrimitiveCount;
    rebuild();
    const float original = act(A::Pick).Hit[1];
    cmd.Hour=17.75f;
    cmd.Paused=true;
    if (act(A::Torch).LampCount!=1 || act(A::Save).LampCount!=1 ||
        act(A::Mine).LampCount!=0 || act(A::Undo).LampCount!=1 ||
        act(A::Torch).LampCount!=0) throw std::runtime_error("Torch support or undo failed");
    cmd.Hour=5; cmd.Paused=false;
    auto loadedLights=act(A::Load);
    if (loadedLights.LampCount!=1 || !loadedLights.Paused || loadedLights.Hour!=17.75f ||
        act(A::Undo).LampCount!=0 || act(A::Redo).LampCount!=1 || act(A::Torch).LampCount!=0)
        throw std::runtime_error("Lighting persistence failed");
    if (act(A::Mine).VoxelCount != 1) throw std::runtime_error("Mine failed");
    SdfSetStreamWindow(session,8,-5,20);
    SdfSetStreamWindow(session,0,-5,20);
    if (act(A::Pick).Hit[1] >= original-.02f) throw std::runtime_error("Voxel still filled");
    act(A::Undo);
    if (std::abs(act(A::Pick).Hit[1]-original)>.02f) throw std::runtime_error("Undo failed");
    // A distant job must not evict the workshop's editable source columns.
    SdfSetStreamWindow(session,0,-5,4);
    SdfTileView distant{}, distantParts[16]{};
    if(auto e=SdfBuildParts(session,4,-9,1,&distant,distantParts)) throw std::runtime_error(e);
    auto cut = act(A::Cut);
    if (cut.DirtyMask != 3 || cut.PrimitiveCount != count+1) throw std::runtime_error("Seam invalidation failed");
    if (cut.Chunks[0]!=0x88 || cut.Chunks[1]!=0x11) throw std::runtime_error("Unexpected seam neighbours");
    // Query each side separately and repeat: continuation queries must not
    // clear dirty state or execute the modifying action again.
    const auto savedCmd=cmd;
    for(int t:{1,0,1})
    {
        cmd.TileCount=1;
        cmd.TileX[0]=savedCmd.TileX[t]; cmd.TileZ[0]=savedCmd.TileZ[t];
        const auto probe=act(A::QueryDirty);
        if(!probe.Valid || probe.Chunks[0]!=cut.Chunks[t]) throw std::runtime_error("Dirty continuation lost masks");
    }
    cmd=savedCmd;
    // Both sides of the seam remain visible but lose their dense blocks.
    SdfSetStreamWindow(session,8,-5,20);
    for(auto action : {A::Undo,A::Redo})
    {
        const auto history=act(action);
        if(history.Chunks[0]!=cut.Chunks[0] || history.Chunks[1]!=cut.Chunks[1])
            throw std::runtime_error("Evicted seam lost history invalidation");
    }
    SdfSetStreamWindow(session,0,-5,20);
    if(act(A::Pick).Hit[1]>original-.4f) throw std::runtime_error("Evicted cut not restored");
    SdfSetStreamWindow(session,0,-5,1);
    for (int t=0;t<2;++t)
    {
        SdfTileView stats{}, parts[16]{};
        if (auto e=SdfBuildParts(session,t-1,-5,cut.Chunks[t],&stats,parts)) throw std::runtime_error(e);
        printf("mask=%x adaptive=%d mesh=%.2f kernel=%.2f\n",cut.Chunks[t],stats.AdaptiveCount,stats.MeshMs,stats.KernelMs);
        if (!stats.AdaptiveCount || stats.AdaptiveCount>2) throw std::runtime_error("Unexpected adaptive work");
        for (int n=0;n<16;++n)
        {
            auto& v=parts[n];
            if (bool(v.IndexCount)!=bool(cut.Chunks[t] & (1<<n))) throw std::runtime_error("Wrong subset");
            for (int i=0;i<v.IndexCount;++i)
                if (v.Indices[i]>=unsigned(v.VertexCount)) throw std::runtime_error("Bad local index");
        }
    }
    rebuild();
    const float carved = act(A::Pick).Hit[1];
    if (carved > original-.4f) throw std::runtime_error("Cut failed");
    act(A::Save);
    act(A::Save);
    if (act(A::Load).DirtyMask) throw std::runtime_error("Unchanged save invalidated geometry");
    act(A::Undo);
    auto undo=act(A::Undo);
    if (undo.Chunks[0]!=cut.Chunks[0] || undo.Chunks[1]!=cut.Chunks[1])
        throw std::runtime_error("Undo invalidated unrelated chunks");
    if (std::abs(act(A::Pick).Hit[1]-original)>.02f) throw std::runtime_error("Cut undo failed");
    act(A::Redo);
    if (std::abs(act(A::Pick).Hit[1]-carved)>.02f) throw std::runtime_error("Redo failed");
    act(A::Add);
    const float added=act(A::Pick).Hit[1];
    if (added<carved+.5f) throw std::runtime_error("Refill failed");
    act(A::Raise);
    if (act(A::Pick).Hit[1]<added+.20f) throw std::runtime_error("Raise failed");
    act(A::Lower);
    act(A::Grow);
    act(A::Shrink);
    act(A::Rotate);
    act(A::Tilt);
    act(A::Paint);
    if (act(A::Load).PrimitiveCount!=count+1) throw std::runtime_error("Save count changed");
    rebuild();
    if (std::abs(act(A::Pick).Hit[1]-carved)>.02f) throw std::runtime_error("Reload failed");
    compareScene(session,file);
    cmd.Origin[0] = 32.05f;
    const float start = act(A::Pick).Hit[1];
    const float snapped = act(A::PreviewCut).Hit[0];
    if (std::round(snapped*4)!=snapped*4) throw std::runtime_error("Preview off grid");
    if (act(A::Cut).DirtyMask!=2) throw std::runtime_error("Internal border invalidation failed");
    rebuild();
    for (float x : {31.95f,32.05f})
    {
        cmd.Origin[0]=x;
        if (act(A::Pick).Hit[1] > start-.4f) throw std::runtime_error("Internal border cut failed");
    }
}

static std::array<float,65> edge(const SdfTileView& tile, float x)
{
    std::array<float,65> heights{};
    for (int i=0; i<tile.VertexCount; ++i)
    {
        const auto& v = tile.Vertices[i];
        if (v.Layers[1] == 8 || v.Position[0] != x) continue;
        int z = int(v.Position[2]);
        if (z >= 0 && z <= 64 && float(z) == v.Position[2])
            heights[z] = std::max(heights[z], v.Position[1]);
    }
    return heights;
}

static bool identical(const SdfTileView& a, const SdfTileView& b)
{
    return a.VertexCount == b.VertexCount && a.IndexCount == b.IndexCount &&
        std::memcmp(a.Vertices,b.Vertices,a.VertexCount*sizeof(SdfVertex)) == 0 &&
        std::memcmp(a.Indices,b.Indices,a.IndexCount*sizeof(uint32_t)) == 0;
}

// Compare against the independent, unfiltered height sampler linked into
// TileTests. Duplicate cap corners include both sides of the chunk seams.
static void checkMountain(const SdfTileView& tile, int tileZ)
{
    struct Corner { float height=0; int grass=0, snow=0; };
    Corner grid[65][65]{};
    int mixed=0, caps=0;
    for (int i=0;i<tile.VertexCount;++i)
    {
        const auto& v=tile.Vertices[i];
        if (v.Layers[1]==8 || v.UV[0]!=-2) continue;
        ++caps;
        int x=int(v.Position[0]), z=int(v.Position[2]);
        if (unsigned(x)>64 || unsigned(z)>64) throw std::runtime_error("Cap outside tile");
        Corner& c=grid[z][x];
        if (c.height && (c.height!=v.Position[1] || c.grass!=v.Blend[0] || c.snow!=v.Blend[1]))
            throw std::runtime_error("Height or finish discontinuity");
        c={v.Position[1],v.Blend[0],v.Blend[1]};
        if (c.grass>0 && c.grass<255) ++mixed;
    }
    if (caps!=64*64*6 || !mixed) throw std::runtime_error("Unexpected cap skirts or missing grass transition");
    double before=0,after=0;
    for (int x=1;x<64;++x)
        for (int z=1;z<64;++z)
        {
            auto original=[&](int dx,int dz){return terrainHeight(float(x-64+dx),float(z+64*tileZ+dz));};
            const float h=original(0,0);
            if (h<80) continue;
            for (int dx : {0,1})
            {
                int dz=1-dx;
                before+=std::abs(original(-dx,-dz)+original(dx,dz)-2*h);
                after+=std::abs(grid[z-dz][x-dx].height+grid[z+dz][x+dx].height-2*grid[z][x].height);
            }
        }
    printf("Mountain mixed grass vertices %d, ridge second differences %.2f -> %.2f\n",mixed,before,after);
    if (!(after<before)) throw std::runtime_error("No reduction in alpine ridge jaggedness");
}

// Check the coarse topology independently of the coarsener. Every internal
// edge is shared, every boundary edge is one metre and the projected area
// covers the tile. Sample the resulting surface at all original grid points.
static std::array<float,65*65> checkHorizon(const SdfTileView& mesh)
{
    std::array<float,65*65> heights{};
    std::map<std::pair<int,int>,int> edges;
    int area=0;
    for(int i=0;i<mesh.IndexCount;i+=3)
    {
        int x[3],z[3],key[3];
        float h[3];
        for(int j=0;j<3;++j)
        {
            const auto index=mesh.Indices[i+j];
            if(index>=unsigned(mesh.VertexCount)) throw std::runtime_error("Bad horizon index");
            const auto* p=mesh.Vertices[index].Position;
            x[j]=int(p[0]); z[j]=int(p[2]); h[j]=p[1];
            if(x[j]<0 || x[j]>64 || z[j]<0 || z[j]>64 || x[j]!=p[0] || z[j]!=p[2])
                throw std::runtime_error("Invalid horizon lattice");
            key[j]=z[j]*65+x[j];
        }
        for(int j=0;j<3;++j) ++edges[std::minmax(key[j],key[(j+1)%3])];
        auto side=[&](int a,int b,int u,int v){
            return (z[b]-z[a])*(u-x[a])-(x[b]-x[a])*(v-z[a]);
        };
        int twice=side(0,1,x[2],z[2]);
        if(twice<=0) throw std::runtime_error("Inverted horizon triangle");
        area+=twice;
        for(int u=*std::min_element(x,x+3);u<=*std::max_element(x,x+3);++u)
            for(int v=*std::min_element(z,z+3);v<=*std::max_element(z,z+3);++v)
            {
                int a=side(1,2,u,v),b=side(2,0,u,v),c=side(0,1,u,v);
                if(a>=0 && b>=0 && c>=0) heights[v*65+u]=(a*h[0]+b*h[1]+c*h[2])/twice;
            }
    }
    int boundary=0;
    for(auto [edge,count]:edges)
    {
        int a=edge.first,b=edge.second;
        if(count==2) continue;
        if(count!=1 || !((b-a==1 && (a/65==0 || a/65==64)) || (b-a==65 && (a%65==0 || a%65==64))))
            throw std::runtime_error("Open edge in horizon");
        ++boundary;
    }
    if(boundary!=256 || area!=8192) throw std::runtime_error("Incomplete horizon");
    return heights;
}

static void checkForest(SdfSession* s)
{
    const SdfTree* trees=nullptr;
    int count=0;
    auto start=std::chrono::steady_clock::now();
    if (auto e=SdfCatalog(s,&trees,&count)) throw std::runtime_error(e);
    printf("Catalog %d in %.2f ms\n",count,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
    if (count!=115) throw std::runtime_error("Incomplete catalog");
    int64_t detailed=0,distant=0;
    for (int i=0;i<count;++i)
    {
        auto& t=trees[i];
        detailed+=t.Near.IndexCount/3;
        distant+=t.Far.IndexCount/3;
        if (!t.Cells || !t.Far.IndexCount || t.Far.IndexCount>t.Near.IndexCount) throw std::runtime_error("Invalid prefab");
        for (auto* lod : {&t.Near,&t.Far})
        {
            float bottom=0;
            for (int j=0;j<lod->IndexCount;++j)
            {
                const auto& v=lod->Vertices[lod->Indices[j]];
                if (v.Layers[0]<4) bottom=std::min(bottom,v.Position[1]);
            }
            if (t.Height>=4 && bottom> -1.f) throw std::runtime_error("Trunk above shaped cap floor");
        }
    }
    printf("Catalog triangles %lld near, %lld distant\n",(long long)detailed,(long long)distant);
    if (distant>=detailed) throw std::runtime_error("No forest LOD reduction");
    int reduced=0;
    for(int x:{-15,-8,-2,2,7,14})
    {
        SdfTileView far{},full{};
        if(auto e=SdfBuildHorizon(s,x,-5,&far)) throw std::runtime_error(e);
        if(!far.IndexCount) continue;
        const auto heights=checkHorizon(far);
        if(auto e=SdfBuild(s,x,-5,&full)) throw std::runtime_error(e);
        for(int i=0;i<full.VertexCount;++i)
        {
            const auto* p=full.Vertices[i].Position;
            const bool boundary=p[0]==0 || p[0]==64 || p[2]==0 || p[2]==64;
            if(std::abs(heights[int(p[2])*65+int(p[0])]-p[1])>(boundary?.0001f:.1801f))
                throw std::runtime_error("Horizon elevation mismatch");
        }
        printf("Horizon x=%d triangles=%d original=%d\n",x,far.IndexCount/3,full.IndexCount/3);
        if(far.IndexCount<full.IndexCount) ++reduced;
    }
    if(!reduced) throw std::runtime_error("No horizon simplification");
    SdfTileView tile{};
    if (auto e=SdfBuild(s,0,-5,&tile)) throw std::runtime_error(e);
    if (tile.TreeVertices) throw std::runtime_error("Duplicate procedural mesh");
    auto snapshot=[&]()
    {
        if (auto e=SdfForest(s,0,-5,&trees,&count)) throw std::runtime_error(e);
        std::vector<SdfTree> result(trees,trees+count);
        return result;
    };
    auto before=snapshot();
    // Only count roots inside this tile. Crowns may be present in both tiles.
    // The original layout also scattered five more bushes here.
    std::vector<std::pair<int,int>> shrubs;
    for (const auto& tree : before)
        if (tree.Slot / (AGE_COUNT * TreePrefabs::variations) == TREE_BUSH &&
            tree.X >= 0 && tree.X < 64 && tree.Z >= -320 && tree.Z < -256)
            shrubs.emplace_back(tree.X, tree.Z);
    std::sort(shrubs.begin(), shrubs.end());
    const std::vector<std::pair<int,int>> edgeShrubs{{16,-291},{41,-287},{47,-279},{60,-292}};
    if (shrubs != edgeShrubs) throw std::runtime_error("Forest edge shrub placement changed");
    SdfCommand cmd{};
    auto path=std::filesystem::absolute("forest-v4.sdf");
    cmd.File=path.c_str();
    cmd.Direction[1]=-1;
    auto act=[&](SdfAction a)
    {
        SdfResult r{};
        cmd.Action=a;
        if (!SdfEdit(s,&cmd,&r)) throw std::runtime_error(r.Message);
    };
    for (size_t i=0;i<before.size();++i)
    {
        auto& t=before[i];
        if (t.X<3 || t.X>60 || t.Z<-317 || t.Z>-260 || t.Height<4) continue;
        cmd.Origin[0]=t.X+.5f; cmd.Origin[1]=float(t.Y+35); cmd.Origin[2]=t.Z+.5f;
        act(SdfAction::Mine);
        auto after=snapshot();
        if (!after[i].Damage) { act(SdfAction::Undo); continue; }
        SdfTileView edited{};
        if(SdfBuildHorizon(s,0,-5,&edited) || edited.IndexCount)
            throw std::runtime_error("Simplified an edited tile");
        if (after[i].Cells!=t.Cells-1 || !after[i].Near.IndexCount) throw std::runtime_error("Damage mismatch");
        for (size_t j=0;j<before.size();++j)
            if (j!=i && after[j].Damage) throw std::runtime_error("Unrelated tree changed");
        act(SdfAction::Save);
        act(SdfAction::Undo);
        if (snapshot()[i].Damage) throw std::runtime_error("Tree undo failed");
        act(SdfAction::Load);
        if (snapshot()[i].Damage!=after[i].Damage) throw std::runtime_error("Tree load failed");
        std::ifstream saved(path);
        std::string line;
        auto legacy=std::filesystem::absolute("forest-v3.sdf");
        std::ofstream older(legacy);
        bool voxel=false;
        while (std::getline(saved,line))
        {
            if (voxel && (line.empty() || line.rfind("LIGHTING ",0)==0)) break;
            if (line=="MINECRAFTSDF 4") line="MINECRAFTSDF 3";
            if (voxel)
            {
                std::istringstream row(line);
                int x,y,z,mat,afterId,owner;
                if (!(row>>x>>y>>z>>mat>>afterId>>owner) || !owner) throw std::runtime_error("Missing mined owner");
                older<<x<<" "<<y<<" "<<z<<" "<<mat<<" "<<afterId<<"\n";
            }
            else older<<line<<"\n";
            if (line=="VOXELS 1") voxel=true;
        }
        older.close();
        cmd.File=legacy.c_str();
        act(SdfAction::Load);
        if (!voxel || snapshot()[i].Damage!=after[i].Damage) throw std::runtime_error("v3 recovery failed");
        // An old procedural world remains loadable via SdfProcedural, but must
        // never be replayed silently on a different arrangement of trees.
        const auto oldSlot=std::filesystem::absolute("edit-test-v3.sdf");
        cmd.File=oldSlot.c_str();
        cmd.Action=SdfAction::Load;
        SdfResult rejected{};
        if (SdfEdit(s,&cmd,&rejected) || snapshot()[i].Damage!=after[i].Damage)
            throw std::runtime_error("Layout mismatch changed the forest");
        SdfTree sample{};
        auto out=std::filesystem::absolute("lab.treebake");
        if (auto e=SdfRecipe(s,10,137,out.c_str(),&sample)) throw std::runtime_error(e);
        const SdfGuide* lines=nullptr;
        float biome[4]{};
        if (SdfGuides(s,&lines,t.X,t.Z,biome)<=0 || !sample.Cells || !std::filesystem::file_size(out))
            throw std::runtime_error("Tree Lab preview failed");
        int visible=0, loaded=0;
        for (int x=-2;x<=2;++x) for (int z=-7;z<=-3;++z)
        {
            uint16_t mask=0;
            for (int n=0;n<16;++n)
            {
                const int dx=x*4+n%4-1,dz=z*4+n/4+19;
                if (dx*dx+dz*dz<=64) { mask|=1<<n; ++loaded; }
            }
            if (!mask) continue;
            SdfTileView parts[16]{};
            if (auto e=SdfBuildParts(s,x,z,mask,&tile,parts)) throw std::runtime_error(e);
            visible+=SdfVisibleChunks(s,x,z);
        }
        printf("Hillside radius 8 %d sources, %d visible with trees\n",loaded,visible);
        if (loaded!=197 || visible!=27) throw std::runtime_error("Forest edge visibility mismatch");
        printf("Forest %zu trees, mined (%d,%d,%d) slot %d, %d cells retained\n",before.size(),t.X,t.Y,t.Z,t.Slot,after[i].Cells);
        // The packaged prefab scene includes the carved bridge basin.
        act(SdfAction::Workshop);
        checkCastleJoins(s);
        // Remove one quarter of the two-block-wide oak. A longitudinal
        // face must keep the same UV at each height along the same fibre.
        if (auto e=SdfBuild(s,-1,-5,&tile)) throw std::runtime_error(e);
        cmd.Origin[0]=-29.5f; cmd.Origin[1]=52.5f; cmd.Origin[2]=-307;
        cmd.Direction[1]=0; cmd.Direction[2]=1;
        act(SdfAction::Mine);
        if (auto e=SdfBuild(s,-1,-5,&tile)) throw std::runtime_error(e);
        if (auto e=SdfForest(s,-1,-5,&trees,&count)) throw std::runtime_error(e);
        int splits=0;
        for (int j=0;j<count;++j) if (trees[j].X==-30 && trees[j].Z==-300) {
            const auto& mesh=trees[j].Near;
            for (int n=0;n<mesh.IndexCount;++n) {
                const auto& a=mesh.Vertices[mesh.Indices[n]];
                if (a.Layers[2]!=3 || a.Layers[0]<4 || a.Layers[0]>5) continue;
                const auto& b=mesh.Vertices[mesh.Indices[n-n%3+(n+1)%3]];
                if (a.Position[0]!=b.Position[0] || a.Position[2]!=b.Position[2] ||
                    a.Position[1]==b.Position[1]) continue;
                if (a.UV[0]!=b.UV[0] || a.UV[1]!=b.UV[1])
                    throw std::runtime_error("End grain repeated along split wood");
                ++splits;
            }
        }
        if (!splits) throw std::runtime_error("Missing longitudinal cut on large oak");
        printf("Continuous grain on %d vertical split edges\n",splits);
        return;
    }
    throw std::runtime_error("No mineable tree");
}

#include "LightBricks.h"
#include "BasinGrid.h"

static void checkBasin()
{
    // Thin divider, then a submerged passage, then a sealed divider again.
    for(int gap:{0,1,0})
    {
        BasinGrid g(10,8);
        float a[]={0,0,12}, b[]={0,8,12}, c[]={10,8,12}, d[]={10,0,12};
        g.triangle(a,b,c); g.triangle(a,c,d);
        float low=gap?16.f:12.f;
        float e[]={3,0,low}, f[]={3,8,low}, h[]={3,0,22}, i[]={3,8,22};
        g.triangle(e,f,i); g.triangle(e,i,h);
        g.fill();
        if(g.wet(1,4)!=bool(gap) || g.wet(6,4,11) || !g.wet(6,4,13) ||
           g.surface!=(gap?80:56)) throw std::runtime_error("Water connectivity failed");
    }
    BasinGrid edge(10,8);
    edge.open=true;
    for(int y=0;y<8;y++) edge.exclude(3,y);
    edge.fill();
    if(edge.wet(2,4) || edge.surface!=48) throw std::runtime_error("Unloaded boundary leaked");
    BasinGrid solid(10,8);
    float a[]={0,0,16}, b[]={10,0,16}, c[]={10,8,16}, d[]={0,8,16};
    solid.triangle(a,b,c); solid.triangle(a,c,d);
    solid.fill();
    if(solid.surface) throw std::runtime_error("Buried spring leaked");
}
static void checkLight()
{
    using namespace Cave;
    Field f;
    std::array<Brick,5> row{};
    for(int x=0;x<5;x++)
    {
        auto& b=row[x];
        float a[]={0,0,10.2f},c[]={16,16,10.2f},d[]={16,0,10.2f},e[]={0,16,10.2f};
        b.triangle(a,c,d); b.triangle(a,c,e);
        f.change({x,0},&b);
    }
    auto verify=[&](){
        f.solve();
        std::vector<std::vector<Light>> snapshot;
        for(auto [k,b]:f.live)
        {
            snapshot.emplace_back(b->cells,b->cells+Brick::Count);
            f.dirty.insert(k);
        }
        f.solve();
        int i=0;
        for(auto [k,b]:f.live) if(std::memcmp(snapshot[i++].data(),b->cells,sizeof b->cells))
            throw std::runtime_error("Incremental light mismatch");
    };
    verify();
    auto& b=row[2];
    int i=8*256+8*16;
    if(b.cells[i].sky) throw std::runtime_error("Sealed roof leak");
    b.roof[128]=0; b.blocked[i+256]=b.blocked[i+512]=0;
    f.change({2,0},&b); verify();
    if(b.cells[i].sky!=15 || row[1].cells[i+15].sky!=14) throw std::runtime_error("Shaft seam failed");
    b.roof[128]=10; b.blocked[i+256]=16; b.blocked[i+512]=32;
    float a[]={1.1f,8,0},c[]={1.1f,9,10},d[]={1.1f,8,10},e[]={1.1f,9,0};
    b.triangle(a,c,d); b.triangle(a,c,e);
    f.sources={{32,8,8},{45,8,8}};
    f.change({2,0},&b); verify();
    if(b.cells[i].sky || b.cells[i+1].torch!=10) throw std::runtime_error("Thin wall or bend failed");
    f.sources.erase(f.sources.begin()); f.change({2,0},&b); verify();
    if(b.cells[i].torch || b.cells[i+13].torch!=13) throw std::runtime_error("Torch removal failed");
    f.change({2,0},nullptr); verify();
    if(row[3].cells[i].torch) throw std::runtime_error("Unloaded light leak");
    // Open the end of a roofed passage at a chunk boundary. Direct sky
    // can enter but diffuse torch fill must not wrap onto the outer face.
    auto& outside=row[3];
    std::fill_n(outside.roof,256,0);
    std::fill_n(outside.blocked,Brick::Count,0);
    f.sources={{46,8,8}};
    f.change({2,0},&b);
    f.change({3,0},&outside);
    verify();
    if(b.cells[i+15].torch!=12 || !b.cells[i+15].sky || outside.cells[i].torch)
        throw std::runtime_error("Cave fill crossed the entrance");
    f.sources={{48,8,8}};
    f.change({2,0},&b);
    f.change({3,0},&outside);
    verify();
    if(outside.cells[i+1].torch!=12) throw std::runtime_error("Outdoor torch lost its fill");
    puts("Incremental sky and torch channels match full refill");
}

void checkCaveMesh(SdfSession*);
int main()
{
    checkLight();
    checkBasin();
    auto* gpu = SdfCreate(0);
    auto* cpu = SdfCreate(-1);
    SdfTileView a{}, b{};
    std::array<float,65> left{};
    for (auto x : {-1, 0, -1, 10, -1})
    {
        if (auto error = SdfBuild(gpu, x, -5, &a)) { puts(error); return 1; }
        printf("x=%d vertices=%d indices=%d generated=%d resident=%d\n",
               x,a.VertexCount,a.IndexCount,a.Generated,a.Resident);
        if (!a.VertexCount || !a.IndexCount || a.IndexCount%3 || a.Resident > 484) return 2;
        for (int i=0;i<a.IndexCount;++i) if (a.Indices[i] >= unsigned(a.VertexCount)) return 3;
        if (x == 0 && a.Generated != 24) return 4;
        if (x == -1 && a.Resident == 60 && a.Generated != 0) return 5;
        if (x == -1 && a.Resident == 36 && a.Generated != 36) return 6;
        if (x == -1) left = edge(a,64);
        if (x == 0)
        {
            auto right = edge(a,0);
            for (int z=0; z<=64; ++z)
                if (left[z] <= 0 || left[z] != right[z])
                {
                    printf("Seam mismatch at z=%d: %f vs %f\n", z, left[z], right[z]);
                    return 9;
                }
        }
        if (x == 10) continue;
        if (auto error = SdfBuild(cpu, x, -5, &b)) { puts(error); return 7; }
        if (!identical(a,b)) return 8;
    }
    // Replay the packaged camera path against the serial CPU generator and
    // mesher, including the dense forest and both alpine neighbors.
    constexpr int trace[][2] = {{-1,-5},{0,-5},{-1,-6},{0,-6},{-1,-4},{-2,-5},
                                 {0,-4},{-2,-6},{-2,-4},{1,-5},{1,-6},{1,-4},{-1,-7}};
    for (auto& [x,z] : trace)
    {
        if (auto error = SdfBuild(gpu,x,z,&a)) { puts(error); return 10; }
        if (auto error = SdfBuild(cpu,x,z,&b)) { puts(error); return 11; }
        if (x==-1 && (z==-6 || z==-7))
        {
            try { checkMountain(a,z); }
            catch (const std::exception& e) { puts(e.what()); return 19; }
        }
        if (!identical(a,b))
        {
            printf("Parallel mesh mismatch at %d,%d\n",x,z);
            return 12;
        }
        // Compare borrowed partition buffers against a separately built flat
        // tile, including offsets and local indices on repeated builds.
        SdfTileView summary{},parts[16]{};
        if (auto error=SdfBuildParts(gpu,x,z,0xffff,&summary,parts)) { puts(error); return 13; }
        if (summary.VertexCount!=b.VertexCount || summary.IndexCount!=b.IndexCount ||
            summary.TreeVertices!=b.TreeVertices || summary.Vertices || summary.Indices) return 14;
        int v=0,i=0;
        for (const auto& part:parts)
        {
            if (v+part.VertexCount>b.VertexCount || i+part.IndexCount>b.IndexCount) return 15;
            if (part.VertexCount && std::memcmp(part.Vertices,b.Vertices+v,part.VertexCount*sizeof(SdfVertex))) return 16;
            for (int j=0;j<part.IndexCount;++j)
                if (part.Indices[j]>=unsigned(part.VertexCount) || part.Indices[j]+v!=b.Indices[i++]) return 17;
            v+=part.VertexCount;
        }
        if (v!=b.VertexCount || i!=b.IndexCount) return 18;
    }
    puts("All streamed tile vertex and index buffers match the serial CPU oracle");
    try {
        checkEditing(gpu); checkCaveMesh(gpu);
        auto* forest=SdfCreate(0); checkForest(forest); SdfDestroy(forest);
        auto* mill=SdfCreate(0); checkParts(mill); SdfDestroy(mill);
    }
    catch (const std::exception& e) { puts(e.what()); return 13; }
    SdfDestroy(cpu);
    SdfDestroy(gpu);
}

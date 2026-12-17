#include "SdfNative.h"
#include <cuda_runtime.h>
#include "source_jobs.h"
#include "Clip.h"
#include "Remesh.h"
#include "AdaptiveWorker.h"
#include "StreamEdits.h"
#include "terrain_mesh.h"
#include "sdf_editor.h"
#include "sdf_scenes.h"
#include "WatermillSdf.h"
#include "sdf/SDFEval.cuh"
#include "trees/forest_library.h"
#include "trees/tree_placement.h"
#include <deque>
#include <fstream>
#include <iomanip>
#include <set>
#include <map>
#include <cstdio>

#include <chrono>
#include <array>
#include <execution>
#include <exception>
#include <cstring>
#include <cstdlib>
#include <thread>
#include <string>
#include <stdexcept>

using Clock = std::chrono::steady_clock;

extern thread_local bool SdfReadOnlyTrees;

struct ChunkMesh
{
    std::vector<Vertex> Vertices;
    std::vector<uint32_t> Indices;
    uint32_t Base = 0, First = 0, Trees = 0;
    std::exception_ptr Failure;
};

using Lamps = std::vector<SdfLamp>;
using Blocks = std::vector<SdfBlock>;
struct SceneExtras
{
    Lamps Lights;
    std::shared_ptr<const Blocks> Parts;
};
struct GeometryPool;
void destroyGeometry(GeometryPool*);
int transferGeometry(GeometryPool*&,void*,int,World&,int,int,ClipBatch&,const SdfTileView*,bool,uint32_t,SdfTransfer*);
struct SdfSession
{
    GeometryPool* Geometry=nullptr;
    ClipBatch Clips;
    RemeshCache History;
    GpuPacing Pacing;
    explicit SdfSession(bool adaptivePacing) : Pacing(adaptivePacing) {}
    std::unique_ptr<ChunkSDFEngine> SecondEngine;
    bool SerialOnly=false;
    int WindowX=0,WindowZ=0,WindowRadius=0;
    SdfDirtyColumns Invalidated;
    std::map<std::pair<int,int>,uint16_t> BuiltTiles;
    bool SparseSources=false;
    Lamps Lights;
    std::shared_ptr<const Blocks> Building,InitialParts;
    std::deque<SceneExtras> Past,Future;
    int Device;
    std::unique_ptr<TreePrefabs::Library> Library;
    std::vector<SdfTree> Trees;
    std::deque<TreePrefabs::Bake> Damaged;
    std::vector<SdfGuide> Guides;
    struct Replacement { uint64_t Hash=0; TreePrefabs::Bake Mesh; };
    std::map<std::pair<int,int>,Replacement> Replacements;
    SDFEditor Editor;
    std::unique_ptr<SourceJobs> Jobs;
    std::array<ChunkMesh,16> Parts;
    std::vector<SdfVertex> Vertices;
    std::vector<uint32_t> Indices;
    std::string Error;
};

int SdfTransferTile(SdfSession* s,void* device,int x,int z,const SdfTileView* parts,bool verify,SdfTransfer* out)
{
    return SdfTransferEditTile(s,device,x,z,parts,verify,0,out);
}

int SdfTransferEditTile(SdfSession* s,void* device,int x,int z,const SdfTileView* parts,bool verify,
                        uint32_t heldSlots,SdfTransfer* out)
{
    if(!s || !device || !parts || !out || s->Device<0) return -1;
    *out={};
    return transferGeometry(s->Geometry,device,s->Device,s->Editor.land.terrain,x,z,s->Clips,parts,verify,heldSlots,out);
}

SdfSession* SdfCreate(int Device)
{
    const char* setting=std::getenv("SDF_GPU_PACING");
    auto* session = new SdfSession(!setting || std::strcmp(setting,"0")!=0);
    session->Device = Device;
    session->Editor.land.state.treeLayout = TreeLayout::Procedural;
    return session;
}

bool SdfTryLimitFrame(SdfSession* session)
{
    return session && session->Device>=0 && session->Pacing.tryLimitFrame();
}

void SdfGpuFrame(SdfSession* session,float ms,SdfPacingStats* stats)
{
    if (!session || !stats) return;
    auto& pacing=session->Pacing;
    stats->TargetUs=pacing.publish(ms,GpuPacing::nowMs());
    pacing.collect(stats->Rounds,stats->RequestedUs);
}

void SdfDestroy(SdfSession* session)
{
    if (session && session->Device >= 0) cudaSetDevice(session->Device);
    if(session) destroyGeometry(session->Geometry);
    delete session;
}

namespace
{
namespace TP=TreePrefabs;
SdfTree describe(const TP::Bake& bake,int slot)
{
    SdfTree t{};
    t.Slot=slot;
    t.Seed=bake.recipe.seed;
    t.Cells=int(bake.cells.size());
    t.Height=bake.skeleton.height;
    std::copy_n(bake.skeleton.leafTint,3,t.Tint);
    static_assert(sizeof(SdfVertex)==sizeof(Vertex));
    t.Near.Vertices=t.Far.Vertices=reinterpret_cast<const SdfVertex*>(bake.vertices.data());
    t.Near.VertexCount=t.Far.VertexCount=int(bake.vertices.size());
    t.Near.Indices=bake.nearIndices.data();
    t.Far.Indices=bake.farIndices.data();
    t.Near.IndexCount=int(bake.nearIndices.size());
    t.Far.IndexCount=int(bake.farIndices.size());
    return t;
}
}

const char* SdfCatalog(SdfSession* s,const SdfTree** trees,int* count)
{
    if (!s || !trees || !count || !s->Editor.land.terrain.chunks.empty()) return "Select the forest before streaming";
    try
    {
        auto lib=std::make_unique<TP::Library>();
        std::vector<int> slots;
        for (int i=0;i<TP::slotCount;++i)
            if (TP::supported(i/20,(i/5)%4)) slots.push_back(i);
        std::array<std::exception_ptr,TP::slotCount> failures{};
        std::for_each(std::execution::par,slots.begin(),slots.end(),[&](int i)
        {
            try { (*lib)[i]=TP::generate(TP::catalogRecipe(i/20,(i/5)%4,i%5)); }
            catch (...) { failures[i]=std::current_exception(); }
        });
        s->Trees.clear();
        for (int i:slots)
        {
            if (failures[i]) std::rethrow_exception(failures[i]);
            s->Trees.push_back(describe((*lib)[i],i));
        }
        s->Library=std::move(lib);
        s->Editor.land.terrain.trees.prefabs=s->Library.get();
        s->Editor.land.state.treeLayout=TreeLayout::PrefabsV1;
        *trees=s->Trees.data();
        *count=int(s->Trees.size());
        return nullptr;
    }
    catch (const std::exception& e) { s->Error=e.what(); return s->Error.c_str(); }
}

const char* SdfRecipe(SdfSession* s,int slot,uint32_t seed,const wchar_t* output,SdfTree* tree)
{
    if (!s || !tree || slot<0 || slot>=TP::slotCount) return "Invalid catalog slot";
    try
    {
        auto recipe=TP::catalogRecipe(slot/20,(slot/5)%4,slot%5);
        recipe.seed=seed;
        s->Damaged.clear();
        const auto& bake=s->Damaged.emplace_back(TP::generate(recipe));
        if (output) TP::save(bake,output);
        *tree=describe(bake,slot);
        return nullptr;
    }
    catch (const std::exception& e) { s->Error=e.what(); return s->Error.c_str(); }
}

int SdfGuides(SdfSession* s,const SdfGuide** guides,int x,int z,float* biome)
{
    if (!s || s->Damaged.empty() || !guides || !biome) return 0;
    const auto& tree=s->Damaged.back().skeleton;
    const auto b=sampleTreeBiome(x,z,int(std::floor(terrainHeight(float(x),float(z))))+1);
    biome[0]=b.temperature; biome[1]=b.moisture; biome[2]=b.forest; biome[3]=treeSuitability(tree.species,b);
    auto& lines=s->Guides;
    lines.clear();
    for (const auto& seg:tree.segments)
        for (uint32_t i=1;i<seg.nodeCount;++i)
        {
            auto a=tree.nodes[seg.firstNode+i-1], c=tree.nodes[seg.firstNode+i];
            lines.push_back({{a.p.x,a.p.y,a.p.z},{c.p.x,c.p.y,c.p.z},a.r,int(seg.kind)});
        }
    for (const auto& c:tree.clumps)
        lines.push_back({{c.center.x,c.center.y,c.center.z},{c.radii.x,c.radii.y,c.radii.z},0,3});
    *guides=lines.data();
    return int(lines.size());
}

// Reference --baseline --forest-arrival uses the original 70 degree vertical
// field of view and full-height source boxes, independent of foliage LOD.
int SdfVisibleChunks(SdfSession* s,int x,int z)
{
    const auto view=hillsideView(50);
    const auto vp=perspective(70.f*.01745329f,1280.f/720.f,.1f,424.8f)*
        lookDir(view.eye,view.target-view.eye,{0,1,0});
    int count=0;
    for (int i=0;i<16;++i)
    {
        const int cx=x*4+i%4,cz=z*4+i/4;
        if ((cx-1)*(cx-1)+(cz+19)*(cz+19)>64) continue;
        const auto* c=s->Editor.land.terrain.find(cx,cz);
        if (!c || c->prefabTrees.empty()) continue;
        bool visible=true;
        for (int j=0;j<6;++j)
        {
            float p[4];
            for (int k=0;k<4;++k)
                p[k]=(j==4 ? 0.f : vp.m[k*4+3]) + ((j&1)?-1.f:1.f)*vp.m[k*4+j/2];
            const float d=p[0]*((cx+(p[0]>=0))*16)+p[1]*(p[1]>=0?CHUNK_HEIGHT:0)+
                          p[2]*((cz+(p[2]>=0))*16)+p[3];
            if (d<0) { visible=false; break; }
        }
        count+=visible;
    }
    return count;
}

const char* SdfForest(SdfSession* s,int x,int z,const SdfTree** trees,int* count)
{
    return SdfForestRegion(s,x,z,0xffff,trees,count);
}

const char* SdfForestRegion(SdfSession* s,int x,int z,uint16_t mask,const SdfTree** trees,int* count)
{
    if (!s || !s->Library || !trees || !count) return "Missing prefab catalog";
    try
    {
        auto& land=s->Editor.land;
        s->Damaged.clear();
        s->Trees.clear();
        for (auto it=s->Replacements.begin();it!=s->Replacements.end();)
        {
            const auto& [px,pz]=it->first;
            if (std::abs(px-x*64-32)>256 || std::abs(pz-z*64-32)>256) it=s->Replacements.erase(it);
            else ++it;
        }
        std::set<std::pair<int,int>> seen;
        for (int i=0;i<16;++i)
        {
            if (!(mask & (1<<i))) continue;
            auto* chunk=land.terrain.find(x*4+i%4,z*4+i/4);
            if (!chunk) return "Unloaded forest tile";
            for (const auto& k:chunk->prefabTrees)
            {
                if (!seen.emplace(k.x,k.z).second) continue;
                const int slot=TP::slot(k);
                const auto& bake=(*s->Library)[slot];
                const auto box=TP::bounds(k,bake.skeleton);
                auto info=describe(bake,slot);
                if (land.state.hasTreeEdit(box.lo,box.hi))
                {
                    std::vector<TP::Cell> kept;
                    uint64_t h=0;
                    for (const auto& cell:bake.cells)
                    {
                        const auto p=TP::placedCell(k.x,k.y,k.z,TP::turns(k),cell);
                        if (!land.prefabCellHidden(p.x,p.y,p.z,cell.material)) kept.push_back(cell);
                        else h=h*1099511628211ull+1+(&cell-bake.cells.data());
                    }
                    if (kept.size()!=bake.cells.size())
                    {
                        if (!kept.empty())
                        {
                            auto& cached=s->Replacements[{k.x,k.z}];
                            if (!cached.Hash || cached.Hash!=h)
                            {
                                cached.Mesh=TP::remesh(bake,kept);
                                cached.Hash=h;
                            }
                            info=describe(cached.Mesh,slot);
                        }
                        else { info.Near={}; info.Far={}; }
                        info.Cells=int(kept.size());
                        info.Damage=h?h:1;
                    }
                }
                if (!info.Damage) s->Replacements.erase({k.x,k.z});
                info.X=k.x; info.Y=k.y; info.Z=k.z;
                info.Turns=TP::turns(k);
                s->Trees.push_back(info);
            }
        }
        *trees=s->Trees.data();
        *count=int(s->Trees.size());
        return nullptr;
    }
    catch (const std::exception& e) { s->Error=e.what(); return s->Error.c_str(); }
}

static void trimSources(SdfSession& session,int x,int z,int radius)
{
    auto& world = session.Editor.land.terrain;
    const int margin=4*radius+1;
    for (auto it = world.chunks.begin(); it != world.chunks.end();)
    {
        const Chunk& c = *it->second;
        if (c.cx < x-margin || c.cx > x+3+margin || c.cz < z-margin || c.cz > z+3+margin)
            it = world.chunks.erase(it);
        else ++it;
    }
}

// Dense blocks are a cache. SDFState owns primitives, voxel overrides and
// paint, all replayed by prepareTerrainChunk on a fresh procedural column.
static constexpr int SourceRadius=3;
static constexpr size_t SourceBudget=2048;

static void trimBuiltTiles(SdfSession& session,int x,int z,int radius)
{
    for(auto it=session.BuiltTiles.begin();it!=session.BuiltTiles.end();)
        if(std::abs(it->first.first-x)>radius || std::abs(it->first.second-z)>radius)
            it=session.BuiltTiles.erase(it);
        else ++it;
}

void SdfSetStreamWindow(SdfSession* s,int x,int z,int radius)
{
    if(!s || radius<0 || radius>SdfMaxGenerationRadius) return;
    if(s->WindowRadius==radius && s->WindowX==x && s->WindowZ==z) return;
    s->SparseSources |= radius>SourceRadius;
    // The streamer retires one outgoing strip incrementally. Retain its
    // visibility metadata through quick reversals without retaining blocks.
    trimBuiltTiles(*s,x,z,radius+1);
    if(radius>1 || s->WindowRadius>1) trimSources(*s,4*x,4*z,std::min(radius,SourceRadius));
    s->WindowX=x;
    s->WindowZ=z;
    s->WindowRadius=radius;
}

static int populate(SdfSession& session, int x, int z)
{
    auto& world = session.Editor.land.terrain;
    // Allow a strip of recent generation jobs to reuse their overlapping
    // halos. Sweep between jobs, never while readers hold chunk pointers.
    if(session.WindowRadius<=1)
    {
        trimSources(session,x,z,2);
        trimBuiltTiles(session,x/4,z/4,2);
    }
    else if(session.SparseSources && world.chunks.size()>SourceBudget)
        trimSources(session,4*session.WindowX,4*session.WindowZ,SourceRadius);
    std::vector<SourceJobs::Coord> missing;
    for (int j = z-1; j <= z+4; ++j)
        for (int i = x-1; i <= x+4; ++i)
            if (!world.find(i,j)) missing.emplace_back(i,j);
    if (missing.empty()) return 0;
    if (session.Device < 0)
    {
        for (auto [i,j] : missing) world.generate(i,j);
    }
    else
    {
        if (cudaSetDevice(session.Device) != cudaSuccess) throw std::runtime_error("CUDA selection failed");
        if (!session.Jobs) session.Jobs = std::make_unique<SourceJobs>();
        session.Jobs->submit(world, missing);
        std::vector<std::unique_ptr<Chunk>> chunks;
        while (!session.Jobs->poll(chunks))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        for (auto& c : chunks) world.insertGenerated(std::move(c));
    }
    for (auto [i,j] : missing) session.Editor.land.prepareTerrainChunk(*world.find(i,j));
    return int(missing.size());
}

bool meshHorizon(const World&,int,int,std::vector<Vertex>&,std::vector<uint32_t>&);

const char* SdfBuildHorizon(SdfSession* s,int x,int z,SdfTileView* view)
{
    if(!s || !view) return "Invalid horizon request";
    *view={};
    try
    {
        auto& land=s->Editor.land;
        if(!s->Library || !land.terrain.settings.smoothing) return nullptr;
        for(int j=-1;j<=4;++j) for(int i=-1;i<=4;++i)
            if(land.isSDFChunk(x*4+i,z*4+j)) return nullptr;
        auto near=[&](int i,int j){return i>=x*64-1 && i<=x*64+64 && j>=z*64-1 && j<=z*64+64;};
        for(const auto& cell:land.state.voxelEdits) if(near(cell.x,cell.z)) return nullptr;
        for(const auto& item:land.state.terrainPaint) if(near(item.first.first,item.first.second)) return nullptr;
        for(const auto& lamp:s->Lights) if(near(int(std::floor(lamp.X)),int(std::floor(lamp.Z)))) return nullptr;
        const auto start=Clock::now();
        const int generated=populate(*s,x*4,z*4);
        const auto ready=Clock::now();
        auto& mesh=s->Parts[0];
        if(!meshHorizon(land.terrain,x*64,z*64,mesh.Vertices,mesh.Indices)) return nullptr;
        view->Vertices=reinterpret_cast<const SdfVertex*>(mesh.Vertices.data());
        view->Indices=mesh.Indices.data();
        view->VertexCount=int(mesh.Vertices.size());
        view->IndexCount=int(mesh.Indices.size());
        view->Generated=generated;
        view->Resident=int(land.terrain.chunks.size());
        view->SourceMs=std::chrono::duration<double,std::milli>(ready-start).count();
        view->MeshMs=std::chrono::duration<double,std::milli>(Clock::now()-ready).count();
        return nullptr;
    }
    catch(const std::exception& e) { s->Error=e.what(); return s->Error.c_str(); }
}

const char* SdfBuild(SdfSession* session, int x, int z, SdfTileView* view)
{
    return SdfBuildParts(session,x,z,0xffff,view,nullptr);
}

// Workers share only the prepared world. Each uses its own CUDA engine,
// per-thread stream and clip scratch. Publish chunk flags after the join.
static double meshAdaptive(SdfSession& session, const std::array<Chunk*,16>& chunks,
                           const std::array<int,16>& jobs, int count, bool clip, int& used)
{
    auto& land=session.Editor.land;
    GpuPacing::AdaptiveBatch active(session.Pacing);
    const char* setting=std::getenv("SDF_ADAPTIVE_WORKERS");
    bool usePair=count>1 && session.Device>=0 && !session.SerialOnly &&
        !land.refineParams.useFlexiAdamPolish && land.refineParams.coarseCellSize>=.20f &&
        (!setting || std::strcmp(setting,"1")!=0);
    if (usePair && !session.SecondEngine) {
        size_t available=0,total=0;
        int concurrent=0;
        // Two complete 800k-triangle engines plus grids and graphics headroom.
        usePair=cudaDeviceGetAttribute(&concurrent,cudaDevAttrConcurrentKernels,session.Device)==cudaSuccess &&
                concurrent && cudaMemGetInfo(&available,&total)==cudaSuccess &&
                available>=2ull*1024*1024*1024;
        if (usePair) session.SecondEngine=std::make_unique<ChunkSDFEngine>();
    }
    if (usePair) {
        for (int i=0;i<count;++i) land.prepareTerrainChunk(*chunks[jobs[i]]);
        struct Worker {
            int id;
            double elapsed=0;
            std::exception_ptr error;
        };
        std::array<Worker,2> workers{{{0},{1}}};
        std::for_each(std::execution::par,workers.begin(),workers.end(),[&](Worker& w) {
            int previous=-1;
            try {
                if (cudaGetDevice(&previous)!=cudaSuccess || cudaSetDevice(session.Device)!=cudaSuccess)
                    throw std::runtime_error("Adaptive CUDA device selection failed");
                SdfReadOnlyTrees=true;
                SdfWorkerPacing=&session.Pacing;
                SdfWorkerEngine=w.id ? session.SecondEngine.get() : &land.engine;
                for (int i=w.id;i<count;i+=2) {
                    const int n=jobs[i];
                    auto& part=session.Parts[n];
                    ClipScope capture(session.Clips,w.id,n,clip);
                    RemeshScope history(session.History,clip);
                    land.mesh(*chunks[n],part.Vertices,part.Indices);
                    w.elapsed+=SdfWorkerEngine->lastTimings().totalMs;
                }
            } catch (...) { w.error=std::current_exception(); }
            SdfWorkerEngine=nullptr;
            SdfWorkerPacing=nullptr;
            SdfReadOnlyTrees=false;
            if (previous>=0 && previous!=session.Device) cudaSetDevice(previous);
        });
        bool retry=false;
        for (auto& w:workers) if (w.error) {
            try { std::rethrow_exception(w.error); }
            catch (const std::bad_alloc&) { retry=true; }
        }
        // CUDA event spans on separate streams overlap. This is summed work,
        // while AdaptiveMs below records elapsed time for the entire batch.
        if (!retry) {
            used=2;
            return workers[0].elapsed+workers[1].elapsed;
        }
        session.SecondEngine.reset();
        session.SerialOnly=true;
        for (auto& p:session.Clips.parts) p.host=nullptr;
    }

    used=1;
    double elapsed=0;
    for (int i=0;i<count;++i) {
        const int n=jobs[i];
        auto& part=session.Parts[n];
        ClipScope capture(session.Clips,0,n,clip);
        RemeshScope history(session.History,clip);
        land.mesh(*chunks[n],part.Vertices,part.Indices);
        elapsed+=land.lastSdfBuildMs();
    }
    return elapsed;
}

const char* SdfBuildParts(SdfSession* session, int x, int z, uint16_t mask, SdfTileView* view, SdfTileView* output)
{
    if (output) std::fill_n(output,16,SdfTileView{});
    if (!session || !view || !mask) return "Invalid terrain session";
    *view = {};
    try
    {
        auto& world = session->Editor.land.terrain;
        auto& vertices = session->Vertices;
        auto& indices = session->Indices;
        vertices.clear();
        indices.clear();
        auto& land = session->Editor.land;
        if (session->Device >= 0 && cudaSetDevice(session->Device) != cudaSuccess)
            throw std::runtime_error("CUDA selection failed");
        const auto start = Clock::now();
        int generated = populate(*session, x*4, z*4);
        const auto populated = Clock::now();
        // Touch all skeletons referenced by the 4x4 tile and the canopy halo
        // before freezing lookups. Only this job owns the world until join.
        auto& parts = session->Parts;
        for(auto& p:session->Clips.parts) p.host=nullptr;
        const bool parallel = session->Device >= 0;
        if (parallel)
            for (int dz=-1; dz<=4; ++dz)
                for (int dx=-1; dx<=4; ++dx)
                    for (const auto& key : world.find(x*4+dx, z*4+dz)->treeKeys)
                        world.trees.get(key);

        auto mesh = [&](ChunkMesh& part)
        {
            const int n = int(&part - parts.data());
            if (!(mask & (1<<n)))
            {
                part.Vertices.clear();
                part.Indices.clear();
                part.Failure = nullptr;
                return;
            }
            const auto* chunk = world.find(x*4+n%4, z*4+n/4);
            part.Failure = nullptr;
            if (land.isSDFChunk(chunk->cx,chunk->cz)) return;
            SdfReadOnlyTrees = parallel;
            try { TerrainMesh::meshChunk(world, *chunk, part.Vertices, part.Indices); }
            catch (...) { part.Failure = std::current_exception(); }
            SdfReadOnlyTrees = false;
        };
        if (parallel) std::for_each(std::execution::par, parts.begin(), parts.end(), mesh);
        else std::for_each(parts.begin(), parts.end(), mesh);
        const auto adaptiveStart = Clock::now();
        std::array<Chunk*,16> chunks{};
        std::array<int,16> jobs{};
        int adaptive=0;
        for (int n=0;n<16;++n) {
            if (!(mask & (1<<n))) continue;
            auto* chunk=chunks[n]=world.find(x*4+n%4,z*4+n/4);
            if (land.isSDFChunk(chunk->cx,chunk->cz)) {
                jobs[adaptive++]=n;
                if (output) output[n].AdaptiveCount=1;
            }
        }
        int used=0;
        const double kernelMs=adaptive ? meshAdaptive(*session,chunks,jobs,adaptive,output && parallel,used) : 0;
        session->BuiltTiles[{x,z}] |= mask;
        for (auto* chunk:chunks) if (chunk) {
            chunk->terrainResident=true;
            chunk->dirty=chunk->urgent=false;
        }
        const auto meshed = Clock::now();

        // One allocation per output stream, in original chunk order regardless
        // of completion order. Reuse scratch capacity across adjacent tiles.
        uint32_t vertexCount = 0, indexCount = 0;
        for (auto& part : parts)
        {
            if (part.Failure) std::rethrow_exception(part.Failure);
            part.Base = vertexCount;
            part.First = indexCount;
            vertexCount += uint32_t(part.Vertices.size());
            indexCount += uint32_t(part.Indices.size());
        }
        if (!output)
        {
            vertices.resize(vertexCount);
            indices.resize(indexCount);
        }
        auto assemble = [&](ChunkMesh& part)
        {
            const int n = int(&part - parts.data());
            const float dx = float((n%4)*16), dz = float((n/4)*16);
            static_assert(sizeof(Vertex)==sizeof(SdfVertex) && alignof(Vertex)==alignof(SdfVertex));
            static_assert(offsetof(Vertex,pos)==offsetof(SdfVertex,Position) &&
                          offsetof(Vertex,normal)==offsetof(SdfVertex,Normal) &&
                          offsetof(Vertex,uv)==offsetof(SdfVertex,UV) &&
                          offsetof(Vertex,blend)==offsetof(SdfVertex,Blend) &&
                          offsetof(Vertex,layers)==offsetof(SdfVertex,Layers));
            // Both meshers replace these scratch arrays on each build. Apply the
            // tile offset once and lend them to the synchronous part consumer.
            part.Trees=0;
            for (auto& vertex : part.Vertices)
            {
                vertex.pos[0]+=dx;
                vertex.pos[2]+=dz;
                part.Trees+=vertex.layers[1]==8;
            }
            if (output)
            {
                if (!(mask & (1<<n))) return;
                auto& range=output[n];
                range.Vertices=reinterpret_cast<const SdfVertex*>(part.Vertices.data());
                range.Indices=part.Indices.data();
                range.VertexCount=int(part.Vertices.size());
                range.IndexCount=int(part.Indices.size());
                range.TreeVertices=int(part.Trees);
                return;
            }
            if (!part.Vertices.empty())
                std::memcpy(vertices.data()+part.Base,part.Vertices.data(),sizeof(Vertex)*part.Vertices.size());
            for (size_t i=0; i<part.Indices.size(); ++i)
                indices[part.First+i]=part.Base+part.Indices[i];
        };
        if (parallel) std::for_each(std::execution::par, parts.begin(), parts.end(), assemble);
        else std::for_each(parts.begin(), parts.end(), assemble);
        int trees = 0;
        for (auto& part : parts) trees += part.Trees;
        const double meshMs = std::chrono::duration<double,std::milli>(meshed-populated).count();
        *view = {vertices.data(), indices.data(), int(vertexCount), int(indexCount),
                 generated, int(world.chunks.size()),
                 std::chrono::duration<double,std::milli>(populated-start).count(), meshMs,
                 std::chrono::duration<double,std::milli>(Clock::now()-populated).count()-meshMs, trees,
                 std::chrono::duration<double,std::milli>(meshed-adaptiveStart).count(),kernelMs,adaptive,used};
        if (output) { view->Vertices=nullptr; view->Indices=nullptr; }
        return nullptr;
    }
    catch (const std::exception& e)
    {
        session->Error = e.what();
        return session->Error.c_str();
    }
}


// In the procedural layout the reference setState replays overrides but does
// not restore removed ones. Reset only columns that had a voxel/paint override.
static void replayHistory(SDFEditor& editor, SdfAction action, const wchar_t* file)
{
    auto& land = editor.land;
    const auto previous = land.state;
    std::set<std::pair<int,int>> touched;
    if (action == SdfAction::Load)
    {
        if (!file) throw std::runtime_error("Missing save path");
        editor.file = file;
        if (!editor.restore()) throw std::runtime_error("No compatible workshop save");
        editor.notice = "Workshop loaded";
    }
    else editor.undo(action == SdfAction::Redo);

    // setState conservatively touches the whole scene. Compare ordered edits,
    // retaining both old and new bounds so moved or removed shapes also rebuild.
    for (auto& item : land.terrain.chunks) item.second->dirty=false;
    if(SdfRecording) SdfRecording->clear();
    const auto& current=land.state;
    auto changed = [&](const auto& oldItems,const auto& newItems,auto same,auto mark)
    {
        size_t first=0, a=oldItems.size(), b=newItems.size();
        while (first<a && first<b && same(oldItems[first],newItems[first])) ++first;
        while (first<a && first<b && same(oldItems[a-1],newItems[b-1])) { --a; --b; }
        for (size_t i=first;i<a;++i) mark(oldItems[i]);
        for (size_t i=first;i<b;++i) mark(newItems[i]);
    };
    changed(previous.primitives,current.primitives,
        [](const SDFPrimitive& a,const SDFPrimitive& b){ return !std::memcmp(&a,&b,sizeof(a)); },
        [&](const SDFPrimitive& shape){ land.invalidateBounds(shape.aabbMin.x,shape.aabbMin.z,shape.aabbMax.x,shape.aabbMax.z); });
    auto cell=[&](int x,int z){ touched.emplace(x>>4,z>>4); land.invalidateBounds(float(x),float(z),float(x+1),float(z+1)); };
    changed(previous.voxelEdits,current.voxelEdits,
        [](const VoxelEdit& a,const VoxelEdit& b){ return a.x==b.x && a.y==b.y && a.z==b.z &&
            a.material==b.material && a.afterPrimId==b.afterPrimId; },
        [&](const VoxelEdit& v){ cell(v.x,v.z); });
    auto paint=[&](const auto& a,const auto& b)
    {
        for (const auto& [key,value] : a)
        {
            const auto it=b.find(key);
            if (it==b.end() || it->second!=value) cell(key.first,key.second);
        }
    };
    paint(previous.terrainPaint,current.terrainPaint);
    paint(current.terrainPaint,previous.terrainPaint);
    World base;
    base.settings = land.terrain.settings;
    base.trees.prefabs = land.terrain.trees.prefabs;
    for (auto [cx,cz] : touched)
        if (auto* chunk = land.terrain.find(cx,cz))
        {
            auto* original = base.generate(cx,cz);
            chunk->blocks.swap(original->blocks);
            std::copy_n(original->shapedY,256,chunk->shapedY);
            std::copy_n(original->finish,256,chunk->finish);
            ++chunk->revision;
            land.prepareTerrainChunk(*chunk);
            base.chunks.clear();
        }
}

// The comparison cove is authored in the same ordered, editable history as
// the workshop. Keep it out of the original procedural-layout oracle.
static void addCove(SDFState& scene)
{
    auto form=[&](Vec3 center,Vec3 size,uint8_t mat,OperationType op)
    {
        auto p=makeDefaultSDF(SDF_ELLIPSOID,center,mat,op,.38f);
        p.id=scene.primitives.back().id+1;
        p.params[0]=size.x; p.params[1]=size.y; p.params[2]=size.z;
        computePrimitiveAABB(p);
        scene.primitives.push_back(p);
    };
    form({-43,47,-227},{12,7,10},STONE,SDF_SUBTRACT_BLEND);
    form({-43,39,-227},{11.5f,4.7f,9.5f},SAND,SDF_UNION_BLEND);
    form({-43,45,-223},{8,4,7},SAND,SDF_SUBTRACT_BLEND);
    auto rock=[&](Vec3 at,float radius,float halfHeight,float tilt,float turn)
    {
        auto r=makeDefaultSDF(SDF_HEX_PRISM,at,STONE,SDF_UNION_BLEND,.32f);
        r.id=scene.primitives.back().id+1;
        r.params[0]=radius; r.params[1]=halfHeight;
        r.rotation=quatMul(quatFromAxisAngle(0,1,0,turn),quatFromAxisAngle(0,0,1,tilt));
        r.rounding=.14f;
        computePrimitiveAABB(r);
        scene.primitives.push_back(r);
    };
    rock({-52,44,-230},3.1f,6,.26f,.32f);
    rock({-50,43,-231},2.3f,4.2f,-.14f,.6f);
    rock({-34,44,-229},3.1f,4.3f,-.32f,-.1f);
    rock({-35,43,-227},2.3f,2.6f,-.32f,-.5f);
    rock({-39,43,-235},2.1f,3.4f,.31f,.16f);
    rock({-49,43,-225},1.15f,1.6f,-.4f,-.5f);

    // Preserve the footings and overhead arch. The wider pool opens toward the camera.
    form({-5.5f,48.55f,-324.8f},{1.94f,1.5f,6.6f},STONE,SDF_SUBTRACT_BLEND);
    form({-5.15f,49.12f,-319.85f},{3.65f,2.45f,4.1f},STONE,SDF_SUBTRACT_BLEND);
    form({-5.5f,48.9f,-329.1f},{2.75f,1.95f,2.55f},STONE,SDF_SUBTRACT_BLEND);
}

// Y is up here. Keep the millrace inside water page 1 (surface at 48.25 m).
static SDFState watermillBanks()
{
    SDFState scene;
    auto shape=[&](PrimitiveType type, Vec3 at, Vec3 half, OperationType op, uint8_t mat, Finish finish)
    {
        auto p=makeDefaultSDF(type,at,mat,op,.5f,finish);
        p.id=int(scene.primitives.size())+1;
        p.params[0]=half.x; p.params[1]=half.y; p.params[2]=half.z;
        computePrimitiveAABB(p);
        scene.primitives.push_back(p);
    };
    // Overlap the cut around its perimeter. Keep the blend below the 49 m house foundation.
    shape(SDF_BOX,{-11,61,-323},{16,12.75f,12},SDF_SUBTRACT_BLEND,STONE,Finish::Bare);
    shape(SDF_BOX,{-11,45,-323},{17,4,13},SDF_UNION_BLEND,DIRT,Finish::Grass);
    return scene;
}

// A trailing section keeps old scene readers usable and shares the atomic rename.
static Lamps readLighting(const std::filesystem::path& file,float& hour,bool& paused)
{
    std::ifstream in(file);
    std::string tag;
    while (in>>tag && tag!="LIGHTING") {}
    if (!in) { hour=12; paused=false; return {}; }
    int count,version;
    if (!(in>>version>>hour>>paused>>count) || version!=1 || !(hour>=0 && hour<24) || count<0 || count>128)
        throw std::runtime_error("Invalid lighting header");
    Lamps lights(count);
    for (auto& l:lights)
    {
        if (!(in>>l.X>>l.Y>>l.Z>>l.Nx>>l.Ny>>l.Nz) || std::abs(l.X)>1000000 || std::abs(l.Z)>1000000 ||
            l.Y<0 || l.Y>128 || std::abs(length(Vec3(l.Nx,l.Ny,l.Nz))-1)>.01f)
            throw std::runtime_error("Invalid torch");
    }
    return lights;
}

static bool unsupported(SDFLandscape& land,const SdfLamp& l)
{
    const auto* support=land.terrain.find(int(std::floor(l.X))>>4,int(std::floor(l.Z))>>4);
    if (!support || !support->terrainResident) return false;
    Vec3 p(l.X,l.Y,l.Z), n(l.Nx,l.Ny,l.Nz);
    auto hit=land.pick(p+n*.38f,n*(-1.f),.75f,false,true);
    return !hit.hit || length(hit.position-p)>.14f;
}

// A teleport can make an already visible tile editable without a mesh build.
// Restore the exact pick segment's bounding rectangle (at most 3x3 tiles)
// including both neighbors at a diagonal corner. Keep unbuilt halos unpickable.
static void restorePickSources(SdfSession& session, Vec3 origin, Vec3 direction)
{
    auto& world=session.Editor.land.terrain;
    const auto end=origin+normalize(direction)*96.f;
    auto tile=[](float p){return int(std::floor(p/64));};
    if(world.chunks.size()+9*36>SourceBudget)
        trimSources(session,4*session.WindowX,4*session.WindowZ,SourceRadius);
    for(int z=tile(std::min(origin.z,end.z));z<=tile(std::max(origin.z,end.z));++z)
        for(int x=tile(std::min(origin.x,end.x));x<=tile(std::max(origin.x,end.x));++x)
        {
            if(std::abs(x-session.WindowX)>session.WindowRadius ||
               std::abs(z-session.WindowZ)>session.WindowRadius) continue;
            const auto built=session.BuiltTiles.find({x,z});
            if(built==session.BuiltTiles.end()) continue;
            populate(session,4*x,4*z);
            for(int n=0;n<16;++n) if(built->second & (1<<n))
                world.find(4*x+n%4,4*z+n/4)->terrainResident=true;
        }
    for(auto& item : world.chunks) item.second->dirty=false;
    session.Invalidated.clear();
}

int SdfGetBlocks(SdfSession* session,const SdfBlock** blocks)
{
    if(!session || !blocks || !session->Building) return -1;
    *blocks=session->Building->data();
    return int(session->Building->size());
}

static constexpr int MaxParts=8192;
static bool validPart(const SdfBlock& b)
{
    if(b.Form<MillForm::Legacy || b.Form>MillForm::Vacancy) return false;
    if(b.IsPanelSlot() && (!b.IsPanelType() || b.Detail<0 || b.Detail>255 || b.First || b.Count)) return false;
    if(b.Form==MillForm::Unit) { auto test=b; test.SelectForm(); if(test.Form!=b.Form) return false; }
    if(b.Form==MillForm::House && MillSdf::Recipe(b).shapes.empty()) return false;
    return b.Part>=MillPart::Wall && b.Part<MillPart::Count && b.Turn>=0 && b.Turn<4 &&
        b.X>=-1000000 && b.X<=1000000 && b.Y>=-1000000 && b.Y<=1000000 && b.Z>=0 && b.Z<=128;
}

// Called on the game thread only while the serialized producer is idle.
bool SdfTracePart(SdfSession* s,const float* eye,const float* dir,SdfPartHit* result)
{
    if(!s || !s->Building || !eye || !dir || !result) return false;
    auto hit=s->Editor.land.pick({eye[0],eye[2],eye[1]},{dir[0],dir[2],dir[1]},96.f,false,true);
    if(!hit.hit) return false;
    *result={{hit.position.x,hit.position.z,hit.position.y},{hit.normal.x,hit.normal.z,hit.normal.y},-1};
    result->Cell[0]=hit.cellX; result->Cell[1]=hit.cellZ; result->Cell[2]=hit.cellY;
    int owner=hit.primId;
    // A freshly exposed face belongs to the material just inside the surface.
    if(hit.cutterId)
    {
        const auto p=hit.position-hit.normal*.04f;
        float best=0;
        owner=0;
        for(const auto& prim:s->Editor.land.state.primitives)
        {
            const float d=evalSinglePrimitive(prim,make_float3(p.x,p.y,p.z),0);
            if(prim.operation==SDF_SUBTRACT && d<0) { best=0; owner=0; }
            if(prim.operation==SDF_UNION && d<best) { best=d; owner=prim.id; }
        }
    }
    if(owner>0)
        for(int i=0;i<int(s->Building->size());++i)
        {
            const auto& b=(*s->Building)[i];
            if(owner>=b.First && owner-b.First<b.Count) { result->Index=i; break; }
        }
    return true;
}

static void outlinePrimitive(const SDFPrimitive& p,SdfPartLine* lines,int capacity,int& count)
{
    auto line=[&](float3 a,float3 b)
    {
        if(count>=capacity) return;
        a=rotateVector(a,p.rotation)+p.position;
        b=rotateVector(b,p.rotation)+p.position;
        lines[count++]={{a.x,a.z,a.y},{b.x,b.z,b.y}};
    };
    const float* d=p.params;
    if(p.type==SDF_STAIRS)
    {
        const int steps=int(sdfClampf(floorf(d[3]+.5f),1.f,128.f));
        const float run=2*d[2]/steps,rise=2*d[1]*sdfClampf(d[4],.001f,1.f)/steps;
        auto edge=[&](float y,float z,float y2,float z2)
        {
            for(float x:{-d[0],d[0]}) line(make_float3(x,y,z),make_float3(x,y2,z2));
            line(make_float3(-d[0],y,z),make_float3(d[0],y,z));
        };
        edge(-d[1],d[2],-d[1],-d[2]);
        edge(-d[1],-d[2],d[1],-d[2]);
        for(int i=0;i<steps;++i)
        {
            float y=d[1]-rise*i,z=-d[2]+run*i;
            edge(y,z,y,z+run);
            edge(y,z+run,i==steps-1 ? -d[1] : y-rise,z+run);
        }
    }
    else if(p.type==SDF_BOX)
    {
        float3 points[8];
        for(int i=0;i<8;++i)
        {
            points[i]=make_float3((i&1?1:-1)*(d[0]+p.rounding),(i&2?1:-1)*(d[1]+p.rounding),
                                 (i&4?1:-1)*(d[2]+p.rounding));
            for(int m:{1,2,4}) if(i&m) line(points[i],points[i^m]);
        }
    }
    else for(int i=0;i<24;++i)
    {
        auto point=[&](int j,int side)
        {
            float a=j*MillSdf::Pi/12,c=cosf(a),s=sinf(a);
            if(p.type==SDF_CONE)
            {
                float r=side<0 ? d[0]*tanf(d[1]*MillSdf::Pi/180.f) : 0.f;
                return make_float3(r*c,side*d[0]*.5f,r*s);
            }
            if(p.type==SDF_TORUS) return make_float3(c*(d[0]+side*d[1]),0,s*(d[0]+side*d[1]));
            if(p.type==SDF_CYLINDER) return make_float3(c*d[1],side*d[0],s*d[1]);
            return side<0 ? make_float3(d[0]*c,d[1]*s,0) : make_float3(d[0]*c,0,d[2]*s);
        };
        for(int side:{-1,1}) line(point(i,side),point(i+1,side));
        if((p.type==SDF_CYLINDER || p.type==SDF_CONE) && !(i%6)) line(point(i,-1),point(i,1));
    }
}

int SdfPartOutline(const SdfBlock* block,SdfPartLine* lines,int capacity)
{
    if(!block || !validPart(*block) || !lines) return 0;
    int count=0;
    for(const auto& p:MillSdf::Recipe(*block).shapes)
        outlinePrimitive(p,lines,capacity,count);
    return count;
}

// Like SdfTracePart, read the live ordered field only with the producer idle.
int SdfPrimitiveOutline(SdfSession* session,int id,SdfPartLine* lines,int capacity,bool* cut)
{
    if(!session || !lines || !cut || capacity<=0) return 0;
    const auto* p=session->Editor.land.findPrimitive(id);
    if(!p) return 0;
    *cut=p->operation==SDF_SUBTRACT || p->operation==SDF_SUBTRACT_BLEND;
    int count=0;
    outlinePrimitive(*p,lines,capacity,count);
    return count;
}

static std::shared_ptr<Blocks> readParts(const std::filesystem::path& path,
                                        const std::shared_ptr<const Blocks>& fallback)
{
    std::ifstream in(path);
    std::string tag;
    while(in>>tag && tag!="MILL_PARTS") {}
    if(!in) return std::make_shared<Blocks>(*fallback);
    int version,count;
    if(!(in>>version>>count) || (version<1 || version>4) || count<0 || count>MaxParts)
        throw std::runtime_error("Invalid building header");
    auto blocks=std::make_shared<Blocks>(count);
    std::set<std::array<int,7>> seen;
    std::map<std::array<int,3>,int> layers;
    std::set<std::array<int,3>> slots;
    int previous=0;
    for(auto& b:*blocks)
    {
        int id;
        if(!(in>>id>>b.X>>b.Y>>b.Z>>b.Turn)) throw std::runtime_error("Incomplete building save");
        b.Part=MillPart(id);
        int form=0;
        if(version>=3 && !(in>>form)) throw std::runtime_error("Missing block form");
        b.Form=MillForm(form);
        if(version>=4 && !(in>>b.Detail)) throw std::runtime_error("Missing panel detail");
        if(b.IsPanelSlot() && (version<4 || !slots.insert({b.X,b.Y,b.Z}).second))
            throw std::runtime_error("Invalid panel cell");
        // A replacement can have the same pose as hidden trim below the cut.
        int& layer=layers[{b.X,b.Y,b.Z}];
        if(b.Form==MillForm::Hole) ++layer;
        if(!validPart(b) || !seen.insert({id,b.X,b.Y,b.Z,b.Turn,form,layer}).second)
            throw std::runtime_error("Invalid building part");
        if(version>=2)
        {
            if(!(in>>b.First>>b.Count)) throw std::runtime_error("Incomplete SDF ownership");
            if(b.IsPanelSlot() && b.First==0 && b.Count==0) continue;
            if(b.IsPanelSlot() || b.First<=previous || b.First>INT_MAX-1024 ||
               b.Count<=0 || b.Count>1024)
                throw std::runtime_error("Invalid SDF ownership");
            previous=b.First+b.Count-1;
        }
    }
    if(version>=2)
    {
        // Validate before replacing live terrain or adding an undo entry.
        SDFState saved;
        if(!loadSDFState(saved,path)) throw std::runtime_error("Invalid SDF scene");
        auto it=saved.primitives.begin();
        for(const auto& b:*blocks)
        {
            while(it!=saved.primitives.end() && it->id<b.First) ++it;
            // Only the authored house sections can contain both cuts and unions.
            std::vector<SDFPrimitive> recipe;
            if(b.Form==MillForm::House)
            {
                recipe=MillSdf::Recipe(b).shapes;
                // Earlier house saves carry four separate walls and 21 window
                // recesses. Their serialized primitives remain authoritative.
                const auto solid=recipe.front();
                // Legacy flights stored one union per tread. Retain their IDs
                // and cell edits when loading the original serialized field.
                if(b.Part==MillPart::Steps && b.Count==3) recipe.assign(3,solid);
                if(b.Part==MillPart::Citadel && b.Count==int(recipe.size())+23)
                    recipe.resize(b.Count,recipe.back());
                if(b.Part==MillPart::Wall && b.Count==4)
                    recipe.assign(4,solid);
                if(b.Part==MillPart::Window && b.Count==105)
                {
                    recipe.assign(105,solid);
                    for(int j=0;j<105;j+=5) recipe[j].operation=SDF_SUBTRACT;
                }
                if(int(recipe.size())!=b.Count) throw std::runtime_error("Incomplete house section");
            }
            for(int i=0;i<b.Count;++i,++it)
                if(it==saved.primitives.end() || it->id!=b.First+i ||
                   it->operation!=(recipe.empty() ? (b.Form==MillForm::Hole ? SDF_SUBTRACT : SDF_UNION) : recipe[i].operation))
                    throw std::runtime_error("Missing SDF part primitive");
        }
    }
    return blocks;
}

bool SdfEdit(SdfSession* session, const SdfCommand* request, SdfResult* result)
{
    if (!session || !request || !result) return false;
    *result = {};
    auto& editor = session->Editor;
    auto& land = editor.land;
    auto& world = land.terrain;
    const auto& cmd = *request;
    try
    {
        if (cmd.TileCount < 0 || cmd.TileCount > 9) throw std::runtime_error("Invalid tile count");
        auto collectDirty=[&]()
        {
            for(int t=0;t<cmd.TileCount;++t) for(int n=0;n<16;++n)
            {
                const int x=4*cmd.TileX[t]+n%4,z=4*cmd.TileZ[t]+n/4;
                const auto* chunk=world.find(x,z);
                if((chunk && chunk->dirty) || session->Invalidated.count({x,z}))
                    { result->DirtyMask|=1<<t; result->Chunks[t]|=uint16_t(1<<n); }
            }
        };
        // Continuations must preserve the flags from the modifying command.
        if(cmd.Action==SdfAction::QueryDirty)
        {
            collectDirty();
            result->Valid=true;
            return true;
        }
        if (session->Device < 0 && cmd.Action != SdfAction::Pick)
            throw std::runtime_error("Editing requires CUDA");
        SdfRecordEdit record(session->Invalidated);
        for (auto& item : world.chunks) item.second->dirty = false;
        editor.notice.clear();
        result->Floor = std::floor(terrainHeight(16,-300));
        using A = SdfAction;
        const Lamps before=session->Lights;
        const auto parts=session->Building;
        result->Hour=cmd.Hour;
        result->Paused=cmd.Paused;
        bool snapshot=false;
        switch (cmd.Action)
        {
        case A::Watermill:
        case A::Workshop:
        {
            if (session->Device < 0) throw std::runtime_error("Adaptive terrain requires CUDA");
            const bool mill=cmd.Action==A::Watermill;
            land.refineParams=RefinementParams{};
            if(mill)
            {
                // Keep the 20 cm coarse grid for incremental reuse. Refine
                // further at timber bevels and split sharp shading earlier.
                auto& detail=land.refineParams;
                detail.errorThreshold=.0055f;
                detail.minEdgeLength=.0175f;
                detail.maxRounds=9;
                detail.creaseAngleDeg=18.f;
                detail.relaxStrength=.08f;
                detail.maxTrisBudget=280000;
            }
            auto scene = mill ? watermillBanks() : createShowcaseScene(result->Floor);
            if(mill)
            {
                if(cmd.InitialCount<0 || cmd.InitialCount>MaxParts || (cmd.InitialCount && !cmd.InitialBlocks))
                    throw std::runtime_error("Invalid building plan");
                auto plan=std::make_shared<Blocks>();
                if(cmd.InitialCount) plan->assign(cmd.InitialBlocks,cmd.InitialBlocks+cmd.InitialCount);
                for(const auto& b:*plan) if(!validPart(b)) throw std::runtime_error("Invalid block anchor");
                session->InitialParts=std::make_shared<Blocks>(*plan);
                MillSdf::assemble(scene,*plan);
                session->Building=plan;
            }
            if (!mill && session->Library) addCove(scene);
            scene.treeLayout = session->Library ? TreeLayout::PrefabsV1 : TreeLayout::Procedural;
            land.setState(std::move(scene));
            editor.notice = mill ? "Watermill" : "Hillside workshop";
            break;
        }
        case A::MinePart: case A::PlacePart:
        {
            if(!parts || !validPart(cmd.Block)) throw std::runtime_error("Invalid building part");
            if(cmd.Action==A::PlacePart && cmd.Block.Form==MillForm::House)
                throw std::runtime_error("House sections belong to the initial plan");
            auto next=std::make_shared<Blocks>(*parts);
            auto b=cmd.Block;
            const bool mine=cmd.Action==A::MinePart;
            if(b.IsPanelSlot())
            {
                auto slot=std::find_if(next->begin(),next->end(),[&](const auto& other){
                    return other.IsPanelSlot() && other.SameCell(b);
                });
                if(b.Form!=MillForm::Panel || (mine && (slot==next->end() || !(*slot==b))) ||
                   (!mine && (!MillCanPlace(next->data(),int(next->size()),b) || b.Form!=MillForm::Panel)))
                    throw std::runtime_error("Invalid panel edit");
                if(mine) slot->Form=MillForm::Vacancy;
                else if(slot!=next->end()) *slot=b;
                else
                {
                    if(next->size()>=MaxParts) throw std::runtime_error("Building limit reached");
                    next->push_back(b);
                }
                editor.pushUndoSnapshot();
                session->Building=next;
                snapshot=true;
                editor.notice=mine ? "Panel mined" : "Panel placed";
                break;
            }
            if(mine)
            {
                const auto owner=std::find_if(next->begin(),next->end(),[&](const auto& part){
                    return part.First==b.First && part.Part==b.Part && part.Form!=MillForm::Hole;
                });
                if(owner==next->end()) throw std::runtime_error("Missing block owner");
                // A standalone unit is wholly contained by its cell. Remove the
                // actual primitives, keeping no subtractor in the scene. Older
                // overlapping plans still need the shared-cell carve below.
                if(owner->Form==MillForm::Unit && owner->SameCell(b) &&
                   std::none_of(next->begin(),next->end(),[&](const auto& other){
                       return &other!=&*owner && (other.Form!=MillForm::Unit || other.SameCell(b));
                   }))
                {
                    editor.pushUndoSnapshot();
                    for(int i=0;i<owner->Count;++i) land.removePrimitive(owner->First+i);
                    next->erase(owner);
                    session->Building=next;
                    snapshot=true;
                    editor.notice="Block mined";
                    break;
                }
                b.Form=MillForm::Hole;
            }
            else if(!MillCanPlace(next->data(),int(next->size()),b))
                throw std::runtime_error("Block space occupied");
            auto hole=next->end();
            for(auto it=next->begin();it!=next->end();++it)
                if(it->Form==MillForm::Hole && it->SameCell(b)) hole=it;
            const bool masked=hole!=next->end() && b.Form==MillForm::Hole;
            if(masked && mine && b.First<=hole->First) throw std::runtime_error("Cell already empty");
            // A later assembly may span an old opening. Cut its cell separately
            // so restoring it leaves the underlying opening intact.
            if(masked && (!mine || cmd.Block.Form==MillForm::Unit))
            {
                auto remove=mine ? std::find_if(hole+1,next->end(),[&](const auto& part){
                    return part.Form==MillForm::Unit && part.SameCell(b) && part.First==b.First;
                }) : hole;
                if(remove==next->end()) throw std::runtime_error("Cell already empty");
                editor.pushUndoSnapshot();
                for(int i=0;i<remove->Count;++i) land.removePrimitive(remove->First+i);
                next->erase(remove);
            }
            else
            {
                if(next->size()>=MaxParts) throw std::runtime_error("Building limit reached");
                MillSdf::Recipe recipe(b);
                b.First=MillSdf::nextId(land.state);
                b.Count=int(recipe.shapes.size());
                next->push_back(b);
                editor.pushUndoSnapshot();
                int id=b.First;
                for(auto& p:recipe.shapes) { p.id=id++; land.updatePrimitive(p); }
            }
            editor.notice=mine ? "Cell mined" : "Block placed";
            session->Building=next;
            snapshot=true;
            break;
        }
        case A::Save:
        {
            if (!cmd.File) throw std::runtime_error("Missing save path");
            const std::filesystem::path target(cmd.File);
            auto temp = target;
            temp += L".tmp";
            SDFState check;
            if (!saveSDFState(land.state,temp) || !loadSDFState(check,temp) ||
                check.primitives.size()!=land.state.primitives.size() ||
                check.voxelEdits.size()!=land.state.voxelEdits.size() ||
                check.terrainPaint.size()!=land.state.terrainPaint.size())
                throw std::runtime_error("Save verification failed");
            {
                std::ofstream out(temp,std::ios::app);
                out<<std::setprecision(9)<<"\nLIGHTING 1 "<<cmd.Hour<<" "<<cmd.Paused<<" "<<before.size()<<"\n";
                for (auto& l:before)
                    out<<l.X<<" "<<l.Y<<" "<<l.Z<<" "<<l.Nx<<" "<<l.Ny<<" "<<l.Nz<<"\n";
                if(parts)
                {
                    out<<"MILL_PARTS 4 "<<parts->size()<<"\n";
                    for(const auto& b:*parts)
                        out<<int(b.Part)<<" "<<b.X<<" "<<b.Y<<" "<<b.Z<<" "<<b.Turn<<" "<<int(b.Form)<<" "<<b.Detail<<" "<<b.First<<" "<<b.Count<<"\n";
                }
                out.close();
                if (!out) throw std::runtime_error("Lighting write failed");
            }
            if (readLighting(temp,result->Hour,result->Paused).size()!=before.size())
                throw std::runtime_error("Lighting verification failed");
            if(parts && *readParts(temp,session->InitialParts)!=*parts)
                throw std::runtime_error("Building verification failed");
            std::filesystem::rename(temp,target);
            editor.notice = parts ? "Watermill saved" : "Workshop saved";
            break;
        }
        case A::Load:
        {
            if (!cmd.File) throw std::runtime_error("Missing save path");
            auto lights=readLighting(cmd.File,result->Hour,result->Paused);
            auto loaded=parts ? readParts(cmd.File,session->InitialParts) : nullptr;
            replayHistory(editor,cmd.Action,cmd.File);
            if(parts)
            {
                if(std::any_of(loaded->begin(),loaded->end(),[](const auto& b){return !b.IsPanelSlot() && !b.Count;}))
                {
                    // Upgrade terrain-only and instance-era saves in memory.
                    auto scene=land.state;
                    MillSdf::assemble(scene,*loaded);
                    land.setState(std::move(scene));
                }
                session->Building=loaded;
                editor.notice="Watermill loaded";
            }
            session->Lights=std::move(lights);
            snapshot=true;
            break;
        }
        case A::Undo: case A::Redo:
        {
            auto& src=cmd.Action==A::Undo ? session->Past : session->Future;
            auto& dst=cmd.Action==A::Undo ? session->Future : session->Past;
            replayHistory(editor,cmd.Action,cmd.File);
            if (!src.empty())
            {
                dst.push_back({before,parts});
                session->Lights=std::move(src.back().Lights);
                session->Building=std::move(src.back().Parts);
                src.pop_back();
            }
            break;
        }
        default:
        {
            auto vec = [](const float* p) { return Vec3(p[0],p[1],p[2]); };
            if(session->SparseSources) restorePickSources(*session,vec(cmd.Origin),vec(cmd.Direction));
            auto hit = land.pick(vec(cmd.Origin),vec(cmd.Direction),96.f,false,true);
            if (!hit.hit) throw std::runtime_error("No surface in reach");
            result->HasHit = true;
            result->Hit[0] = hit.position.x;
            result->Hit[1] = hit.position.y;
            result->Hit[2] = hit.position.z;
            editor.material = STONE;
            editor.mode = SDFEditor::Mine;
            switch (cmd.Action)
            {
            case A::Torch:
            {
                auto& lights=session->Lights;
                auto it=std::find_if(lights.begin(),lights.end(),[&](const SdfLamp& l){
                    return length(Vec3(l.X,l.Y,l.Z)-hit.position)<.65f;
                });
                if (it!=lights.end())
                {
                    editor.pushUndoSnapshot();
                    lights.erase(it);
                    editor.notice="Torch removed";
                }
                else
                {
                    if (lights.size()>=128) throw std::runtime_error("Torch limit reached");
                    auto n=normalize(hit.normal);
                    auto p=hit.position;
                    if (n.y<-.35f || hit.material==TREE_WOOD || hit.material==TREE_LEAF || p.y<0 || p.y>128)
                        throw std::runtime_error("Aim at a floor or wall");
                    SdfLamp lamp{p.x,p.y,p.z,n.x,n.y,n.z};
                    if (unsupported(land,lamp)) throw std::runtime_error("Unstable torch support");
                    editor.pushUndoSnapshot();
                    lights.push_back(lamp);
                    editor.notice="Torch mounted";
                }
                break;
            }
            case A::Pick:
                result->Material=hit.material;
                if (auto* shape=land.findPrimitive(hit.primId))
                    result->Finish=uint8_t(shape->finish);
                else if (auto* chunk=world.find(hit.cellX>>4,hit.cellZ>>4))
                    result->Finish=chunk->finish[(hit.cellZ&15)*16+(hit.cellX&15)];
                break;
            case A::Mine: editor.left(hit,-1,false,false,0,0); break;
            case A::Place: editor.place(hit); break;
            case A::Paint: editor.paint(hit,Finish::Grass); break;
            case A::Rotate: case A::Tilt: case A::Raise: case A::Lower: case A::Grow: case A::Shrink:
            {
                editor.selected = hit.primId ? hit.primId : hit.cutterId;
                const auto* selected = editor.selectedPrim();
                if (!selected) throw std::runtime_error("Aim at a shape");
                if (cmd.Action == A::Rotate || cmd.Action == A::Tilt) editor.rotateSelected(cmd.Action == A::Tilt);
                else
                {
                    auto shape = *selected;
                    editor.pushUndoSnapshot();
                    if (cmd.Action == A::Raise || cmd.Action == A::Lower)
                        shape.position.y += cmd.Action == A::Raise ? editor.grid : -editor.grid;
                    else
                    {
                        const float h = primitiveHalfExtents(shape).y;
                        setPrimitiveHalfExtent(shape,1,std::max(.125f,h+(cmd.Action==A::Grow ? .125f : -.125f)));
                    }
                    computePrimitiveAABB(shape);
                    land.updatePrimitive(shape);
                    editor.notice = "Shape adjusted";
                }
                break;
            }
            case A::PreviewCut: case A::PreviewAdd: case A::Cut: case A::Add:
            {
                const bool cut = cmd.Action == A::Cut || cmd.Action == A::PreviewCut;
                if (session->Device < 0) throw std::runtime_error("Adaptive terrain requires CUDA");
                editor.mode = SDFEditor::Build;
                editor.shape = cut ? SDF_SPHERE : SDF_ROUNDED_BOX;
                editor.op = cut ? SDF_SUBTRACT : SDF_UNION;
                editor.material = ASHLAR;
                editor.rounding = .1f;
                if (cmd.Action==A::PreviewCut || cmd.Action==A::PreviewAdd)
                {
                    const auto ghost = editor.previewPlacement(hit);
                    result->Hit[0]=ghost.position.x;
                    result->Hit[1]=ghost.position.y;
                    result->Hit[2]=ghost.position.z;
                }
                else editor.place(hit);
                break;
            }
            default: throw std::runtime_error("Unknown tool");
            }
            snapshot=cmd.Action!=A::Pick && cmd.Action!=A::PreviewCut && cmd.Action!=A::PreviewAdd;
        }
        }
        if (snapshot)
        {
            // These actions each push one SDFEditor snapshot, including torch-only edits.
            session->Past.push_back({before,parts});
            if (session->Past.size()>64) session->Past.pop_front();
            session->Future.clear();
            auto& lights=session->Lights;
            lights.erase(std::remove_if(lights.begin(),lights.end(),[&](auto& l){return unsupported(land,l);}),lights.end());
        }
        result->Valid=true;
        result->LampCount=int(session->Lights.size());
        std::copy(session->Lights.begin(),session->Lights.end(),result->Lamps);
        collectDirty();
        result->PrimitiveCount = int(land.state.primitives.size());
        result->VoxelCount = int(land.state.voxelEdits.size());
        std::snprintf(result->Message,sizeof(result->Message),"%s",editor.notice.c_str());
        return true;
    }
    catch (const std::exception& e)
    {
        std::snprintf(result->Message,sizeof(result->Message),"%s",e.what());
        return false;
    }
}

// Reproduce the source runtime benchmark's CPU-generated 8x8 working
// set, one-source halo, and alternating cross-boundary brush exactly.
// The normal streamer has a larger cache and a different generation policy.
const char* SdfBenchmarkWindow(SdfSession* session,int x,int z,int edit,int parity,SdfWindow* out)
{
    if(!session || !out || session->Device<0) return "Window requires a CUDA session";
    try
    {
        *out={};
        auto& land=session->Editor.land;
        auto& world=land.terrain;
        const int ox=x*64,oz=z*64;
        if(edit)
        {
            const int a=ox+63,b=oz+48,y=int(terrainHeight(float(a),float(b)))+4;
            land.setVoxelEdit(a,y,b,parity?BRICK:AIR);
            land.setVoxelEdit(a+1,y,b,parity?BRICK:AIR);
            land.setTerrainPaint(a+1,b+1,parity?Finish::Snow:Finish::Grass);
        }
        for(auto it=world.chunks.begin();it!=world.chunks.end();)
        {
            auto& c=*it->second;
            if(c.cx<4*x-1 || c.cz<4*z-1 || c.cx>=4*x+9 || c.cz>=4*z+9) it=world.chunks.erase(it);
            else ++it;
        }
        for(int j=-1;j<=8;++j)
            for(int i=-1;i<=8;++i)
            {
                auto* c=world.generate(4*x+i,4*z+j);
                land.prepareTerrainChunk(*c);
                if(i>=0 && j>=0 && i<8 && j<8 && c->dirty)
                    out->Masks[i/4+2*(j/4)]|=uint16_t(1u<<(i%4+4*(j%4)));
            }
        out->Height=terrainHeight(float(ox+64),float(oz+64));
        out->Sources=int(world.chunks.size());
        return nullptr;
    }
    catch(const std::exception& e) { session->Error=e.what(); return session->Error.c_str(); }
}

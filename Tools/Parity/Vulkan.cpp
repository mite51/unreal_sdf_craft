// Original runtime benchmark renderer, editor, source generation and adaptive
// engine, with the tile order and edit masks recorded by the UE replay.
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include "renderer.h"
#include "terrain_gpu.h"
#include "terrain_mesh.h"
#include "sdf_editor.h"
#include "source_jobs.h"
#include "trees/forest_renderer.h"
#include "sprites.h"
#include "textures.h"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_vulkan.h"
#include "Frustum.inl"
#include "Replay.h"
#include "Capture.h"
#include <thread>
#include <execution>

static void edit(SDFEditor& editor,const SdfCommand& c,const Replay& replay) {
    using A=SdfAction;
    if (c.Action==A::Undo || c.Action==A::Redo) {editor.undo(c.Action==A::Redo);return;}
    if (c.Action==A::Load) {
        editor.file=replay.input/"step1.sdf";
        require(editor.restore(),"Reload failed");
        return;
    }
    auto vec=[](const float* p){return Vec3(p[0],p[1],p[2]);};
    auto hit=editor.land.pick(vec(c.Origin),vec(c.Direction),96.f,false,true);
    require(hit.hit,"Vulkan replay missed");
    editor.material=STONE;
    editor.mode=SDFEditor::Mine;
    if(c.Action==A::Mine) editor.left(hit,-1,false,false,0,0);
    else if(c.Action==A::Place) editor.place(hit);
    else {
        bool cut=c.Action==A::Cut;
        editor.mode=SDFEditor::Build;
        editor.shape=cut?SDF_SPHERE:SDF_ROUNDED_BOX;
        editor.op=cut?SDF_SUBTRACT:SDF_UNION;
        editor.material=ASHLAR;
        editor.rounding=.1f;
        editor.place(hit);
    }
}

int main(int argc,char** argv) try {
    require(argc==3,"Vulkan.exe capture output.csv");
    Replay replay(argv[1]);
    std::ofstream log(argv[2]);
    log.exceptions(std::ios::failbit|std::ios::badbit);
    log<<"edit,action,generated,source_ms,editor_ms,resident_ms,mesh_ms,adaptive_ms,kernel_ms,upload_ms,frame_ms,idle_ms,total_ms,vertices\n";
    auto editor=std::make_unique<SDFEditor>();
    auto& land=editor->land;
    auto& world=land.terrain;
    auto lib=std::make_unique<TreePrefabs::Library>();
    std::vector<int> slots;
    for(int i=0;i<TreePrefabs::slotCount;i++) if(TreePrefabs::supported(i/20,(i/5)%4)) slots.push_back(i);
    std::for_each(std::execution::par,slots.begin(),slots.end(),[&](int i){
        (*lib)[i]=TreePrefabs::generate(TreePrefabs::catalogRecipe(i/20,(i/5)%4,i%5));
    });
    world.trees.prefabs=lib.get();
    SDFState initial;
    require(loadSDFState(initial,replay.input/"step0.sdf"),"Invalid initial scene");
    land.setState(std::move(initial));
    require(glfwInit(),"GLFW failed");
    glfwWindowHint(GLFW_CLIENT_API,GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE,GLFW_FALSE);
    auto* window=glfwCreateWindow(2560,1440,"Parity",nullptr,nullptr);
    require(window!=nullptr,"Window failed");
    Renderer renderer;
    renderer.init(window,generateClassicTextures(),TEX_SIZE,CLASSIC_LAYER_COUNT,loadSprites(),SPRITE_SIZE,SPRITE_COUNT,true);
    renderer.setVsync(false);
    ForestRenderer forest;
    forest.upload(renderer,*lib);
    GpuTerrain gpu(16);
    SourceJobs sources;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<DrawItem> items;
    auto frame=[&](){
        FrameParams fp;
        fp.camPos={22.2f,57.4f,-288};
        auto dir=normalize(Vec3{16,53.3f,-300}-fp.camPos);
        fp.viewProj=perspective(2.f*atanf(tanf(36.f*.01745329252f)/renderer.aspect()),renderer.aspect(),.1f,900.f)*
                    lookDir(fp.camPos,dir,{0,1,0});
        fp.sunDir=normalize({.45f,.8f,.32f});fp.skyColor={.36f,.58f,.88f};fp.fogStart=500;fp.fogEnd=800;
        auto frustum=makeFrustum(fp.viewProj);
        items.clear();
        forest.beginFrame();
        for(auto& kv:world.chunks) {
            auto& c=*kv.second;
            if(!c.mesh && !c.terrainResident) continue;
            Vec3 mn(float(c.cx*16),0,float(c.cz*16));
            if(!boxVisible(frustum,mn,mn+Vec3(16,128,16))) continue;
            if(c.mesh) items.push_back({c.mesh,mn});
            for (const auto& k:c.prefabTrees) {
                auto box=TreePrefabs::bounds(k,(*lib)[TreePrefabs::slot(k)].skeleton);
                if(boxVisible(frustum,box.lo-Vec3(1,1,1),box.hi+Vec3(1,1,1)))
                    forest.place(renderer,land,k,fp.camPos,items);
            }
        }
        fp.forest=&forest.finish(renderer);
        for(auto t:gpu.tiles()) if(t.mesh) {
            Vec3 mn(float(t.x*64),0,float(t.z*64));
            if(boxVisible(frustum,mn,mn+Vec3(64,128,64))) items.push_back({t.mesh,mn});
        }
        glfwPollEvents();ImGui_ImplVulkan_NewFrame();ImGui_ImplGlfw_NewFrame();ImGui::NewFrame();ImGui::Render();
        renderer.drawFrame(fp,items,{},{});
        renderer.waitIdle();
    };
    frame();
    for(int i=0;i<=13;i++) {
        audit::step=i;
        auto cmd=replay.command(i);
        int generated=0,nv=0;
        double source=0,mesh=0,adaptive=0,kernel=0,upload=0;
        std::vector<std::pair<int,int>> jobs;
        for(auto b:replay.batches[i]) jobs.emplace_back(b.x,b.z);
        if (!i) gpu.retain(renderer,jobs);
        for(auto& kv:world.chunks) kv.second->dirty=false;
        auto start=Clock::now();
        if(i) edit(*editor,cmd,replay);
        double editorMs=elapsed(start);
        if(audit::dir) audit::action(land,int(cmd.Action));
        const bool fresh=cmd.Action==SdfAction::Cut || cmd.Action==SdfAction::Add ||
                         cmd.Action==SdfAction::Mine || cmd.Action==SdfAction::Place;
        if(fresh) for(auto tile:replay.batches[0]) {
            int mask=0,expected=0;
            for(int n=0;n<16;n++) if(world.find(4*tile.x+n%4,4*tile.z+n/4)->dirty) mask|=1<<n;
            for(auto b:replay.batches[i]) if(b.x==tile.x && b.z==tile.z) expected=b.mask;
            require(mask==expected,"Original editor dirtied different chunks");
        }
        for(auto b:replay.batches[i]) {
            auto t=Clock::now();
            std::vector<SourceJobs::Coord> missing;
            for(int z=4*b.z-1;z<=4*b.z+4;z++) for(int x=4*b.x-1;x<=4*b.x+4;x++)
                if(!world.find(x,z)) missing.emplace_back(x,z);
            if(!missing.empty()) {
                require(!i,"Missing source on warm edit");
                sources.submit(world,missing);
                std::vector<std::unique_ptr<Chunk>> ready;
                while(!sources.poll(ready)) std::this_thread::yield();
                for(auto& c:ready) world.insertGenerated(std::move(c));
                for(auto [x,z]:missing) land.prepareTerrainChunk(*world.find(x,z));
            }
            generated+=int(missing.size());
            source+=elapsed(t);
        }
        auto residentStart=Clock::now();
        gpu.build(land,renderer,jobs);
        double resident=elapsed(residentStart);
#ifdef PARITY_PROFILE
        ProfileEdit tag(i);
#endif
        for(auto b:replay.batches[i]) {
            int sdf=0;
            for(int n=0;n<16;n++) if(b.mask&(1<<n)) {
                auto& c=*world.find(b.x*4+n%4,b.z*4+n/4);
                auto t=Clock::now();
                if(land.isSDFChunk(c.cx,c.cz)) {
                    sdf|=1<<n;
                    land.mesh(c,vertices,indices);
                    adaptive+=elapsed(t);
                    kernel+=land.lastSdfBuildMs();
                    c.terrainResident=false;
                } else {
                    land.prepareTerrainChunk(c);
                    TerrainMesh::meshGeneratedTrees(world,c,vertices,indices);
                    c.terrainResident=true;
                }
                mesh+=elapsed(t);
                nv+=int(vertices.size());
                t=Clock::now();
                renderer.destroyMesh(c.mesh);
                c.mesh=renderer.createMesh(vertices,indices);
                upload+=elapsed(t);
                c.dirty=c.urgent=false;
            }
            require(sdf==b.sdf,"Adaptive mask mismatch");
            audit::tile(land,b.x,b.z,b.mask,0,0,0,0,0);
        }
        auto draw=Clock::now();
        frame();
        double frameMs=elapsed(draw),total=elapsed(start);
        if(!i) for(int j=0;j<4;j++) frame();
        auto idle=Clock::now();
        frame();
        log<<i<<','<<int(cmd.Action)<<','<<generated<<','<<source<<','<<editorMs<<','<<resident<<','
           <<mesh<<','<<adaptive<<','<<kernel<<','<<upload<<','<<frameMs<<','<<elapsed(idle)<<','<<total<<','<<nv<<std::endl;
        if(audit::dir && i==13) {renderer.requestScreenshot(audit::path("Workshop.png").string());frame();}
    }
    forest.release(renderer);
    gpu.clear(renderer);
    for(auto& kv:world.chunks) renderer.destroyMesh(kv.second->mesh);
    renderer.shutdown();glfwDestroyWindow(window);glfwTerminate();
    return 0;
} catch(const std::exception& e) {fprintf(stderr,"FAIL %s\n",e.what());return 1;}

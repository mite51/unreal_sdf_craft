// Private reference harness. Stream.inl comes from the source game's
// streamChunks and remeshChunk with the target footprint shared with UE.
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include "renderer.h"
#include "terrain_gpu.h"
#include "terrain_mesh.h"
#include "sdf_editor.h"
#include "source_jobs.h"
#include "trees/forest_renderer.h"
#include "trees/clump_batch_cache.h"
#include "sprites.h"
#include "textures.h"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_vulkan.h"
#include "Frustum.inl"
#include "Replay.h"
#include "WorkshopRoute.h"
#include <execution>
#include <set>
#include <cmath>
#include <sstream>

struct App {
    Renderer renderer;
    SDFEditor editor;
    World& world=editor.land.terrain;
    bool gpuTerrain=true,computeChunkMetrics=false;
    std::unique_ptr<SourceJobs> sourceJobs;
    std::unique_ptr<GpuTerrain> terrainGpu;
    Vec3 camPos;
    int radius=0;
    ClumpBatchCache clumpCache;
    unsigned remeshes=0;
    std::vector<Vertex> scratchVerts;
    std::vector<uint32_t> scratchIndices;
};
#include "Stream.inl"

static void apply(SDFEditor& editor,const SdfCommand& c) {
    using A=SdfAction;
    if(c.Action==A::Undo) {editor.undo(false);return;}
    auto vec=[](const float* p){return Vec3(p[0],p[1],p[2]);};
    auto hit=editor.land.pick(vec(c.Origin),vec(c.Direction),96.f,false,true);
    require(hit.hit,"Vulkan missed edit");
    editor.material=STONE;
    editor.mode=SDFEditor::Mine;
    if(c.Action==A::Mine) editor.left(hit,-1,false,false,0,0);
    else {
        editor.mode=SDFEditor::Build;
        editor.shape=SDF_SPHERE;
        editor.op=SDF_SUBTRACT;
        editor.material=ASHLAR;
        editor.rounding=.1f;
        editor.place(hit);
    }
}

int main(int argc,char** argv) try {
    using namespace WorkshopRoute;
    const bool audit=argc==6 && std::string(argv[5])=="audit";
    require(argc==5 || audit,"Route.exe fixture output height loops [audit]");
    const auto started=Clock::now();
    const std::filesystem::path output=argv[2];
    const int height=std::stoi(argv[3]), loops=std::stoi(argv[4]);
    auto instance=std::make_unique<App>();
    auto& app=*instance;
    auto& land=app.editor.land;
    auto& renderer=app.renderer;
    auto& world=app.world;
    auto lib=std::make_unique<TreePrefabs::Library>();
    std::vector<int> slots;
    for(int i=0;i<TreePrefabs::slotCount;i++) if(TreePrefabs::supported(i/20,(i/5)%4)) slots.push_back(i);
    std::for_each(std::execution::par,slots.begin(),slots.end(),[&](int i){
        (*lib)[i]=TreePrefabs::generate(TreePrefabs::catalogRecipe(i/20,(i/5)%4,i%5));
    });
    double catalog=elapsed(started);
    world.trees.prefabs=lib.get();
    SDFState initial;
    require(loadSDFState(initial,argv[1]),"Invalid initial scene");
    land.setState(std::move(initial));
    require(glfwInit(),"GLFW failed");
    glfwWindowHint(GLFW_CLIENT_API,GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE,GLFW_FALSE);
    // A decorated 1440p window can lose client height to the caption
    // when the requested surface matches the Windows desktop.
    glfwWindowHint(GLFW_DECORATED,GLFW_FALSE);
    auto* window=glfwCreateWindow(height*16/9,height,"Workshop",nullptr,nullptr);
    require(window,"Window failed");
    int actualW=0,actualH=0;
    auto verifySize=[&](){
        glfwGetFramebufferSize(window,&actualW,&actualH);
        require(actualW==height*16/9 && actualH==height,"Vulkan framebuffer size mismatch");
    };
    verifySize();
    renderer.init(window,generateClassicTextures(),TEX_SIZE,CLASSIC_LAYER_COUNT,loadSprites(),SPRITE_SIZE,SPRITE_COUNT,true);
    renderer.setVsync(false);
    verifySize();
    require(std::abs(renderer.aspect()-16.f/9.f)<.0001f,"Wrong swapchain aspect");
    app.terrainGpu=std::make_unique<GpuTerrain>(16);
    app.sourceJobs=std::make_unique<SourceJobs>();
    auto& gpu=*app.terrainGpu;
    ForestRenderer forest;
    forest.upload(renderer,*lib);
    std::vector<DrawItem> items;
    std::ostringstream plan,frames,edits;
    plan<<"step,cycle,phase,frame,action,x,y,z,hour\n"<<std::fixed<<std::setprecision(4);
    frames<<"step,elapsed_ms,frame_ms,gpu_ms,live_tiles,queue,stream_ms,wait_ms,record_ms,submit_ms,present_ms,source_bytes,count_bytes\n";
    edits<<"step,action,stream_ms,submit_ms,idle_ms,dirty,uploaded_bytes\n";
    int step=0,actions=0;
    auto begin=Clock::now(),prev=begin;
    bool ready=false;
    for(int cycle=0;cycle<loops;cycle++)for(int part=0;part<Count;part++)for(int i=0;i<Length[part];i++){
        const auto p=sample(part,i);
        app.camPos={p.X,p.Y,p.Z};
        app.radius=part==Spawn?0:1;
        const auto& c=p.Command;
        const bool edit=c.Action!=SdfAction::Workshop;
        plan<<++step<<','<<cycle<<','<<Labels[part]<<','<<i<<','<<int(c.Action)<<','<<p.X<<','<<p.Y<<','<<p.Z<<','<<p.Hour<<'\n';
        const auto input=Clock::now();
        int dirty=0;
        if(edit){
            require(ready,"Edited before ready");
            apply(app.editor,c);
            ++actions;
            for(auto& kv:world.chunks) dirty+=kv.second->dirty;
            require(dirty,"No edit");
        }
        const auto bytes=gpu.uploadedBytes;
        do {
            auto start=Clock::now();
            ready=streamChunks(app);
            double stream=elapsed(start);
            FrameParams fp;
            fp.camPos=app.camPos;
            fp.viewProj=perspective(70.f*.01745329252f,renderer.aspect(),.1f,900.f)*
                lookDir(fp.camPos,normalize(Vec3{p.Tx,p.Ty,p.Tz}-fp.camPos),{0,1,0});
            const float angle=(p.Hour-12.f)*.26179939f;
            fp.sunDir=normalize({.45f+sinf(angle),.8f*cosf(angle),.32f});
            fp.skyColor={.36f,.58f,.88f};fp.fogStart=500;fp.fogEnd=800;
            fp.timeFoliage=true;
            fp.materialMode=MaterialMode::Baked;
            auto frustum=makeFrustum(fp.viewProj);
            items.clear();
            forest.beginFrame();
            for(auto& kv:world.chunks) {
                auto& chunk=*kv.second;
                if(!chunk.mesh && !chunk.terrainResident) continue;
                if(abs((chunk.cx>>2)-(floorToInt(p.X)>>6))>app.radius ||
                   abs((chunk.cz>>2)-(floorToInt(p.Z)>>6))>app.radius) continue;
                Vec3 mn(float(chunk.cx*16),0,float(chunk.cz*16));
                if(!boxVisible(frustum,mn,mn+Vec3(16,128,16))) continue;
                if(chunk.mesh) items.push_back({chunk.mesh,mn});
                for(const auto& k:chunk.prefabTrees){
                    auto box=TreePrefabs::bounds(k,(*lib)[TreePrefabs::slot(k)].skeleton);
                    if(boxVisible(frustum,box.lo-Vec3(1,1,1),box.hi+Vec3(1,1,1)))
                        forest.place(renderer,land,k,fp.camPos,items);
                }
            }
            fp.forest=&forest.finish(renderer);
            for(auto t:gpu.tiles()) if(t.mesh){
                Vec3 mn(float(t.x*64),0,float(t.z*64));
                if(boxVisible(frustum,mn,mn+Vec3(64,128,64)))items.push_back({t.mesh,mn});
            }
            glfwPollEvents();ImGui_ImplVulkan_NewFrame();ImGui_ImplGlfw_NewFrame();ImGui::NewFrame();ImGui::Render();
            renderer.drawFrame(fp,items,{},{});
            if(edit && ready){
                const auto submit=elapsed(input);
                renderer.waitIdle();
                edits<<step<<','<<int(c.Action)<<','<<stream<<','<<submit<<','<<elapsed(input)<<','<<dirty<<','<<gpu.uploadedBytes-bytes<<'\n';
            }
            const double ms=elapsed(prev);
            prev=Clock::now();
            const auto& cpu=renderer.frameCpu;
            frames<<step<<','<<elapsed(begin)<<','<<ms<<','<<renderer.sceneMs<<','<<gpu.tiles().size()<<','
                <<int(app.sourceJobs->busy())<<','<<stream<<','<<cpu.waitMs<<','<<cpu.recordMs<<','<<cpu.submitMs<<','
                <<cpu.presentMs<<','<<gpu.uploadedBytes<<','<<gpu.readbackBytes<<'\n';
            require(elapsed(input)<30000,"Vulkan route stalled");
        } while(!ready && (edit || i+1==Length[part]));
        if(audit && (edit || (part==Grow && i+1==Length[part])))
            require(saveSDFState(land.state,output/("state"+std::to_string(actions)+".sdf")),"Save failed");
    }
    verifySize();
    require(!renderer.vsyncEnabled(),"Vulkan VSync active");
    std::ofstream(output/"play.csv")<<frames.str();
    std::ofstream(output/"route.csv")<<plan.str();
    std::ofstream(output/"edits.csv")<<edits.str();
    std::ofstream(output/"settings.json")<<"{\"height\":"<<actualH<<",\"width\":"<<actualW<<",\"catalogMs\":"<<catalog
        <<",\"actions\":"<<actions<<",\"vsync\":0,\"screen\":100,\"aa\":0}\n";
    renderer.requestScreenshot((output/"Workshop.png").string());
    FrameParams fp;
    fp.camPos=app.camPos;
    fp.viewProj=perspective(70.f*.01745329252f,renderer.aspect(),.1f,900.f)*lookDir(fp.camPos,normalize(Vec3{16,53.3f,-300}-fp.camPos),{0,1,0});
    fp.sunDir=normalize({.45f,.8f,.32f});fp.skyColor={.36f,.58f,.88f};fp.fogStart=500;fp.fogEnd=800;
    fp.materialMode=MaterialMode::Baked;
    fp.forest=&forest.finish(renderer);
    ImGui_ImplVulkan_NewFrame();ImGui_ImplGlfw_NewFrame();ImGui::NewFrame();ImGui::Render();
    renderer.drawFrame(fp,items,{},{});
    renderer.waitIdle();
    forest.release(renderer);
    gpu.clear(renderer);
    for(auto& kv:world.chunks) renderer.destroyMesh(kv.second->mesh);
    renderer.shutdown();glfwDestroyWindow(window);glfwTerminate();
    return 0;
} catch(const std::exception& e){fprintf(stderr,"FAIL %s\n",e.what());return 1;}

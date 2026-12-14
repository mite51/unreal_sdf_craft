#pragma once
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <string>
#include "sdf_world.h"

// Compiled into private audit binaries only. Never write into either game's saves.
namespace audit {
namespace fs=std::filesystem;
inline const char* dir=[]() { auto path=std::getenv("SDF_AUDIT"); return path && *path ? path : nullptr; }();
inline int step=0;
inline fs::path path(const std::string& name) { return fs::path(dir)/name; }
inline std::string key(int x,int z) {
    return std::to_string(step)+"_"+std::to_string(x)+"_"+std::to_string(z);
}
struct Record {
    std::ofstream out;
    Record(const std::string& name):out(path(name),std::ios::binary) {
        out.exceptions(std::ios::failbit|std::ios::badbit);
    }
    template<class T> void add(const T& t) {out.write(reinterpret_cast<const char*>(&t),sizeof(t));}
    template<class T> void list(const std::vector<T>& v) {
        add(v.size());
        for (const auto& e:v) add(e);
    }
};
// Record fields explicitly so that host compiler padding cannot mask a mismatch.
inline void field(const TerrainChunkUpload& t,float lo,float hi,const std::vector<VoxelOpGPU>& v,
                  const std::vector<SDFPrimitive>& shapes,const RefinementParams& p) {
    if (!dir || step>13) return;
    Record r("field_"+key(t.chunkOriginX/16,t.chunkOriginZ/16)+".bin");
    r.add(t.chunkOriginX);r.add(t.chunkOriginZ);r.add(t.enabled);
    r.add(t.cornerH);r.add(t.colMat);r.add(t.colFinish);r.add(t.shapedY);
    r.add(lo);r.add(hi);r.list(v);r.list(shapes);
    r.add(p.baseMode);r.add(p.coarseCellSize);r.add(p.errorThreshold);r.add(p.maxRounds);
    r.add(p.edgeSamples);r.add(p.maxTrisBudget);r.add(p.minEdgeLength);r.add(p.flexiLambdaDev);
    r.add(p.useManifoldCells);r.add(p.useFlexiDiag);r.add(p.useCentroidCheck);r.add(p.useMaterialSeams);
    r.add(p.useOhtakeFlips);r.add(p.flipsPerRound);r.add(p.useOhtakeQEF);r.add(p.relaxStrength);
    r.add(p.useFlatCollapse);r.add(p.useFlexiAdamPolish);r.add(p.polishSteps);
    r.add(p.creaseSplitNormals);r.add(p.creaseAngleDeg);
}
inline void tile(SDFLandscape& land,int x,int z,unsigned mask,int generated,double source,
                 double mesh,double adaptive,double kernel) {
    if (!dir || step>13) return;
    unsigned sdf=0;
    for (int n=0;n<16;n++) if (mask & (1u<<n)) {
        int cx=4*x+n%4,cz=4*z+n/4;
        auto& c=*land.terrain.find(cx,cz);
        if (land.isSDFChunk(cx,cz)) sdf|=1u<<n;
        Record r("terrain_"+key(cx,cz)+".bin");
        r.list(c.blocks);r.add(c.cornerH);r.add(c.shapedY);r.add(c.finish);r.add(c.mountain);
    }
    std::ofstream(path("tiles.csv"),std::ios::app)<<step<<','<<x<<','<<z<<','<<mask<<','<<sdf<<','
        <<generated<<','<<source<<','<<mesh<<','<<adaptive<<','<<kernel<<'\n';
}
inline void action(const SDFLandscape& land,int id) {
    if (!dir || step>13) return;
    std::ofstream(path("actions.csv"),std::ios::app)<<step<<','<<id<<','<<land.state.primitives.size()
        <<','<<land.state.voxelEdits.size()<<'\n';
    if ((step==0 || step==1) && !saveSDFState(land.state,path("step"+std::to_string(step)+".sdf")))
        throw std::runtime_error("Could not capture scene");
}
}

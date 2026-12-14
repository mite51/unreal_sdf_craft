#include "SceneUpload.h"
#include <cstdio>

namespace {
void require(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
template<class T> void compare(const T* device,const T* source,size_t bytes) {
    require(device && reinterpret_cast<uintptr_t>(device)%alignof(T)==0,"Bad device alignment");
    std::vector<unsigned char> result(bytes);
    require(cudaMemcpy(result.data(),device,bytes,cudaMemcpyDeviceToHost)==cudaSuccess,"Readback failed");
    require(!std::memcmp(result.data(),source,bytes),"Scene data changed");
}
}

int main() try {
    ClipBatch batch;
    TerrainChunkUpload field{};
    field.chunkOriginX=-16;
    field.chunkOriginZ=48;
    field.cornerH[440]=3.5f;
    field.colMat[399]=11;
    field.colFinish[0]=24;
    field.shapedY[3]=-1;
    std::vector<VoxelOpGPU> voxels(3);
    voxels.back().material=32;
    std::vector<SDFPrimitive> shapes(2);
    shapes.back().id=27;
    SDFSceneGPU scene{};
    require(!uploadScene(scene,field,voxels,shapes),"Unexpected upload outside worker");
    ClipScope scope(batch,0,0,true);
    require(uploadScene(scene,field,voxels,shapes),"Missing packed upload");
    require(scene.terrain.chunkOriginX==-16 && scene.terrain.chunkOriginZ==48 &&
            scene.terrain.enabled && scene.numVoxelOps==3 && scene.numPrimitives==2,"Bad descriptor");
    compare(scene.terrain.d_cornerH,field.cornerH,sizeof(field.cornerH));
    compare(scene.terrain.d_colMat,field.colMat,sizeof(field.colMat));
    compare(scene.terrain.d_colFinish,field.colFinish,sizeof(field.colFinish));
    compare(scene.terrain.d_shapedY,field.shapedY,sizeof(field.shapedY));
    compare(scene.d_voxelOps,voxels.data(),voxels.size()*sizeof(VoxelOpGPU));
    compare(scene.d_primitives,shapes.data(),shapes.size()*sizeof(SDFPrimitive));

    // Nested captures must select their own scratch and restore the caller's.
    {
        ClipScope other(batch,1,1,true);
        require(batchScratch()==&batch.workers[1],"Shared scratch among workers");
        {
            ClipScope disabled(batch,0,0,false);
            require(!batchScratch(),"Disabled capture retained worker scratch");
        }
        require(batchScratch()==&batch.workers[1],"Lost nested worker");
    }
    require(batchScratch()==&batch.workers[0],"Lost outer worker");
    require(uploadScene(scene,{}, {}, {}),"Empty field update failed");
    TerrainChunkUpload empty{};
    compare(scene.terrain.d_cornerH,empty.cornerH,sizeof(empty.cornerH));
    auto* base=scene.terrain.d_cornerH;
    field.cornerH[440]=9.f;
    require(uploadScene(scene,field,{},{}),"Empty edit list failed");
    require(scene.terrain.d_cornerH==base && !scene.d_voxelOps && !scene.d_primitives &&
            !scene.numVoxelOps && !scene.numPrimitives,"Stale edits or allocation");
    compare(base,field.cornerH,sizeof(field.cornerH));
    shapes.resize(65536/sizeof(SDFPrimitive));
    require(!uploadScene(scene,field,{},shapes),"Primitive overflow");
    voxels.resize(65536/sizeof(VoxelOpGPU));
    require(!uploadScene(scene,field,voxels,{}),"Voxel overflow");
    return 0;
} catch (const std::exception& e) { puts(e.what()); return 1; }

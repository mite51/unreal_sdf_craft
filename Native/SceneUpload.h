#pragma once
#include "Clip.h"
#include "ChunkSDFEngine.h"
#include <cuda_runtime.h>
#include <cstring>
#include <stdexcept>

// Pack a complete input snapshot on this worker. The scout and its
// blocking count read follow on the same per-thread stream, so the next
// chunk can safely reuse both buffers. Large edit stacks use the original
// growable arrays, as do workers without a device clip scope.
inline bool uploadScene(SDFSceneGPU& scene, const TerrainChunkUpload& terrain,
                        const std::vector<VoxelOpGPU>& voxels,
                        const std::vector<SDFPrimitive>& shapes) {
    auto* b=batchScratch();
    if (!b) return false;
    constexpr size_t capacity=64*1024;
    constexpr size_t alignment=16;
    static_assert(alignof(VoxelOpGPU)<=alignment && alignof(SDFPrimitive)<=alignment);
    auto align=[=](size_t n) { return (n+alignment-1)&~(alignment-1); };
    const size_t v=align(sizeof(terrain));
    if (voxels.size()>(capacity-v)/sizeof(VoxelOpGPU)) return false;
    const size_t voxelBytes=voxels.size()*sizeof(VoxelOpGPU);
    const size_t p=align(v+voxelBytes);
    if (shapes.size()>(capacity-p)/sizeof(SDFPrimitive)) return false;
    const size_t shapeBytes=shapes.size()*sizeof(SDFPrimitive);

    auto allocated=[](cudaError_t result) {
        if (result==cudaErrorMemoryAllocation) {
            cudaGetLastError();
            return false;
        }
        if (result!=cudaSuccess) throw std::runtime_error(cudaGetErrorString(result));
        return true;
    };
    if (!b->uploadHost && !allocated(cudaMallocHost(&b->uploadHost,capacity))) return false;
    if (!b->uploadDevice && !allocated(cudaMalloc(&b->uploadDevice,capacity))) return false;
    std::memcpy(b->uploadHost,&terrain,sizeof(terrain));
    if (voxelBytes) std::memcpy(b->uploadHost+v,voxels.data(),voxelBytes);
    if (shapeBytes) std::memcpy(b->uploadHost+p,shapes.data(),shapeBytes);
    auto result=cudaMemcpyAsync(b->uploadDevice,b->uploadHost,p+shapeBytes,cudaMemcpyHostToDevice);
    if (result!=cudaSuccess) throw std::runtime_error(cudaGetErrorString(result));

    const auto* field=reinterpret_cast<const TerrainChunkUpload*>(b->uploadDevice);
    scene.terrain.chunkOriginX=terrain.chunkOriginX;
    scene.terrain.chunkOriginZ=terrain.chunkOriginZ;
    scene.terrain.enabled=terrain.enabled;
    scene.terrain.d_cornerH=field->cornerH;
    scene.terrain.d_colMat=field->colMat;
    scene.terrain.d_colFinish=field->colFinish;
    scene.terrain.d_shapedY=field->shapedY;
    scene.d_voxelOps=voxelBytes ? reinterpret_cast<const VoxelOpGPU*>(b->uploadDevice+v) : nullptr;
    scene.numVoxelOps=unsigned(voxels.size());
    scene.d_primitives=shapeBytes ? reinterpret_cast<const SDFPrimitive*>(b->uploadDevice+p) : nullptr;
    scene.numPrimitives=unsigned(shapes.size());
    return true;
}

#pragma once
#include <cuda_runtime.h>
#include "ChunkSDFEngine.h"
#include <list>
#include <memory>
#include <mutex>

// One history per terrain session. A shared reference pins immutable GPU
// buffers until both clipping and any CPU fallback have finished.
struct MeshVersion;
struct RemeshCache {
    std::mutex lock;
    std::list<std::shared_ptr<MeshVersion>> recent;
    size_t bytes = 0;
    bool enabled, verify, refine;
    std::string trace;
    RemeshCache();
};
inline thread_local RemeshCache* SdfHistory = nullptr;
struct RemeshScope {
    RemeshCache* previous = SdfHistory;
    explicit RemeshScope(RemeshCache& cache, bool active) {
        SdfHistory = active && cache.enabled ? &cache : nullptr;
    }
    ~RemeshScope() { SdfHistory = previous; }
};

class RemeshJob {
    std::shared_ptr<MeshVersion> source, pending;
    void report(unsigned count, unsigned coarse, const unsigned* counters);
public:
    const ExportVertexGPU* lookup(const TerrainChunkUpload&, float, float,
        const std::vector<VoxelOpGPU>&, const std::vector<SDFPrimitive>&,
        const RefinementParams&, unsigned& count);
    void commit();
    void stage(const ExportVertexGPU*, unsigned count, unsigned coarse);
    ~RemeshJob();
};

#define CUDA_API_PER_THREAD_DEFAULT_STREAM 1
#include "Remesh.h"
#include "Clip.h"
#include "CellReuse.h"
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <tuple>

namespace {
constexpr size_t MiB = 1024 * 1024, Limit = 192 * MiB;
constexpr size_t CellBytes = CellSlots * sizeof(SolvedCell) + ReuseCounterCount * sizeof(unsigned);
constexpr size_t ScoreBytes = ScoreSlots * sizeof(EdgeScore);
bool setting(const char* name, bool fallback) {
    auto* value = std::getenv(name);
    return value ? std::strcmp(value, "0") != 0 : fallback;
}
void check(cudaError_t result) {
    if (result != cudaSuccess) throw std::runtime_error(cudaGetErrorString(result));
}
template<class T> bool allocate(T*& ptr, size_t size) {
    auto result = cudaMalloc(&ptr, size);
    if (result == cudaErrorMemoryAllocation) {
        cudaGetLastError();
        return false;
    }
    check(result);
    return true;
}
auto settings(const RefinementParams& p) {
    return std::tie(p.baseMode,p.coarseCellSize,p.errorThreshold,p.maxRounds,p.edgeSamples,
        p.maxTrisBudget,p.minEdgeLength,p.flexiLambdaDev,p.useManifoldCells,p.useFlexiDiag,
        p.useCentroidCheck,p.useMaterialSeams,p.useOhtakeFlips,p.flipsPerRound,p.useOhtakeQEF,
        p.relaxStrength,p.useFlatCollapse,p.useFlexiAdamPolish,p.polishSteps,p.creaseSplitNormals,
        p.creaseAngleDeg);
}
bool sameTerrain(const TerrainChunkUpload& a, const TerrainChunkUpload& b) {
    return a.chunkOriginX==b.chunkOriginX && a.chunkOriginZ==b.chunkOriginZ && a.enabled==b.enabled &&
        !std::memcmp(a.cornerH,b.cornerH,sizeof(a.cornerH)) &&
        !std::memcmp(a.colMat,b.colMat,sizeof(a.colMat)) &&
        !std::memcmp(a.colFinish,b.colFinish,sizeof(a.colFinish)) &&
        !std::memcmp(a.shapedY,b.shapedY,sizeof(a.shapedY));
}
template<class T> bool prefix(const std::vector<T>& a, const std::vector<T>& b) {
    return a.size()<=b.size() && (a.empty() || !std::memcmp(a.data(), b.data(), a.size()*sizeof(T)));
}
}

struct MeshVersion {
    TerrainChunkUpload terrain;
    RefinementParams params;
    float low, high;
    std::vector<VoxelOpGPU> voxels;
    std::vector<SDFPrimitive> shapes;
    SolvedCell* cells = nullptr;
    EdgeScore* scores = nullptr; // tail of the cells allocation
    ExportVertexGPU* vertices = nullptr;
    unsigned count = 0;
    size_t bytes() const { return count*sizeof(ExportVertexGPU) + (cells ? CellBytes : 0) + (scores ? ScoreBytes : 0); }
    ~MeshVersion() {
        if (cells) cudaFree(cells);
        if (vertices) cudaFree(vertices);
    }

    // Only a final operation can use the recorded distances. An insertion
    // earlier in the chronological merge could affect every later decision.
    bool appended(const MeshVersion& next, CellReuse& reuse) const {
        if (!cells || !prefix(voxels,next.voxels) || !prefix(shapes,next.shapes)) return false;
        if (next.shapes.size()==shapes.size()+1 && voxels.size()==next.voxels.size()) {
            const auto& p = next.shapes.back();
            if (!voxels.empty() && voxels.back().afterPrimId>=p.id) return false;
            if (p.operation!=SDF_UNION && p.operation!=SDF_UNION_BLEND &&
                p.operation!=SDF_SUBTRACT && p.operation!=SDF_SUBTRACT_BLEND) return false;
            if (!(p.blendFactor>=0 && p.blendFactor<1024)) return false;
            reuse.lo = p.aabbMin;
            reuse.hi = p.aabbMax;
            reuse.padding = p.blendFactor;
        } else if (next.voxels.size()==voxels.size()+1 && shapes.size()==next.shapes.size()) {
            const auto& v = next.voxels.back();
            for (const auto& p : shapes) if (p.id>v.afterPrimId) return false;
            reuse.lo = reuse.hi = v.center;
            reuse.padding = 1.25f;
        } else return false;
        return isFinite3(reuse.lo) && isFinite3(reuse.hi);
    }
};

RemeshCache::RemeshCache() : enabled(setting("SDF_INCREMENTAL",true)),
    verify(setting("SDF_VERIFY_INCREMENTAL",false)),
    refine(setting("SDF_INCREMENTAL_REFINE",true)) {
    if (auto* path = std::getenv("SDF_REMESH_TRACE")) trace = path;
}

const ExportVertexGPU* RemeshJob::lookup(const TerrainChunkUpload& terrain, float low, float high,
    const std::vector<VoxelOpGPU>& voxels, const std::vector<SDFPrimitive>& shapes,
    const RefinementParams& params, unsigned& count) {
    if (!SdfHistory || params.useFlexiAdamPolish || params.coarseCellSize < .20f) return nullptr;
    auto& cache = *SdfHistory;
    pending = std::make_shared<MeshVersion>();
    pending->terrain=terrain;
    pending->params=params;
    pending->low=low;
    pending->high=high;
    pending->voxels=voxels;
    pending->shapes=shapes;
    {
        std::lock_guard<std::mutex> guard(cache.lock);
        for (auto i=cache.recent.begin(); i!=cache.recent.end(); ++i) {
            const auto& old=**i;
            if (low!=old.low || !sameTerrain(terrain,old.terrain) || settings(params)!=settings(old.params))
                continue;
            if (high==old.high && shapes.size()==old.shapes.size() && voxels.size()==old.voxels.size() &&
                prefix(old.voxels,voxels) && prefix(old.shapes,shapes)) {
                source=*i;
                cache.recent.splice(cache.recent.begin(),cache.recent,i);
                count=source->count;
                break;
            }
            if (!source && old.appended(*pending,SdfCells)) source=*i;
        }
    }
    if (count) {
        unsigned counters[ReuseCounterCount]{};
        report(count,0,counters);
        return source->vertices;
    }
    size_t free=0, total=0;
    check(cudaMemGetInfo(&free,&total));
    if (free < 512*MiB) {
        std::lock_guard<std::mutex> guard(cache.lock);
        cache.recent.clear();
        cache.bytes=0;
        pending.reset();
        return nullptr;
    }
    if (source) SdfCells.previous=source->cells;
    size_t bytes = CellBytes + (cache.refine ? ScoreBytes : 0);
    if (allocate(pending->cells,bytes)) {
        check(cudaMemset(pending->cells,0,bytes));
        if (cache.refine) {
            pending->scores=reinterpret_cast<EdgeScore*>(reinterpret_cast<char*>(pending->cells)+CellBytes);
            SdfCells.scores=pending->scores;
            SdfCells.priorScores=source ? source->scores : nullptr;
        }
        SdfCells.next=pending->cells;
        if (!cache.trace.empty() || cache.verify)
            SdfCells.counters=reinterpret_cast<unsigned*>(pending->cells + CellSlots);
        SdfCells.verify=cache.verify;
    }
    return nullptr;
}

void RemeshJob::report(unsigned count, unsigned coarse, const unsigned* counters) {
    auto& cache=*SdfHistory;
    if (cache.trace.empty()) return;
    std::lock_guard<std::mutex> guard(cache.lock);
    const auto& t=pending->terrain;
    std::ofstream log(cache.trace,std::ios::app | std::ios::ate);
    if (log.tellp()==0) log<<"x,z,path,vertices,coarse,reused,errors,cache_bytes,scores_reused,first_edges,projection_candidates,projected,flips_reused,flip_candidates,score_errors,projection_errors,flip_errors\n";
    log<<t.chunkOriginX<<','<<t.chunkOriginZ<<','<<(source ? (SdfCells.previous ? "partial":"exact") : "full")
       <<','<<count<<','<<coarse<<','<<counters[CellsReused]<<','<<counters[CellErrors]<<','<<cache.bytes;
    for (unsigned i=ScoresReused; i<ReuseCounterCount; ++i) log<<','<<counters[i];
    log<<'\n';
}

void RemeshJob::stage(const ExportVertexGPU* vertices, unsigned count, unsigned coarse) {
    if (!pending) return;
    unsigned counters[ReuseCounterCount]{};
    if (SdfCells.counters) check(cudaMemcpy(counters,SdfCells.counters,sizeof(counters),cudaMemcpyDeviceToHost));
    report(count,coarse,counters);
    if (counters[ScoreErrors] || counters[ProjectionErrors] || counters[FlipErrors])
        throw std::runtime_error("Incremental refinement mismatch");
    if (counters[CellErrors]) throw std::runtime_error("Incremental coarse vertex mismatch");
    size_t size=count*sizeof(ExportVertexGPU);
    if (count<3 || size>Limit/4 || !allocate(pending->vertices,size)) return;
    check(cudaMemcpyAsync(pending->vertices,vertices,size,cudaMemcpyDeviceToDevice));
    pending->count=count;
    if (!batchScratch()) {
        check(cudaStreamSynchronize(nullptr));
        commit();
    }
}

// Both the GPU clip readback and the fallback export readback wait for
// the preceding device copy. Only then may the other worker find it.
void RemeshJob::commit() {
    if (!pending || !pending->count) return;
    auto& cache=*SdfHistory;
    std::lock_guard<std::mutex> guard(cache.lock);
    cache.recent.push_front(pending);
    cache.bytes+=pending->bytes();
    pending.reset();
    while (cache.bytes>Limit || cache.recent.size()>36) {
        cache.bytes-=cache.recent.back()->bytes();
        cache.recent.pop_back();
    }
}
RemeshJob::~RemeshJob() { SdfCells={}; }

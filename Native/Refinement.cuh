#pragma once
#include "CellReuse.cuh"
#include "DeviceRounds.cuh"

// Four adjacent lanes share a compact candidate, one lane per
// tetrahedral gradient sample. All launches use whole warps.
struct GroupScene { const SDFSceneGPU& source; };
__device__ inline unsigned groupMask() { return 15u << (threadIdx.x & 28u); }
__device__ inline float evalSDFDist(float3 p, const GroupScene& scene) {
    return evalSDFDist(p,scene.source);
}

// A score depends on ordered endpoint positions, normals and materials and
// the field sampled along the edge. Projection also depends on the incident
// faces, so it is always performed against the current topology.
struct ScoreLookup {
    EdgeScore* destination = nullptr;

    __device__ bool restore(const AdaptiveMeshGPU& mesh, CellReuse reuse, int e,
                            int v0, int v1, float3 p0, float3 p1) {
        unsigned a=mesh.d_vertVote[v0], b=mesh.d_vertVote[v1];
        unsigned pair=((a & CellSlotMask) << 16) | (b & CellSlotMask);
        unsigned slot=(pair * 2654435761u) >> 16;
        if ((a & b & WrittenCell) && !atomicCAS(&reuse.scores[slot].pair,0u,pair))
            destination=reuse.scores+slot;
        if (!reuse.priorScores || !(a & b & PriorCell)) return false;
        const auto& old=reuse.priorScores[slot];
        if (old.pair!=pair) return false;
        float gap=fmaxf(maxAxis(reuse.lo-p0),maxAxis(p0-reuse.hi));
        if (!(gap > old.reach+reuse.padding+0.10f)) return false;
        if (reuse.counters) atomicAdd(reuse.counters+ScoresReused,1u);
        mesh.d_eError[e]=old.error;
        mesh.d_eSplitPos[e]=mix3(p0,p1,old.t);
        mesh.d_eFlags[e]=old.flags;
        save(old.reach,old.error,old.t,old.flags);
        return true;
    }

    __device__ void save(float reach, float error, float t, unsigned flags) {
        if (!destination) return;
        destination->reach=reach;
        destination->error=error;
        destination->t=t;
        destination->flags=flags;
    }
};

template<bool Track>
__device__ inline auto scoreScene(const SDFSceneGPU& input, float3 origin) {
    if constexpr (Track) return TrackedScene{input,origin};
    else return input;
}

// Stage 1's half-edge sort is complete. Use the idle values for compact
// work lists. Preserve scan order and the global split budget.
__global__ void gatherSplits(AdaptiveMeshGPU mesh,unsigned allowed,const DeviceRounds* state) {
    if (state) {
        if (!state->active()) return;
        mesh.numEdges=state->edges;
        allowed=state->allowed;
    }
    unsigned e=blockIdx.x*blockDim.x+threadIdx.x;
    if (e<mesh.numEdges && mesh.d_edgeConfirm[e] && mesh.d_edgeScan[e]<allowed)
        mesh.d_halfEdgeValsOut[mesh.d_edgeScan[e]]=e;
}

// Between passes only flipped triangles change. An unchanged zero gain
// stays zero unless a previously blocked diagonal becomes available.
// Recheck all positive gains and all duplicate blockers against the new hash.
__global__ void gatherFlips(AdaptiveMeshGPU mesh, const unsigned* previous, unsigned* counters,
                             const DeviceRounds* state) {
    if (previous && !*previous) return;
    if (state) {
        if (!state->active()) return;
        mesh.numEdges=state->edges;
    }
    unsigned e=blockIdx.x*blockDim.x+threadIdx.x;
    if (e>=mesh.numEdges) return;
    if (mesh.d_edgeConfirm[e] || mesh.d_flipGain[e]!=0.f) {
        unsigned i=atomicAdd(mesh.d_halfEdgeValsOut,1u);
        mesh.d_halfEdgeValsOut[1+i]=e;
    } else if (counters) atomicAdd(counters+FlipsReused,1u);
    if (!e && counters) atomicAdd(counters+FlipCandidates,unsigned(mesh.numEdges));
}

// Audit against the full evaluation on the same mesh before any mutation.
// Export order and floating-point atomic accumulation can differ between
// independent builds, making a final triangle hash an unsuitable oracle.
// An already submitted round after a grid overflow must leave the
// previous oracle's projected crease flags intact until the retry.
__global__ void snapshotFlags(AdaptiveMeshGPU mesh,uint8_t* flags,const DeviceRounds* state) {
    if (state && !state->active()) return;
    unsigned e=blockIdx.x*blockDim.x+threadIdx.x;
    if (e<unsigned(state ? state->edges : mesh.numEdges)) flags[e]=mesh.d_eFlags[e];
}

__global__ void checkScores(AdaptiveMeshGPU mesh, const float* expected, unsigned* counters,const DeviceRounds* state) {
    if (state) {
        if (!state->active()) return;
        mesh.numEdges=state->edges;
    }
    unsigned e=blockIdx.x*blockDim.x+threadIdx.x;
    if (e<mesh.numEdges && __float_as_uint(mesh.d_eError[e])!=__float_as_uint(expected[e]))
        atomicAdd(counters+ScoreErrors,1u);
}
__global__ void checkProjections(AdaptiveMeshGPU mesh, unsigned allowed,
                                 const float3* positions, const uint8_t* flags, unsigned* counters,const DeviceRounds* state) {
    if (state) {
        if (!state->active()) return;
        allowed=state->allowed;
    }
    unsigned i=blockIdx.x*blockDim.x+threadIdx.x;
    if (i>=allowed) return;
    unsigned e=mesh.d_halfEdgeValsOut[i];
    if (!sameBits(mesh.d_eSplitPos[e],positions[e]) || mesh.d_eFlags[e]!=flags[e])
        atomicAdd(counters+ProjectionErrors,1u);
}
__global__ void checkGains(AdaptiveMeshGPU mesh, const unsigned* previous,
                           const float* expected, unsigned* counters,const DeviceRounds* state) {
    if (state) {
        if (!state->active()) return;
        mesh.numEdges=state->edges;
    }
    if (previous && !*previous) return;
    unsigned e=blockIdx.x*blockDim.x+threadIdx.x;
    if (e<mesh.numEdges && __float_as_uint(mesh.d_flipGain[e])!=__float_as_uint(expected[e]))
        atomicAdd(counters+FlipErrors,1u);
}

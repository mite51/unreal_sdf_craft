#pragma once
#include "AdaptiveMesh.cuh"

// Per worker. The stage-one half-edge sort storage is idle until collapse.
// A kernel boundary separates every writer from readers on the same stream.
struct DeviceRounds {
    int edges, tris, verts;
    int allowed, splits, flips, rounds;
    enum Status { Done, Running, Grow } status;
    __host__ __device__ bool active() const { return status==Running; }

    __host__ __device__ int capacity(const AdaptiveMeshGPU& mesh,int budget) const {
        int room=(budget-tris)/2;
        if (room>(mesh.maxTris-tris)/2) room=(mesh.maxTris-tris)/2;
        if (room>mesh.maxVerts-verts) room=mesh.maxVerts-verts;
        if (room>(mesh.maxEdges-edges)/3) room=(mesh.maxEdges-edges)/3;
        return room>0 ? room : 0;
    }
    __host__ __device__ void choose(const AdaptiveMeshGPU& mesh,int budget,int requested) {
        int room=capacity(mesh,budget);
        allowed=requested<room ? requested : room;
    }
    __host__ __device__ void advance() {
        edges+=3*allowed;
        tris+=2*allowed;
        verts+=allowed;
        splits+=allowed;
    }
    __host__ __device__ void finish(int count,int budget) {
        flips+=count;
        ++rounds;
        status=(allowed || count) && tris<budget ? Running : Done;
    }
};

__global__ void startRounds(DeviceRounds* state,DeviceRounds initial) {
    *state=initial;
}

__global__ void advanceMesh(DeviceRounds* state) {
    if (state->active()) state->advance();
}

__global__ void finishRound(DeviceRounds* state,const unsigned* flips,int passes,int budget) {
    if (!state->active()) return;
    unsigned total=0;
    for (int i=0;i<passes;++i) total+=flips[i];
    state->finish(int(total),budget);
}

__global__ void finishSplitCount(AdaptiveMeshGPU mesh,int budget,unsigned* total,DeviceRounds* state,int edgeLimit)
{
    if (state && !state->active()) return;
    const int last=(state ? state->edges : mesh.numEdges)-1;
    unsigned requested=mesh.d_edgeConfirm[last]+mesh.d_edgeScan[last];
    if (state) {
        state->choose(mesh,budget,int(requested));
        // Stop BEFORE modifying topology. The votes and scan remain valid
        // for a single resubmission with the full allocation bounds.
        if (state->edges+3*state->allowed>edgeLimit) state->status=DeviceRounds::Grow;
    }
    else *total=requested;
}

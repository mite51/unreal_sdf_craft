#pragma once
#include "vertex.h"
#include <vector>

struct ExportVertexGPU;
struct CUevent_st;
struct ClippedPart {
    // Borrowed from the session geometry stream until the next successful emit.
    CUevent_st* lastRead=nullptr;
    Vertex* vertices=nullptr;
    unsigned* indices=nullptr;
    unsigned nv=0, ni=0;
    unsigned char* storage=nullptr;
    size_t capacity=0;
    const void* host=nullptr;
};

struct ClipScratch {
    std::vector<unsigned char> readback;
    unsigned char* uploadHost=nullptr;
    unsigned char* uploadDevice=nullptr;
    unsigned long long* offsets=nullptr;
    unsigned char* scratch=nullptr;
    size_t offsetCapacity=0, scratchCapacity=0;
    ClipScratch()=default;
    ClipScratch(const ClipScratch&)=delete;
    ~ClipScratch();
};

ClipScratch* batchScratch();

struct ClipBatch {
    ClippedPart parts[16]{};
    ClipScratch workers[2];
    ClipBatch()=default;
    ClipBatch(const ClipBatch&)=delete;
    ~ClipBatch();
};

// Each worker reuses its own scan and readback buffers. Device output stays
// indexed by partition for the subsequent D3D12 transfer.
struct ClipScope {
    ClipScratch& scratch;
    ClippedPart& part;
    ClipScope(ClipBatch&,int worker,int partIndex,bool enable);
    ~ClipScope();
private:
    ClipScope* previous;
};

// Pass the agreed perimeter by value. A remesh cache hit can reuse an old
// export without uploading the scene to the worker's current CUDA buffers.
struct GroundRim {
    float height[4][17]; // -X, +X, -Z, +Z in increasing lattice order
    float smoothSeal;
    // Quarter-metre intervals touched by an edit. Its blended transition
    // can include triangles still classified as natural ground.
    unsigned long long edited[4];
    void mark(float x0,float z0,float x1,float z1) {
        for (int side=0;side<4;++side) {
            float edge=(side&1) ? 16.f : 0.f;
            if ((side<2 ? x0 : z0)>edge || (side<2 ? x1 : z1)<edge) continue;
            float start=side<2 ? z0 : x0, end=side<2 ? z1 : x1;
            for (int i=0;i<64;++i)
                if (i+1>=4*start && i<=4*end) edited[side]|=1ull<<i;
        }
    }
};

bool clipAdaptive(const ExportVertexGPU*,unsigned,const GroundRim&,std::vector<Vertex>&,std::vector<unsigned>&);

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

bool clipAdaptive(const ExportVertexGPU*,unsigned,std::vector<Vertex>&,std::vector<unsigned>&);

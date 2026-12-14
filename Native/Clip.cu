#include <cuda_runtime.h>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <cub/device/device_scan.cuh>
#include "mesh/AdaptiveMesh.cuh"
#include "Clip.h"

namespace {
thread_local ClipScope* current=nullptr;
using Counts=unsigned long long;

template<class T,bool Emit> struct ClipSink {
    T* data;
    unsigned count;
    __device__ unsigned size() const { return count; }
    __device__ void push_back(const T& v) {
        if constexpr(Emit) data[count]=v;
        ++count;
    }
};
__device__ float clipClamp(float v,float lo,float hi) {return fminf(hi,fmaxf(lo,v));}
#include "DeviceClip.inl"

// Low word counts vertices, high word counts indices. A convex triangle
// clipped by four planes has <=7 corners and <=7 skirt quads (57 indices).
template<bool Emit>
__global__ void clip(const ExportVertexGPU* src,unsigned triangles,GroundRim rim,Counts* sums,
                     unsigned char* storage,size_t capacity)
{
    unsigned t=blockIdx.x*blockDim.x+threadIdx.x;
    if(t>=triangles) return;
    Vertex* vertices=nullptr;
    unsigned* indices=nullptr;
    if constexpr(Emit) {
        Counts totals=sums[triangles-1];
        if(!t) *reinterpret_cast<Counts*>(storage)=totals;
        unsigned nv=unsigned(totals),ni=unsigned(totals>>32);
        if(sizeof(Counts)+nv*sizeof(Vertex)+ni*sizeof(unsigned)>capacity) return;
        vertices=reinterpret_cast<Vertex*>(storage+sizeof(Counts));
        indices=reinterpret_cast<unsigned*>(vertices+nv);
    }
    Counts start=Emit && t ? sums[t-1] : 0;
    ClipSink<Vertex,Emit> v{vertices,unsigned(start)};
    ClipSink<unsigned,Emit> i{indices,unsigned(start>>32)};
    clipTriangle(src,t,rim,v,i);
    if constexpr(!Emit) sums[t]=v.count | (Counts(i.count)<<32);
}

template<class T> bool reserve(T*& ptr,size_t& capacity,size_t count)
{
    if(count<=capacity) return true;
    size_t next=(count+4095)&~size_t(4095);
    T* fresh=nullptr;
    if(cudaMalloc(&fresh,next*sizeof(T))!=cudaSuccess) {
        cudaGetLastError();
        return false;
    }
    if(ptr) cudaFree(ptr);
    ptr=fresh;
    capacity=next;
    return true;
}
}
ClipScope::ClipScope(ClipBatch& b,int worker,int n,bool enable)
    :scratch(b.workers[worker]),part(b.parts[n]),previous(current) {
    current=enable ? this : nullptr;
}
ClipScope::~ClipScope() {
    // A retry on another worker must not reuse pinned input still in flight.
    if (current && scratch.uploadHost && std::uncaught_exceptions())
        cudaStreamSynchronize(cudaStreamPerThread);
    current=previous;
}
ClipScratch* batchScratch() {
    if (!current) return nullptr;
    const char* mode=std::getenv("SDF_BATCH_SUBMISSION");
    return mode && !std::strcmp(mode,"0") ? nullptr : &current->scratch;
}
ClipBatch::~ClipBatch()
{
    for(auto& p:parts) {
        if(p.storage) cudaFree(p.storage);
    }
}
ClipScratch::~ClipScratch()
{
    if(uploadDevice) cudaFree(uploadDevice);
    if(uploadHost) cudaFreeHost(uploadHost);
    if(offsets) cudaFree(offsets);
    if(scratch) cudaFree(scratch);
}

bool clipAdaptive(const ExportVertexGPU* src,unsigned count,const GroundRim& rim,std::vector<Vertex>& vertices,
                  std::vector<unsigned>& indices)
{
    if(!current || count<3 || count%3 || count/3>UINT_MAX/57) return false;
    auto& b=current->scratch;
    auto& p=current->part;
    unsigned n=count/3;
    if(!reserve(b.offsets,b.offsetCapacity,n)) return false;
    size_t bytes=0;
    if(cub::DeviceScan::InclusiveSum(nullptr,bytes,b.offsets,b.offsets,n)!=cudaSuccess ||
       !reserve(b.scratch,b.scratchCapacity,bytes)) return false;
    clip<false><<<(n+127)/128,128>>>(src,n,rim,b.offsets,nullptr,0);
    if(cudaGetLastError()!=cudaSuccess ||
       cub::DeviceScan::InclusiveSum(b.scratch,bytes,b.offsets,b.offsets,n)!=cudaSuccess)
        return false;

    // Predict space for the input plus skirts. Emit writes only the count
    // header if the prediction is short. Retry once at the exact scanned size.
    // One contiguous readback avoids separate waits for counts and indices.
    constexpr size_t limit=128ull*1024*1024;
    // The old fixed allowance missed the workshop skirts by 1-4%,
    // forcing a second full emit and readback on the same stream.
    const size_t extra=batchScratch() ? count/20 : 0;
    size_t budget=sizeof(Counts)+(size_t(count)+2048+extra)*(sizeof(Vertex)+sizeof(unsigned));
    if(budget>limit || std::getenv("SDF_TEST_CLIP_RETRY")) budget=sizeof(Counts);
    // Overlap count and scan with transfer, then order the first write.
    // Retire on the host only if reserve might free the old allocation.
    if(p.lastRead) {
        auto result=budget>p.capacity ? cudaEventSynchronize(p.lastRead)
                                      : cudaStreamWaitEvent(cudaStreamPerThread,p.lastRead,0);
        if(result!=cudaSuccess) return false;
    }
    unsigned nv=0,ni=0;
    const unsigned char* data=nullptr;
    for(;;) {
        if(!reserve(p.storage,p.capacity,budget)) return false;
        b.readback.resize(budget);
        clip<true><<<(n+127)/128,128>>>(src,n,rim,b.offsets,p.storage,budget);
        if(cudaGetLastError()!=cudaSuccess) return false;
        if(cudaMemcpy(b.readback.data(),p.storage,budget,cudaMemcpyDeviceToHost)!=cudaSuccess)
            return false;
        data=b.readback.data();
        p.lastRead=nullptr; // The blocking copy completes the stream wait, even on retry.
        Counts totals;
        memcpy(&totals,data,sizeof(totals));
        nv=unsigned(totals);
        ni=unsigned(totals>>32);
        size_t needed=sizeof(Counts)+nv*sizeof(Vertex)+ni*sizeof(unsigned);
        if(!nv || !ni || needed>limit) return false;
        if(needed<=budget) break;
        budget=needed;
    }
    p.vertices=reinterpret_cast<Vertex*>(p.storage+sizeof(Counts));
    p.indices=reinterpret_cast<unsigned*>(p.vertices+nv);
    const bool compare=std::getenv("SDF_COMPARE_CLIP")!=nullptr;
    if(compare) vertices.reserve(count+2048);
    vertices.resize(nv);
    indices.resize(ni);
    const auto* payload=data+sizeof(Counts);
    memcpy(vertices.data(),payload,nv*sizeof(Vertex));
    memcpy(indices.data(),payload+nv*sizeof(Vertex),ni*sizeof(unsigned));
    p.nv=nv;
    p.ni=ni;
    p.host=vertices.data();
    // In validation runs let the runtime CPU clipper consume the exact
    // same export. Transfer verification compares it against device output.
    // A different size or reallocation routes to the forbidden host upload.
    if(compare) {
        vertices.clear();
        indices.clear();
        return false;
    }
    return true;
}

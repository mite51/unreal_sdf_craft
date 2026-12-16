#include "SdfNative.h"
#include "terrain_mesh.h"
#include "Clip.h"
#include "Submission.h"
#include <cuda_runtime.h>
#include <cuda_fp16.h>
#include <cub/block/block_scan.cuh>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#include <array>
#include <stdexcept>
#define BENCH_CHUNK_SIZE 16
#define TERRAIN_RESIDENT_RUNTIME 1
#define HD __host__ __device__
#define SINK_HD __device__
#include "RuntimeColumns.inl"

// D3D12 and Win32 stay in the C++ translation unit.
struct SharedSlot;
SharedSlot* makeSlot(void* device,size_t bytes);
bool slotAvailable(SharedSlot*);
void releaseSlot(SharedSlot*);
void* beginSlot(SharedSlot*,cudaStream_t,SdfTransfer&);
int finishSlot(SharedSlot*,cudaStream_t,SdfTransfer&);
extern "C" int SdfCudaDevice(void*);

namespace {
template<class T> struct Sink
{
    T* data;
    unsigned count;
    __device__ unsigned size() const {return count;}
    __device__ void push_back(const T& v) {if(data) data[count]=v; ++count;}
};
struct Part { unsigned base,vertices,indices,offset; };

// One block per source chunk. Both passes execute the production column math.
// Check the entire partition size before allowing any writes.
__global__ void columns(Bench::World world,const Part* parts,unsigned mask,Vertex* v,unsigned* ix,unsigned* mismatch)
{
    int n=blockIdx.x,t=threadIdx.x;
    if(!(mask & (1u<<n))) return;
    const auto p=parts[n];
    const auto& c=*world.find(world.minX+1+n%4,world.minZ+1+n/4);
    Sink<Vertex> vs{nullptr,0};
    Sink<unsigned> is{nullptr,0};
    Bench::meshColumn(world,c,t%16,t/16,vs,is);
    using Scan=cub::BlockScan<unsigned,256>;
    __shared__ typename Scan::TempStorage temp;
    unsigned v0,i0,nv,ni;
    Scan(temp).ExclusiveSum(vs.count,v0,nv);
    __syncthreads();
    Scan(temp).ExclusiveSum(is.count,i0,ni);
    if(nv!=p.vertices || ni!=p.indices) {if(!t) atomicOr(mismatch,1u<<n);return;}
    vs={v+p.base,v0};
    is={ix+p.offset,i0};
    Bench::meshColumn(world,c,t%16,t/16,vs,is);
    for(unsigned k=v0;k<vs.count;++k) {
        vs.data[k].pos[0]+=float((n%4)*16);
        vs.data[k].pos[2]+=float((n/4)*16);
    }
}

__device__ float3 position(const Vertex& v) {return make_float3(v.pos[0]*100,v.pos[2]*100,v.pos[1]*100);}
__device__ float3 normal(const Vertex& v) {
    float x=v.normal[0],y=v.normal[2],z=v.normal[1];
    float m=x*x+y*y+z*z, s=m>0?rsqrtf(m):0;
    return make_float3(x*s,y*s,z*s);
}
__device__ unsigned snorm(float f) {return unsigned(__float2int_rn(f*127.f))&255;}
__device__ unsigned basis(float3 n) {return snorm(n.x)|(snorm(n.y)<<8)|(snorm(n.z)<<16)|0x7f000000u;}
__device__ unsigned uv(float a,float b) {
    return unsigned(__half_as_ushort(__float2half_rn(a)))|(unsigned(__half_as_ushort(__float2half_rn(b)))<<16);
}
__device__ float3 diff(float3 a,float3 b){return make_float3(a.x-b.x,a.y-b.y,a.z-b.z);}
__global__ void pack(const Vertex* v,const unsigned* ix,Part p,unsigned* dst)
{
    unsigned i=blockIdx.x*blockDim.x+threadIdx.x, n=p.vertices;
    v+=p.base; ix+=p.offset;
    if(i<n) {
        const Vertex a=v[i];
        float3 z=normal(a);
        float3 x=fabsf(z.z)>fmaxf(fabsf(z.x),fabsf(z.y))?make_float3(1,0,0):make_float3(0,0,1);
        float d=x.x*z.x+x.z*z.z;
        x=make_float3(x.x-d*z.x,-d*z.y,x.z-d*z.z);
        float scale=rsqrtf(x.x*x.x+x.y*x.y+x.z*x.z);
        x=make_float3(x.x*scale,x.y*scale,x.z*scale);
        reinterpret_cast<float3*>(dst)[i]=position(a);
        dst[3*n+2*i]=basis(x); dst[3*n+2*i+1]=basis(z);
        unsigned* tex=dst+5*n+4*i;
        tex[0]=uv(a.uv[0],a.uv[1]); tex[1]=uv(a.layers[0],a.layers[1]);
        tex[2]=uv(a.layers[2],a.layers[3]); tex[3]=uv(a.blend[0]/255.f,a.blend[1]/255.f);
        dst[9*n+i]=a.layers[1]==8 ? (0xff000000u|(a.blend[0]<<16)|(a.blend[1]<<8)|a.blend[2])
                                    : (0xff000000u|(a.blend[2]<<16)|(a.blend[3]<<8));
    }
    if(i<p.indices/3) {
        unsigned a=ix[3*i],b=ix[3*i+1],c=ix[3*i+2];
        float3 o=position(v[a]),u=diff(position(v[b]),o),w=diff(position(v[c]),o);
        float3 l=normal(v[a]),m=normal(v[b]),r=normal(v[c]);
        bool flip=(u.y*w.z-u.z*w.y)*(l.x+m.x+r.x)+(u.z*w.x-u.x*w.z)*(l.y+m.y+r.y)
                 +(u.x*w.y-u.y*w.x)*(l.z+m.z+r.z)>0;
        unsigned* tri=dst+10*n+3*i;
        tri[0]=a;tri[1]=flip?c:b;tri[2]=flip?b:c;
    }
}
void check(cudaError_t result){if(result!=cudaSuccess) throw int(result);}
struct Slot {SharedSlot* ptr=nullptr; size_t size=0;};
}

// Sixteen source chunks per side cover the playable 3x3 tile window plus halo.
// Full content comparison also catches in-place mining, undo and save reload.
constexpr int Ring=16, Slots=Ring*Ring;
struct GeometryPool {
    bool valid[Slots]{};
    cudaStream_t stream=nullptr;
    cudaEvent_t clipRead=nullptr;
    void* device=nullptr;
    // Three full-size slots, two edit spills and one additional pair for
    // regular tiles. Skipping distant physics can outrun graphics retirement.
    static constexpr unsigned TransferSlots=7;
    Slot slots[TransferSlots];
    unsigned cursor=0;
    std::vector<Bench::Chunk> snapshots;
    Bench::Chunk* chunks=nullptr;
    Part* layout=nullptr;
    unsigned* mismatch=nullptr;
    unsigned* scratch=nullptr;
    size_t capacity=0;
    ~GeometryPool(){
        if(stream) cudaStreamSynchronize(stream);
        for(auto& s:slots) if(s.ptr) releaseSlot(s.ptr);
        if(clipRead) cudaEventDestroy(clipRead);
        if(stream) cudaStreamDestroy(stream);
        if(chunks) cudaFree(chunks);
        if(layout) cudaFree(layout);
        if(mismatch) cudaFree(mismatch);
        if(scratch) cudaFree(scratch);
    }
};
void destroyGeometry(GeometryPool* pool){ delete pool; }

namespace {
// The column snapshot has alignment padding between blocks and cornerH.
// Its bytes can differ across stack frames even for identical terrain.
bool sameColumns(const Bench::Chunk& a, const Bench::Chunk& b)
{
    return a.cx==b.cx && a.cz==b.cz && a.enabledMask==b.enabledMask &&
        !memcmp(a.blocks,b.blocks,sizeof(a.blocks)) &&
        !memcmp(a.cornerH,b.cornerH,sizeof(a.cornerH)) &&
        !memcmp(a.shapedY,b.shapedY,sizeof(a.shapedY)) &&
        !memcmp(a.finish,b.finish,sizeof(a.finish)) &&
        !memcmp(a.mountain,b.mountain,sizeof(a.mountain));
}
__global__ void copyClipped(const Vertex* src,Vertex* dst,unsigned count,int n)
{
    unsigned i=blockIdx.x*blockDim.x+threadIdx.x;
    if(i>=count) return;
    Vertex v=src[i];
    v.pos[0]+=float((n%4)*16);
    v.pos[2]+=float((n/4)*16);
    dst[i]=v;
}
}
int transferGeometry(GeometryPool*& pool,void* device,int index,World& world,int x,int z,
                     ClipBatch& clips,const SdfTileView* parts,bool verify,uint32_t heldSlots,SdfTransfer* out)
{
    try {
        check(cudaSetDevice(index));
        if(!pool) {
            if(SdfCudaDevice(device)!=index) return -2;
            pool=new GeometryPool;
            pool->snapshots.resize(Slots);
            check(cudaStreamCreateWithFlags(&pool->stream,cudaStreamNonBlocking));
            check(cudaMalloc(&pool->chunks,Slots*sizeof(Bench::Chunk)));
            check(cudaMalloc(&pool->layout,16*sizeof(Part)));
            check(cudaMalloc(&pool->mismatch,4));
            if(queuedSubmission()) check(cudaEventCreateWithFlags(&pool->clipRead,cudaEventDisableTiming));
            pool->device=device;
        }
        auto& g=*pool;
        if(g.device!=device) return -3;
        auto stream=g.stream;
        Part layout[16]{};
        unsigned nv=0,ni=0;
        for(int n=0;n<16;++n) {
            auto& p=parts[n];
            if(!p.IndexCount || !p.VertexCount) continue;
            if(p.IndexCount%3 || p.IndexCount<0 || p.VertexCount<0) return -4;
            uint64_t end=uint64_t(out->Bytes)+uint64_t(p.VertexCount)*40+uint64_t(p.IndexCount)*4;
            if(end>128ull*1024*1024) return -5;
            layout[n]={nv,unsigned(p.VertexCount),unsigned(p.IndexCount),ni};
            out->Mask|=1<<n;
            if(!p.AdaptiveCount && !p.TreeVertices) out->Columns|=1<<n;
            out->Offset[n]=out->Bytes;
            out->Bytes=unsigned(end);
            nv+=p.VertexCount; ni+=p.IndexCount;
        }
        if(!out->Mask) return 0;
        const unsigned limit=out->Bytes<=2*1024*1024 ? GeometryPool::TransferSlots :
                             out->Bytes<=8*1024*1024 ? 5 : 3;
        unsigned slot=limit;
        for(unsigned i=0;i<limit;++i) {
            const unsigned candidate=i<3 ? (g.cursor+i)%3 : i;
            // A CUDA-ready but unsubmitted lease still belongs to the
            // pending edit until the game thread queues or drops the batch.
            if (heldSlots & (1u<<candidate)) continue;
            if(!g.slots[candidate].ptr || slotAvailable(g.slots[candidate].ptr)) {
                slot=candidate;
                break;
            }
        }
        if(slot==limit) return -6;
        auto& s=g.slots[slot];
        if(slot<3) g.cursor=(slot+1)%3;
        if(s.size<out->Bytes) {
            if(s.ptr) releaseSlot(s.ptr);
            s={};
            size_t cap=1024*1024;
            while(cap<out->Bytes) cap*=2;
            s.ptr=makeSlot(device,cap);
            if(!s.ptr) return -7;
            s.size=cap;
        }
        out->Slot=slot;
        if(g.capacity<out->Bytes) {
            if(g.scratch) {check(cudaFree(g.scratch));g.scratch=nullptr;g.capacity=0;}
            check(cudaMalloc(&g.scratch,s.size)); g.capacity=s.size;
        }
        auto* v=reinterpret_cast<Vertex*>(g.scratch);
        auto* ix=reinterpret_cast<unsigned*>(v+nv);
        if(out->Columns) {
            bool needed[36]{},changed[Slots]{};
            for(int n=0;n<16;++n) if(out->Columns&(1<<n))
                for(int dz=0;dz<3;++dz) for(int dx=0;dx<3;++dx)
                    needed[(n/4+dz)*6+n%4+dx]=true;
            for(int j=0;j<36;++j) if(needed[j]) {
                Bench::Chunk a{};
                a.cx=x*4+j%6-1; a.cz=z*4+j/6-1;
                const auto* c=world.find(a.cx,a.cz);
                if(!c || c->blocks.size()!=sizeof(a.blocks)) return -8;
                memcpy(a.blocks,c->blocks.data(),sizeof(a.blocks));
                memcpy(a.cornerH,c->cornerH,sizeof(a.cornerH));
                memcpy(a.shapedY,c->shapedY,sizeof(a.shapedY));
                memcpy(a.finish,c->finish,sizeof(a.finish));
                memcpy(a.mountain,c->mountain,sizeof(a.mountain));
                const unsigned id=(unsigned(a.cz)%Ring)*Ring+(unsigned(a.cx)%Ring);
                if(!g.valid[id] || !sameColumns(g.snapshots[id],a)) {
                    memcpy(&g.snapshots[id],&a,sizeof(a));
                    changed[id]=true;
                    g.valid[id]=false;
                }
            }
            out->SourceBytes=sizeof(layout);
            for(int j=0;j<Slots;) {
                if(!changed[j]) {++j;continue;}
                int first=j;
                while(j<Slots && changed[j]) ++j;
                size_t bytes=(j-first)*sizeof(Bench::Chunk);
                check(cudaMemcpyAsync(g.chunks+first,g.snapshots.data()+first,bytes,cudaMemcpyHostToDevice,stream));
                out->SourceBytes+=unsigned(bytes);
            }
            check(cudaMemcpyAsync(g.layout,layout,sizeof(layout),cudaMemcpyHostToDevice,stream));
            check(cudaMemsetAsync(g.mismatch,0,4,stream));
            Bench::World view{g.chunks,x*4-1,z*4-1,Ring};
            view.settings={world.settings.smoothing,world.settings.allowRaise};
            columns<<<16,256,0,stream>>>(view,g.layout,out->Columns,v,ix,g.mismatch);
            check(cudaGetLastError());
            unsigned mismatch=0;
            check(cudaMemcpyAsync(&mismatch,g.mismatch,4,cudaMemcpyDeviceToHost,stream));
            check(cudaStreamSynchronize(stream));
            if(mismatch) return -9;
            for(int j=0;j<Slots;++j) if(changed[j]) g.valid[j]=true;
        }
        // Drain on failure if ownership has not yet passed to a recorded event.
        struct Reads {
            cudaStream_t stream;
            unsigned mask=0;
            ~Reads() {if(mask) cudaStreamSynchronize(stream);}
        } reads{stream};
        for(int n=0;n<16;++n) if(layout[n].vertices && !(out->Columns&(1<<n))) {
            auto p=layout[n];
            const auto& c=clips.parts[n];
            if(parts[n].AdaptiveCount && c.host==parts[n].Vertices && c.nv==p.vertices && c.ni==p.indices) {
                reads.mask|=1u<<n;
                copyClipped<<<(p.vertices+255)/256,256,0,stream>>>(c.vertices,v+p.base,p.vertices,n);
                check(cudaGetLastError());
                check(cudaMemcpyAsync(ix+p.offset,c.indices,p.indices*4,cudaMemcpyDeviceToDevice,stream));
                continue;
            }
            // CPU clip fallback or appended procedural geometry.
            check(cudaMemcpyAsync(v+p.base,parts[n].Vertices,p.vertices*sizeof(Vertex),cudaMemcpyHostToDevice,stream));
            check(cudaMemcpyAsync(ix+p.offset,parts[n].Indices,p.indices*4,cudaMemcpyHostToDevice,stream));
            out->HostMeshBytes+=p.vertices*sizeof(Vertex)+p.indices*4;
        }
        if(reads.mask) {
            if(g.clipRead && !verify && !out->HostMeshBytes) {
                // One ordered stream per session. A later record covers all
                // previous reads. Workers join before the next transfer.
                check(cudaEventRecord(g.clipRead,stream));
                for(int n=0;n<16;++n) if(reads.mask&(1u<<n))
                    clips.parts[n].lastRead=g.clipRead;
            } else {
                check(cudaStreamSynchronize(stream));
            }
            reads.mask=0;
        }
        if(verify) {
            std::vector<Vertex> vertices(nv);
            std::vector<unsigned> indices(ni);
            check(cudaMemcpyAsync(vertices.data(),v,nv*sizeof(Vertex),cudaMemcpyDeviceToHost,stream));
            check(cudaMemcpyAsync(indices.data(),ix,ni*4,cudaMemcpyDeviceToHost,stream));
            check(cudaStreamSynchronize(stream));
            out->CheckBytes=nv*sizeof(Vertex)+ni*4;
            for(int n=0;n<16;++n) if(layout[n].vertices) {
                auto p=layout[n];
                if(memcmp(indices.data()+p.offset,parts[n].Indices,p.indices*4)) return -10;
                for(unsigned i=0;i<p.vertices;++i) {
                    auto& a=vertices[p.base+i]; auto& b=parts[n].Vertices[i];
                    for(int j=0;j<3;++j) if(fabsf(a.pos[j]-b.Position[j])>2e-4f) return -11;
                    for(int j=0;j<2;++j) if(fabsf(a.uv[j]-b.UV[j])>2e-4f) return -12;
                    for(int j=0;j<4;++j) if(abs(int(a.normal[j])-int(b.Normal[j]))>1) return -13;
                    if(memcmp(a.layers,b.Layers,4)||memcmp(a.blend,b.Blend,4)) return -14;
                }
            }
        }
        auto* target=static_cast<unsigned*>(beginSlot(s.ptr,stream,*out));
        if(!target) return -15;
        for(int n=0;n<16;++n) if(layout[n].vertices) {
            auto p=layout[n];
            pack<<<(std::max(p.vertices,p.indices/3)+255)/256,256,0,stream>>>(v,ix,p,target+out->Offset[n]/4);
            check(cudaGetLastError());
        }
        return finishSlot(s.ptr,stream,*out);
    } catch(int err) {return err;}
      catch(...) {return -16;}
}

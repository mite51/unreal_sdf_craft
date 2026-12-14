#include <cuda_runtime.h>
#include "AdaptiveMesh.cuh"
#include <cstdio>
#include <cstring>
#include <random>
#include <stdexcept>

// Link the actual runtime kernels. The list is reversed and longer than
// the grid, so several candidates must reuse each warp.
struct DeviceRounds;
__global__ void kEvalFlips(AdaptiveMeshGPU,SDFSceneGPU,RefinementParams,int,
                           const unsigned*,bool,bool,const DeviceRounds*);
__global__ void kWarpFlips(AdaptiveMeshGPU,SDFSceneGPU,RefinementParams,int,
                           const unsigned*,const DeviceRounds*);

namespace {
constexpr int N=8193;
struct Fixture {
    float3 positions[4*N];
    uint8_t features[4*N], flags[N], alive[2*N];
    int materials[4*N], a[N], b[N];
    int3 triangles[2*N], edges[2*N];
    unsigned list[N+1], changed[N], expectedChanged[N], previous;
    float scores[N], expected[N], heights[441];
    uint64_t hash;
};
void check(cudaError_t status) {
    if (status!=cudaSuccess) throw std::runtime_error(cudaGetErrorString(status));
}
}

int main() try {
    Fixture* data=nullptr;
    check(cudaMallocManaged(&data,sizeof(Fixture)));
    AdaptiveMeshGPU mesh{};
    mesh.d_vPos=data->positions;
    mesh.d_vFeature=data->features;
    mesh.d_vPrimID=data->materials;
    mesh.d_eFlags=data->flags;
    mesh.d_tAlive=data->alive;
    mesh.d_tVerts=data->triangles;
    mesh.d_tEdges=data->edges;
    mesh.d_eT0=data->a;
    mesh.d_eT1=data->b;
    mesh.d_edgeHashKeys=&data->hash;
    mesh.edgeHashCapacity=1;
    mesh.d_halfEdgeValsOut=data->list;
    mesh.d_edgeConfirm=data->changed;
    mesh.d_flipGain=data->scores;
    AdaptiveMeshGPU reference=mesh;
    reference.d_edgeConfirm=data->expectedChanged;
    reference.d_flipGain=data->expected;
    SDFSceneGPU scene{};
    scene.terrain.enabled=1;
    scene.terrain.d_cornerH=data->heights;
    RefinementParams params{};
    std::mt19937 rng(179);
    std::uniform_real_distribution<float> sample(-1.f,1.f);
    unsigned positives=0,blocked=0;
    for (int run=0;run<8;++run) {
        data->previous=run!=7;
        // Empty table, plus one run with every proposed diagonal blocked.
        data->hash=run==6 ? 0 : ~uint64_t(0);
        data->list[0]=N;
        params.useMaterialSeams=run%2==0;
        for (float& height:data->heights) height=run ? .2f*sample(rng) : 0.f;
        for (int i=0;i<N;++i) {
            const int v=4*i,t=2*i;
            data->a[i]=t;
            data->b[i]=i%23 ? t+1 : -1;
            data->flags[i]=i%31 ? EDGE_ALIVE : EDGE_NON_MANIFOLD;
            data->alive[t]=data->alive[t+1]=1;
            data->triangles[t]=make_int3(v,v+1,v+2);
            data->triangles[t+1]=make_int3(v+1,v,v+3);
            data->edges[t]=data->edges[t+1]=make_int3(i,-1,-1);
            float x=8+7*sample(rng),z=8+7*sample(rng);
            float w=.4f+.39f*sample(rng),d=.3f+.29f*sample(rng);
            auto y=[&] {return run ? .15f*sample(rng) : 0.f;};
            data->positions[v]=make_float3(x-w,y(),z);
            data->positions[v+1]=make_float3(x+w,y(),z);
            data->positions[v+2]=make_float3(x+.2f*sample(rng),y(),z-d);
            data->positions[v+3]=make_float3(x+.2f*sample(rng),y(),z+d);
            for (int j=0;j<4;++j) {
                data->materials[v+j]=rng()%3;
                data->features[v+j]=rng()%3 ? VERT_SMOOTH : VERT_MAT_SEAM;
            }
            data->list[i+1]=N-i-1;
            data->scores[i]=data->expected[i]=-1.f;
            data->changed[i]=data->expectedChanged[i]=2;
        }
        kEvalFlips<<<(N+255)/256,256>>>(reference,scene,params,N,&data->previous,true,false,nullptr);
        check(cudaGetLastError());
        kWarpFlips<<<2048,32>>>(mesh,scene,params,N,&data->previous,nullptr);
        check(cudaGetLastError());
        check(cudaDeviceSynchronize());
        for (int i=0;i<N;++i) {
            if (std::memcmp(data->scores+i,data->expected+i,sizeof(float)) ||
                data->changed[i]!=data->expectedChanged[i]) {
                printf("Run %d edge %d, scalar %.9g warp %.9g\n",run,i,data->expected[i],data->scores[i]);
                throw std::runtime_error("Flip score or invalidation changed");
            }
            positives+=data->scores[i]>0;
            blocked+=data->changed[i]==1;
        }
    }
    check(cudaFree(data));
    printf("%d comparisons, %u positive gains, %u blocked diagonals\n",8*N,positives,blocked);
    return positives && blocked ? 0 : 1;
} catch (const std::exception& e) { puts(e.what()); return 1; }

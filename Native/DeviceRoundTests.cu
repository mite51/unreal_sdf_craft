#include <cuda_runtime.h>
#include "DeviceRounds.cuh"
#include <cstdio>
#include <stdexcept>

namespace {
void check(cudaError_t result) {
    if (result!=cudaSuccess) throw std::runtime_error(cudaGetErrorString(result));
}
void require(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
}

int main() try {
    // Use synthetic scan tails with real stream ordering and an adjacent
    // flip-counter range just like the post-sort scratch in the launcher.
    unsigned* data=nullptr;
    check(cudaMalloc(&data,128*sizeof(unsigned)));
    auto* state=reinterpret_cast<DeviceRounds*>(data+4);
    AdaptiveMeshGPU mesh{};
    mesh.d_edgeScan=data+16;
    mesh.d_edgeConfirm=data+64;
    mesh.maxEdges=48;
    mesh.maxVerts=20;
    mesh.maxTris=32;
    DeviceRounds initial{12,8,6,0,0,0,0,DeviceRounds::Running};
    auto reset=[&]() { startRounds<<<1,1>>>(state,initial); };
    int edgeLimit=48;
    auto round=[&](int last,int requested,int first,int second,int budget) {
        unsigned input[128]{};
        input[1]=first;
        input[2]=second;
        input[16+last]=requested ? requested-1 : 0;
        input[64+last]=requested ? 1 : 0;
        // Leave the state intact. Excess scan entries must never count.
        input[16+47]=999;
        check(cudaMemcpy(data,input,4*sizeof(unsigned),cudaMemcpyHostToDevice));
        check(cudaMemcpy(data+16,input+16,112*sizeof(unsigned),cudaMemcpyHostToDevice));
        finishSplitCount<<<1,1>>>(mesh,budget,data,state,edgeLimit);
        advanceMesh<<<1,1>>>(state);
        finishRound<<<1,1>>>(state,data+1,2,budget);
        DeviceRounds out;
        check(cudaMemcpy(&out,state,sizeof(out),cudaMemcpyDeviceToHost));
        return out;
    };
    reset();
    edgeLimit=18;
    auto paused=round(11,3,1,2,32);
    require(paused.status==DeviceRounds::Grow && !paused.splits && !paused.rounds && paused.edges==12,
            "Changed topology before expanding the grid");
    paused.status=DeviceRounds::Running;
    startRounds<<<1,1>>>(state,paused);
    edgeLimit=48;
    auto a=round(11,3,1,2,32);
    require(a.active() && a.splits==3 && a.edges==21 && a.tris==14 && a.verts==9,"Wrong growth");
    auto b=round(20,0,2,0,32);
    require(b.active() && b.flips==5 && b.rounds==2,"Flip-only round converged");
    auto c=round(20,0,0,0,32);
    require(!c.active() && c.rounds==3,"Did not converge");
    auto d=round(20,4,8,2,32);
    require(d.rounds==3 && d.splits==3 && d.flips==5 && d.edges==21,"Late work after convergence");
    reset();
    auto e=round(11,8,2,1,12);
    require(!e.active() && e.tris==12 && e.splits==2 && e.flips==3,"Triangle budget");
    reset();
    require(round(11,8,0,0,9).splits==0,"Odd triangle budget");
    reset();
    mesh.maxTris=15;
    require(round(11,8,0,0,32).splits==3,"Triangle capacity");
    reset();
    mesh.maxVerts=8;
    require(round(11,8,0,0,32).splits==2,"Vertex capacity");
    reset();
    mesh.maxEdges=17;
    require(round(11,8,0,0,32).splits==1,"Edge capacity");
    check(cudaFree(data));
    return 0;
} catch (const std::exception& e) { puts(e.what()); return 1; }

#pragma once

#include <cuda_runtime.h>
#include <stdexcept>

// Local to one invocation of refinement. Mesh pointers, grids and scene
// arguments stay fixed while DeviceRounds advances the live counts.
class RoundGraph {
    cudaGraphExec_t exec=nullptr;
    static void check(cudaError_t result) {
        if(result!=cudaSuccess) throw std::runtime_error(cudaGetErrorString(result));
    }
public:
    RoundGraph()=default;
    RoundGraph(const RoundGraph&)=delete;
    ~RoundGraph() { if(exec) cudaGraphExecDestroy(exec); }

    template<class Emit>
    void submit(Emit emit) {
        if(!exec) {
            // Capture only the worker stream. Never include a readback,
            // interop fence or CPU pacing break in a graph.
            auto result=cudaStreamBeginCapture(cudaStreamPerThread,cudaStreamCaptureModeThreadLocal);
            if(result==cudaErrorStreamCaptureUnsupported) {
                cudaGetLastError();
                emit();
                return;
            }
            check(result);
            cudaGraph_t graph=nullptr;
            try {
                emit();
            } catch(...) {
                cudaStreamEndCapture(cudaStreamPerThread,&graph);
                if(graph) cudaGraphDestroy(graph);
                throw;
            }
            check(cudaStreamEndCapture(cudaStreamPerThread,&graph));
            result=cudaGraphInstantiate(&exec,graph,0);
            cudaGraphDestroy(graph);
            check(result);
        }
        check(cudaGraphLaunch(exec,cudaStreamPerThread));
    }
};

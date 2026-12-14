#pragma once

#include <cuda_runtime.h>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

// The source worker owns one nonblocking stream. Sleep on its final D2H
// copy without spinning, changing the process timer or draining other streams.
class SourceCompletion {
    cudaEvent_t ready = nullptr;
    static void require(cudaError_t status) {
        if (status != cudaSuccess)
            throw std::runtime_error(std::string("CUDA source completion: ") + cudaGetErrorString(status));
    }
public:
    SourceCompletion() {
        const char* mode = std::getenv("SDF_SOURCE_WAIT");
        if (!mode || std::strcmp(mode, "0") != 0)
            require(cudaEventCreateWithFlags(&ready, cudaEventBlockingSync | cudaEventDisableTiming));
    }
    SourceCompletion(const SourceCompletion&) = delete;
    SourceCompletion& operator=(const SourceCompletion&) = delete;
    ~SourceCompletion() { if (ready) cudaEventDestroy(ready); }

    void wait(cudaStream_t stream) const {
        if (!ready) return; // Original polling loop for A/B runs.
        require(cudaEventRecord(ready, stream));
        require(cudaEventSynchronize(ready));
    }
};

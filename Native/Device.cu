#include <cuda_runtime.h>
#include <d3d12.h>

// Compare the Win32 LUID with the adapter actually selected by D3D12.
extern "C" __declspec(dllexport) int SdfCudaDevice(void* device)
{
    int count = 0;
    if (!device || cudaGetDeviceCount(&count) != cudaSuccess) return -1;
    const LUID adapter = static_cast<ID3D12Device*>(device)->GetAdapterLuid();
    for (int i = 0; i < count; ++i) {
        cudaDeviceProp prop{};

        if (cudaGetDeviceProperties(&prop, i) == cudaSuccess &&
            memcmp(prop.luid, &adapter, sizeof prop.luid) == 0) return i;
    }
    return -1;
}

// Context creation is a one-time cost. Run it while the engine loads the map.
extern "C" __declspec(dllexport) int SdfPrepare(void* device)
{
    int index = SdfCudaDevice(device);
    if (index >= 0 && cudaSetDevice(index) == cudaSuccess) return index;
    // Sharing requires a matching LUID. Adaptive meshing only needs a
    // compute device and can publish through the existing host mesh path.
    int count = 0;
    if (device && cudaGetDeviceCount(&count) == cudaSuccess)
        for (int i=0; i<count; ++i)
            if (cudaSetDevice(i) == cudaSuccess) return i;
    return -1;
}

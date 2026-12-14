#include <cuda_runtime.h>
#include <d3d12.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
extern "C" int SdfCudaDevice(void* device);

namespace
{
struct Imports
{
    HANDLE memoryHandle = nullptr, fenceHandle = nullptr;
    cudaExternalMemory_t memory = nullptr;
    cudaExternalSemaphore_t semaphore = nullptr;
    cudaStream_t stream = nullptr;
    void* mapped = nullptr;
    ~Imports()
    {
        if (stream) { cudaStreamSynchronize(stream); cudaStreamDestroy(stream); }
        if (mapped) cudaFree(mapped);
        if (semaphore) cudaDestroyExternalSemaphore(semaphore);
        if (memory) cudaDestroyExternalMemory(memory);
        if (memoryHandle) CloseHandle(memoryHandle);
        if (fenceHandle) CloseHandle(fenceHandle);
    }
};
}

// Standalone validation only. No commands are inserted into Unreal's queues.
// Return zero on success, a negative D3D stage or a positive CUDA error otherwise.
extern "C" __declspec(dllexport) int SdfProbe(void* native)
{
    auto* device = static_cast<ID3D12Device*>(native);
    int index = SdfCudaDevice(device);
    if (index < 0) return -1;
#define CHECK_CUDA(call) do { auto err = (call); if (err != cudaSuccess) return int(err); } while (0)
    CHECK_CUDA(cudaSetDevice(index));
    ComPtr<ID3D12Resource> shared, readback;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    Imports imports;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = 65536;
    desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    if (FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_SHARED,&desc,
        D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&shared)))) return -2;
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    if (FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)))) return -3;
    if (FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&fence)))) return -4;
    if (FAILED(device->CreateSharedHandle(shared.Get(),nullptr,GENERIC_ALL,nullptr,&imports.memoryHandle)) ||
        FAILED(device->CreateSharedHandle(fence.Get(),nullptr,GENERIC_ALL,nullptr,&imports.fenceHandle))) return -5;

    cudaExternalMemoryHandleDesc mem{};
    mem.type = cudaExternalMemoryHandleTypeD3D12Resource;
    mem.handle.win32.handle = imports.memoryHandle;
    mem.size = device->GetResourceAllocationInfo(0,1,&desc).SizeInBytes;
    mem.flags = cudaExternalMemoryDedicated;
    CHECK_CUDA(cudaImportExternalMemory(&imports.memory,&mem));
    cudaExternalMemoryBufferDesc buffer{};
    buffer.size = desc.Width;
    CHECK_CUDA(cudaExternalMemoryGetMappedBuffer(&imports.mapped,imports.memory,&buffer));
    cudaExternalSemaphoreHandleDesc sem{};
    sem.type = cudaExternalSemaphoreHandleTypeD3D12Fence;
    sem.handle.win32.handle = imports.fenceHandle;
    CHECK_CUDA(cudaImportExternalSemaphore(&imports.semaphore,&sem));
    CHECK_CUDA(cudaStreamCreateWithFlags(&imports.stream,cudaStreamNonBlocking));

    D3D12_COMMAND_QUEUE_DESC q{};
    q.Type = D3D12_COMMAND_LIST_TYPE_COPY;
    if (FAILED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))) ||
        FAILED(device->CreateCommandAllocator(q.Type,IID_PPV_ARGS(&allocator))) ||
        FAILED(device->CreateCommandList(0,q.Type,allocator.Get(),nullptr,IID_PPV_ARGS(&list)))) return -6;
    list->CopyBufferRegion(readback.Get(),0,shared.Get(),0,4);
    if (FAILED(list->Close())) return -7;
    if (FAILED(queue->Signal(fence.Get(),1))) return -8;
    cudaExternalSemaphoreWaitParams wait{};
    wait.params.fence.value = 1;
    CHECK_CUDA(cudaWaitExternalSemaphoresAsync(&imports.semaphore,&wait,1,imports.stream));
    CHECK_CUDA(cudaMemsetAsync(imports.mapped,0x5a,4,imports.stream));
    cudaExternalSemaphoreSignalParams signal{};
    signal.params.fence.value = 2;
    CHECK_CUDA(cudaSignalExternalSemaphoresAsync(&imports.semaphore,&signal,1,imports.stream));
    if (FAILED(queue->Wait(fence.Get(),2))) return -9;
    ID3D12CommandList* commands[] = {list.Get()};
    queue->ExecuteCommandLists(1,commands);
    if (FAILED(queue->Signal(fence.Get(),3)) || FAILED(fence->SetEventOnCompletion(3,nullptr))) return -10;
    D3D12_RANGE range{0,4};
    void* value = nullptr;
    if (FAILED(readback->Map(0,&range,&value))) return -11;
    bool valid = *static_cast<unsigned*>(value) == 0x5a5a5a5a;
    readback->Unmap(0,nullptr);
    return valid ? 0 : -12;
}

#include "SdfNative.h"
#include <memory>

// The worker owns the pool. The game marks a lease submitted before it starts
// another job. Odd fence values belong to CUDA, even values to the RHI queue.
struct SharedSlot {
    ComPtr<ID3D12Resource> resource;
    ComPtr<ID3D12Fence> fence;
    Imports imports;
    uint64_t ready=0;
    bool submitted=false;
};

SharedSlot* makeSlot(void* native,size_t bytes)
{
    auto* device=static_cast<ID3D12Device*>(native);
    auto s=std::make_unique<SharedSlot>();
    auto& i=s->imports;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=bytes;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask=heap.VisibleNodeMask=1;
    if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_SHARED,&desc,
        D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&s->resource))) ||
       FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&s->fence))) ||
       FAILED(device->CreateSharedHandle(s->resource.Get(),nullptr,GENERIC_ALL,nullptr,&i.memoryHandle)) ||
       FAILED(device->CreateSharedHandle(s->fence.Get(),nullptr,GENERIC_ALL,nullptr,&i.fenceHandle))) return nullptr;
    cudaExternalMemoryHandleDesc mem{};
    mem.type=cudaExternalMemoryHandleTypeD3D12Resource;
    mem.handle.win32.handle=i.memoryHandle;
    mem.size=device->GetResourceAllocationInfo(0,1,&desc).SizeInBytes;
    mem.flags=cudaExternalMemoryDedicated;
    cudaExternalMemoryBufferDesc buf{};
    buf.size=bytes;
    cudaExternalSemaphoreHandleDesc sem{};
    sem.type=cudaExternalSemaphoreHandleTypeD3D12Fence;
    sem.handle.win32.handle=i.fenceHandle;
    if(cudaImportExternalMemory(&i.memory,&mem)!=cudaSuccess ||
       cudaExternalMemoryGetMappedBuffer(&i.mapped,i.memory,&buf)!=cudaSuccess ||
       cudaImportExternalSemaphore(&i.semaphore,&sem)!=cudaSuccess) return nullptr;
    return s.release();
}

bool slotAvailable(SharedSlot* s)
{
    return s->fence->GetCompletedValue()>=s->ready+unsigned(s->submitted);
}

void releaseSlot(SharedSlot* s)
{
    if(!slotAvailable(s)) s->fence->SetEventOnCompletion(s->ready+unsigned(s->submitted),nullptr);
    delete s;
}

void* beginSlot(SharedSlot* s,cudaStream_t stream,SdfTransfer& output)
{
    if(s->submitted) {
        cudaExternalSemaphoreWaitParams wait{};
        wait.params.fence.value=s->ready+1;
        if(cudaWaitExternalSemaphoresAsync(&s->imports.semaphore,&wait,1,stream)!=cudaSuccess) return nullptr;
    }
    output.Resource=s->resource.Get();
    output.Fence=s->fence.Get();
    output.Ready=s->ready ? s->ready+2 : 1;
    return s->imports.mapped;
}

int finishSlot(SharedSlot* s,cudaStream_t stream,SdfTransfer& output)
{
    cudaExternalSemaphoreSignalParams signal{};
    signal.params.fence.value=output.Ready;
    auto status=cudaSignalExternalSemaphoresAsync(&s->imports.semaphore,&signal,1,stream);
    if(status!=cudaSuccess) return int(status);
    s->ready=output.Ready;
    s->submitted=false;
    output.Submitted=&s->submitted;
    return 0;
}

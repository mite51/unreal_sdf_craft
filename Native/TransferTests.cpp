#include "SdfNative.h"
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cmath>
#include <stdexcept>
#include <memory>
#include <cstdio>
#include <cstring>
#include <vector>

using Microsoft::WRL::ComPtr;
extern "C" __declspec(dllimport) int SdfCudaDevice(void*);
extern "C" __declspec(dllimport) int SdfPrepare(void*);

static void require(bool ok,const char* message)
{
    if (!ok) throw std::runtime_error(message);
}
static void check(HRESULT hr)
{
    require(SUCCEEDED(hr),"D3D12 operation failed");
}
int main(int argc,char** argv) try
{
    // Read the actual D3D12 buffers in both cases. The queued case must
    // exercise normal publication without the synchronizing CUDA audit.
    const bool audit=argc==1;
    require(audit || (argc==2 && !std::strcmp(argv[1],"--queued")),"Unknown transfer mode");
    ComPtr<IDXGIFactory6> factory;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    ComPtr<ID3D12Device> device;
    int index=-1;
    for (UINT i=0;index<0;++i) {
        ComPtr<IDXGIAdapter1> adapter;
        check(factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter)));
        device.Reset();
        if(SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device))))
            index=SdfCudaDevice(device.Get());
    }
    D3D12_COMMAND_QUEUE_DESC q{};
    q.Type=D3D12_COMMAND_LIST_TYPE_COPY;
    ComPtr<ID3D12CommandQueue> queue;
    check(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
    std::unique_ptr<SdfSession,decltype(&SdfDestroy)> session(SdfCreate(index),SdfDestroy);
    auto* s=session.get();
    const SdfTree* trees=nullptr;
    int count=0;
    require(!SdfCatalog(s,&trees,&count),"Catalog failed");
    unsigned ordinary=0,adaptive=0,reused=0;
    std::vector<SdfVertex> savedVertices[2];
    std::vector<unsigned> savedIndices[2];
    // Start with an ordinary shoreline before the workshop and history tests.
    for(int k=-1;k<13;++k) {
        int x=k<0 ? -2 : k>=9 ? 0 : k%3-1;
        int z=k<0 ? 0 : -5;
        if (k>=9 && k<=11) {
            SdfCommand edit{};
            edit.Origin[0]=.05f;
            edit.Origin[1]=115.f;
            edit.Origin[2]=-306.5f;
            edit.Direction[1]=-1.f;
            edit.TileCount=1;
            edit.TileZ[0]=-5;
            edit.Action=k==9 ? SdfAction::Cut : k==10 ? SdfAction::Undo : SdfAction::Redo;
            SdfResult result{};
            require(SdfEdit(s,&edit,&result) && result.DirtyMask,"Seam edit failed");
        }
        if(k==5) {
            SdfCommand cmd{};
            cmd.Action=SdfAction::Workshop;
            SdfResult result{};
            require(SdfEdit(s,&cmd,&result),"Workshop failed");
        }
        SdfTileView tile{},parts[16]{};
        require(!SdfBuildParts(s,x,z,k>=9?0x31:k==8?0x101:0xffff,&tile,parts),"Tile failed");
        if (k<0) {
            // A real D3D12 device whose LUID cannot match any CUDA adapter.
            ComPtr<IDXGIAdapter> warp;
            ComPtr<ID3D12Device> other;
            check(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
            check(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&other)));
            require(SdfCudaDevice(other.Get())==-1,"WARP unexpectedly matched CUDA");
            const int fallback=SdfPrepare(other.Get());
            require(fallback>=0,"No CUDA compute fallback");
            SdfTransfer rejected{};
            require(SdfTransferTile(s,other.Get(),x,z,parts,audit,&rejected)==-2 &&
                !rejected.Mask && !rejected.Resource && !rejected.Submitted,"Unsafe cross-adapter transfer");
            require(parts[0].Vertices && parts[0].Indices && parts[0].IndexCount,"Missing host fallback");
            require(SdfPrepare(device.Get())==index,"Cannot recover matching device");
            printf("WARP mismatch rejected, compute %d, host indices %d, retry on device %d\n",
                   fallback,parts[0].IndexCount,index);
        }
        if (k==9) {
            require(tile.KernelMs>0,"Fresh cut incorrectly reused a mesh");
            printf("Seam cut workers=%d adaptive_ms=%.4f kernel_ms=%.4f\n",
                   tile.AdaptiveWorkers,tile.AdaptiveMs,tile.KernelMs);
        }
        if (k>=10) require(tile.AdaptiveCount && tile.KernelMs==0,"History miss");
        if (k==7 || k>=9) {
            auto& part=parts[0];
            auto& vertices=savedVertices[k==7 || k==10 ? 0 : 1];
            auto& indices=savedIndices[k==7 || k==10 ? 0 : 1];
            require(part.VertexCount && part.IndexCount,"Missing seam geometry");
            if (k==7 || k==9) {
                vertices.assign(part.Vertices,part.Vertices+part.VertexCount);
                indices.assign(part.Indices,part.Indices+part.IndexCount);
                if (k==9) require(vertices.size()!=savedVertices[0].size() ||
                    std::memcmp(vertices.data(),savedVertices[0].data(),vertices.size()*sizeof(SdfVertex)),
                    "Cut did not change mesh");
            } else {
                require(vertices.size()==part.VertexCount && indices.size()==part.IndexCount &&
                    !std::memcmp(vertices.data(),part.Vertices,vertices.size()*sizeof(SdfVertex)) &&
                    !std::memcmp(indices.data(),part.Indices,indices.size()*sizeof(unsigned)),
                    "History restored incorrect geometry");
            }
        }
        if(k==-1) {
            // A rapid pair of ordinary uploads can spill beyond the edit
            // buffers. A held transfer remains protected after CUDA signals.
            unsigned held=31;
            for(unsigned i=5;i<7;++i) {
                SdfTransfer spill{};
                require(!SdfTransferEditTile(s,device.Get(),x,z,parts,audit,held,&spill) &&
                        spill.Slot==i && spill.Bytes<=2*1024*1024 && !spill.HostMeshBytes,
                        "Invalid streaming spill");
                check(static_cast<ID3D12Fence*>(spill.Fence)->SetEventOnCompletion(spill.Ready,nullptr));
                held|=1u<<spill.Slot;
            }
            SdfTransfer full{};
            require(SdfTransferEditTile(s,device.Get(),x,z,parts,audit,held,&full)==-6,
                    "Reused a held streaming buffer");
        }
        if (k==9) {
            // Keep two completed leases unsubmitted. Force the cursor around
            // the ring and check that the third slot is the only reusable one.
            unsigned held=0;
            for (int j=0;j<5;++j) {
                SdfTransfer lease{};
                require(!SdfTransferEditTile(s,device.Get(),x,-5,parts,audit,held,&lease),"Edit transfer failed");
                require(lease.Slot<3 && !(held & (1u<<lease.Slot)),"Overwrote a pending edit lease");
                auto* signal=static_cast<ID3D12Fence*>(lease.Fence);
                check(signal->SetEventOnCompletion(lease.Ready,nullptr));
                if(j<2) held|=1u<<lease.Slot;
            }
        }
        if(k==9) {
            // Simulate an edit burst with all three main slots held. Even a
            // completed but unpublished spill lease must not be recycled.
            SdfTileView partial[16]{};
            partial[0]=parts[0];
            unsigned held=7;
            for(int j=0;j<2;++j) {
                SdfTransfer spill{};
                require(!SdfTransferEditTile(s,device.Get(),x,-5,partial,audit,held,&spill),
                        "Paired edit spill failed");
                require(spill.Slot==3+j && spill.Bytes>2*1024*1024 && !spill.HostMeshBytes,
                        "Invalid large edit spill");
                check(static_cast<ID3D12Fence*>(spill.Fence)->SetEventOnCompletion(spill.Ready,nullptr));
                held|=1u<<spill.Slot;
            }
            SdfTransfer full{};
            require(SdfTransferEditTile(s,device.Get(),x,-5,partial,audit,held,&full)==-6,
                    "Reused a held buffer");
        }
        SdfTransfer batch{};
        int code=SdfTransferTile(s,device.Get(),x,z,parts,audit,&batch);
        if(code) {printf("Transfer status %d on tile %d\n",code,k);return 1;}
        require(batch.Bytes && bool(batch.CheckBytes)==audit && batch.Ready%2==1,"Empty or invalid batch");
        printf("tile %d slot %u ready %llu columns %04x all %04x bytes %u\n",k,batch.Slot,
            (unsigned long long)batch.Ready,batch.Columns,batch.Mask,batch.Bytes);
        if(k==3 || k==4) require(batch.SourceBytes<1024,"Unchanged chunks uploaded again");
        ordinary+=batch.Columns!=0;
        require(!batch.HostMeshBytes,"Terrain re-uploaded through host");
        adaptive+=batch.Mask!=batch.Columns;
        reused+=batch.Ready>1;
        // Drop a lease just as a teleport can discard an obsolete job.
        if(k==2) continue;
        auto* resource=static_cast<ID3D12Resource*>(batch.Resource);
        auto* fence=static_cast<ID3D12Fence*>(batch.Fence);
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type=D3D12_HEAP_TYPE_READBACK;
        heap.CreationNodeMask=heap.VisibleNodeMask=1;
        auto desc=resource->GetDesc();
        ComPtr<ID3D12Resource> dst;
        check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,IID_PPV_ARGS(&dst)));
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> list;
        check(device->CreateCommandAllocator(q.Type,IID_PPV_ARGS(&allocator)));
        check(device->CreateCommandList(0,q.Type,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));
        list->CopyBufferRegion(dst.Get(),0,resource,0,batch.Bytes);
        check(list->Close());
        check(queue->Wait(fence,batch.Ready));
        ID3D12CommandList* lists[]={list.Get()};
        queue->ExecuteCommandLists(1,lists);
        check(queue->Signal(fence,batch.Ready+1));
        *batch.Submitted=true;
        check(fence->SetEventOnCompletion(batch.Ready+1,nullptr));
        void* raw=nullptr;
        D3D12_RANGE range{0,batch.Bytes};
        check(dst->Map(0,&range,&raw));
        bool grassSide=false, sandSide=false;
        for(int n=0;n<16;++n) if(batch.Mask&(1<<n)) {
            auto& part=parts[n];
            auto* words=reinterpret_cast<const unsigned*>(static_cast<const char*>(raw)+batch.Offset[n]);
            int nv=part.VertexCount;
            for(int j=0;j<nv;++j) {
                auto& a=part.Vertices[j];
                const auto* pos=reinterpret_cast<const float*>(words+3*j);
                require(std::abs(pos[0]-100*a.Position[0])<.021f &&
                        std::abs(pos[1]-100*a.Position[2])<.021f &&
                        std::abs(pos[2]-100*a.Position[1])<.021f,"Wrong D3D12 position");
                require(words[9*nv+j]==(0xff000000u|(a.Blend[2]<<16)|(a.Blend[3]<<8)),"Wrong material");
                // At (-118,47) two grass and two sand columns meet. Both
                // materials must receive the same half-float V in D3D12.
                if (k<0 && a.UV[0]==-2 && a.Position[0]==10 && a.Position[2]==47) {
                    require(a.Blend[0]==128 && a.UV[1]==.5f,"Wrong shore coverage");
                    require((words[5*nv+4*j]>>16)==0x3800u,"Missing sand coverage in D3D12");
                    grassSide |= a.Layers[0]==2;
                    sandSide |= a.Layers[0]==4;
                }
            }
            auto* ix=words+10*nv;
            for(int j=0;j<part.IndexCount;j+=3) {
                auto* a=part.Indices+j;
                require(ix[j]==a[0] && ((ix[j+1]==a[1] && ix[j+2]==a[2]) ||
                    (ix[j+1]==a[2] && ix[j+2]==a[1])),"Wrong D3D12 triangle");
            }
        }
        if(k<0) require(grassSide && sandSide,"Missing grass/sand boundary");
        dst->Unmap(0,nullptr);
    }
    require(ordinary && adaptive && reused,"Insufficient transfer coverage");
    return 0;
}
catch(const std::exception& e) { puts(e.what());return 1; }

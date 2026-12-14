#include "SdfTransfer.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SdfRenderData.h"
#include "ID3D12DynamicRHI.h"
#include "RHICommandList.h"

namespace
{
struct FCopy
{
    TSharedPtr<FSdfGpuStreams> Streams;
    uint32 Offset,Vertices,Indices;
};
struct FRange
{
    FBufferRHIRef Buffer;
    uint32 Offset;
};
}

void SdfQueueTransfer(const SdfTransfer& Transfer,TSharedPtr<FSdfRenderData>* Mesh)
{
    TArray<FCopy> Copies;
    for(int N=0;N<16;++N) if(Transfer.Mask&(1<<N))
    {
        auto& M=*Mesh[N];
        M.Gpu=MakeShared<FSdfGpuStreams>();
        Copies.Add(FCopy{M.Gpu,Transfer.Offset[N],M.Vertices.PositionVertexBuffer.GetNumVertices(),uint32(M.Indices.Indices.Num())});
    }
    *Transfer.Submitted=true;
    // The command runs before any component registration for this batch.
    // Only the persistent UE buffers are retained across proxy re-registration.
    ENQUEUE_RENDER_COMMAND(SdfTerrainTransfer)([Copies=MoveTemp(Copies),Transfer](FRHICommandListImmediate& Cmd)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_RenderUpload);
        TArray<FRange> Ranges;
        TArray<FRHITransitionInfo> Barriers;
        for(const auto& Copy:Copies)
        {
            const uint32 V=Copy.Vertices;
            const uint32 Sizes[]={12*V,8*V,16*V,4*V,4*Copy.Indices};
            uint32 Offset=Copy.Offset;
            for(int I=0;I<5;++I)
            {
                // Multi-state UAV-capable buffers receive individual D3D12
                // resources, avoiding offsets into manually suballocated heaps.
                auto Desc=FRHIBufferCreateDesc::Create(TEXT("SdfCudaMesh"),Sizes[I],I==4?4:0,
                    BUF_Static|BUF_ShaderResource|BUF_UnorderedAccess|(I==4?BUF_IndexBuffer:BUF_VertexBuffer));
                Desc.SetInitialState(ERHIAccess::CopyDest);
                auto& Buffer=Copy.Streams->Buffers[I];
                Buffer=Cmd.CreateBuffer(Desc);
                Ranges.Add(FRange{Buffer,Offset});
                Offset+=Sizes[I];
                Barriers.Emplace(Buffer.GetReference(),ERHIAccess::CopyDest,ERHIAccess::VertexOrIndexBuffer|ERHIAccess::SRVMask);
            }
            check(Offset<=Transfer.Bytes);
        }
        Cmd.EnqueueLambda([Ranges=MoveTemp(Ranges),Transfer](FRHICommandListImmediate& List)
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_RhiCopy);
            auto* D3D=GetID3D12DynamicRHI();
            auto* Fence=static_cast<ID3D12Fence*>(Transfer.Fence);
            auto* Source=static_cast<ID3D12Resource*>(Transfer.Resource);
            D3D->RHIWaitManualFence(List,Fence,Transfer.Ready,nullptr);
            D3D->RHIFlushResourceBarriers(List,0);
            auto* Commands=D3D->RHIGetGraphicsCommandList(List,0);
            for(const auto& Range:Ranges)
            {
                auto* Dest=D3D->RHIGetResource(Range.Buffer.GetReference());
                const uint32 Size=Range.Buffer->GetSize();
                if(Dest->GetDesc().Width!=Align(Size,16u))
                    UE_LOG(LogTemp,Fatal,TEXT("Unexpected D3D12 buffer allocation for SDF transfer"));
                D3D->RHIUpdateResourceResidency(List,0,Range.Buffer);
                Commands->CopyBufferRegion(Dest,0,Source,Range.Offset,Size);
            }
            D3D->RHISignalManualFence(List,Fence,Transfer.Ready+1);
        });
        Cmd.Transition(Barriers);
    });
}

void FSdfGpuStreams::Init(FRHICommandListBase& Cmd)
{
    const EPixelFormat Formats[]={PF_R32_FLOAT,PF_R8G8B8A8_SNORM,PF_G16R16F,PF_R8G8B8A8};
    for(int I=0;I<4;++I)
    {
        Vertex[I].InitResource(Cmd);
        Vertex[I].VertexBufferRHI=Buffers[I];
        Vertex[I].ShaderResourceViewRHI=Cmd.CreateShaderResourceView(Buffers[I],
            FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(Formats[I]));
    }
    Index.InitResource(Cmd);
    Index.IndexBufferRHI=Buffers[4];
}

void FSdfGpuStreams::Bind(FLocalVertexFactory::FDataType& Layout)
{
    const auto Fetch=EVertexStreamUsage::ManualFetch;
    Layout.PositionComponent=FVertexStreamComponent(&Vertex[0],0,12,VET_Float3);
    Layout.PositionComponentSRV=Vertex[0].ShaderResourceViewRHI;
    Layout.TangentsSRV=Vertex[1].ShaderResourceViewRHI;
    Layout.TextureCoordinatesSRV=Vertex[2].ShaderResourceViewRHI;
    Layout.NumTexCoords=4;
    Layout.LightMapCoordinateIndex=0;
    for(int I=0;I<2;++I)
    {
        Layout.TangentBasisComponents[I]=FVertexStreamComponent(&Vertex[1],I*4,8,VET_PackedNormal,Fetch);
        Layout.TextureCoordinates.Add(FVertexStreamComponent(&Vertex[2],I*8,16,VET_Half4,Fetch));
    }
    Layout.LightMapCoordinateComponent=FVertexStreamComponent(&Vertex[2],0,16,VET_Half2,Fetch);
    Layout.ColorIndexMask=~0u;
    Layout.ColorComponent=FVertexStreamComponent(&Vertex[3],0,4,VET_Color,Fetch);
    Layout.ColorComponentsSRV=Vertex[3].ShaderResourceViewRHI;
}

void FSdfGpuStreams::Release()
{
    Index.ReleaseResource();
    for(auto& V:Vertex) V.ReleaseResource();
}

#pragma once
#include "CoreMinimal.h"
#include "RenderResource.h"
#include "LocalVertexFactory.h"
#include "SdfNative.h"

struct FSdfGpuStreams
{
    // References are shared by the chunks in a packed tile. Each proxy
    // still addresses local vertices and owns its own typed SRV slices.
    FBufferRHIRef Buffers[5];
    uint32 FirstVertex=0, VertexCount=0, FirstIndex=0;
    FVertexBufferWithSRV Vertex[4];
    FIndexBuffer Index;
    void Init(FRHICommandListBase& Cmd);
    void Bind(FLocalVertexFactory::FDataType& Layout);
    void Release();
};

struct FSdfRenderData;
void SdfQueueTransfer(const SdfTransfer& Transfer,TSharedPtr<FSdfRenderData>* Mesh);

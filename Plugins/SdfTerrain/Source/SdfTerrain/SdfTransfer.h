#pragma once
#include "CoreMinimal.h"
#include "RenderResource.h"
#include "LocalVertexFactory.h"
#include "SdfNative.h"

struct FSdfGpuStreams
{
    FBufferRHIRef Buffers[5];
    FVertexBufferWithSRV Vertex[4];
    FIndexBuffer Index;
    void Init(FRHICommandListBase& Cmd);
    void Bind(FLocalVertexFactory::FDataType& Layout);
    void Release();
};

struct FSdfRenderData;
void SdfQueueTransfer(const SdfTransfer& Transfer,TSharedPtr<FSdfRenderData>* Mesh);

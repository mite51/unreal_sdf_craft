#pragma once

#include "LightBricks.h"
#include "BasinGrid.h"
#include "DynamicMeshBuilder.h"
#include "StaticMeshResources.h"
#include "GrassScatter.h"

struct FSdfRenderData
{
    FStaticMeshVertexBuffers Vertices;
    FDynamicMeshIndexBuffer32 Indices;
    // Direct uploads retain GPU buffers across proxy recreation. The CPU
    // render arrays are scratch, independent of collision points and faces.
    uint32 VertexCount=0, IndexCount=0;
    TUniquePtr<Cave::Brick> Light;
    TSharedPtr<struct FSdfLumen> Lumen;
    TSharedPtr<struct FSdfGpuStreams> Gpu;
    TUniquePtr<BasinGrid> Crossings[2];
    bool Adaptive = false, Welded = false;
    int32 Features[4]{};
    TArray<FVector3f> Points;
    TArray<int32> Faces;
    std::vector<SdfGrass::Seed> Grass;
    FBox Bounds{ForceInit};
    // Render-thread only. During re-registration old and new proxies can overlap.
    int32 ProxyCount = 0;
#if RHI_RAYTRACING
    TUniquePtr<FRayTracingGeometry> TraceGeometry;
#endif
};

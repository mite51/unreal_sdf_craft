#include "SdfTileComponent.h"
#include "SdfTracing.h"
#include "SdfTransfer.h"
#include "SdfRenderData.h"
#include "SdfLumen.h"
#include "SceneManagement.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "PrimitiveViewRelevance.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "RayTracingInstance.h"

bool USdfTileComponent::UseOcclusionQueries()
{
    static const bool Enabled=FParse::Param(FCommandLine::Get(),TEXT("SdfTileQueries"));
    return Enabled;
}

namespace
{
class FSdfTileProxy final : public FPrimitiveSceneProxy
{
    TSharedPtr<FSdfRenderData> Data;
    FLocalVertexFactory Factory;
    FMaterialRelevance Relevance;
    const FMaterialRenderProxy* Material;
    // Geometry and material bindings live for the entire proxy lifetime.
    // Replacing a terrain partition registers its own new draw commands.
    const bool StaticDraw=Data->Lumen.IsValid() || !FParse::Param(FCommandLine::Get(),TEXT("SdfDynamicTerrain"));
    bool Initialized = false;
#if RHI_RAYTRACING
    std::atomic<bool> Submitted{false}, AwaitingResidency{false};
    const bool TraceEnabled=Data->Lumen.IsValid() && SdfHardwareLumen();
#endif

public:
    explicit FSdfTileProxy(USdfTileComponent* Component)
        : FPrimitiveSceneProxy(Component), Data(Component->Data),
          Factory(GetScene().GetFeatureLevel(), "SdfTile"),
          Relevance(Component->GetMaterialRelevance(GetScene().GetShaderPlatform())),
          Material(Component->GetMaterial(0)->GetRenderProxy())
    {
        if(StaticDraw)
        {
            EnableGPUSceneSupportFlags();
            bStaticElementsAlwaysUseProxyPrimitiveUniformBuffer=true;
        }
        if(Data->Lumen)
        {
            bSupportsDistanceFieldRepresentation=true;
            UpdateVisibleInLumenScene();
        }
    }

    // A stale negative query on a terrain partition exposes the sky through
    // the ground. Keep frustum culling and depth writes, and leave visibility
    // queries for the independent prefab and foliage components untouched.
    bool CanBeOccluded() const override { return USdfTileComponent::UseOcclusionQueries(); }

    bool HasDistanceFieldRepresentation() const override { return Data->Lumen.IsValid(); }
    void GetDistanceFieldAtlasData(const FDistanceFieldVolumeData*& Out,float& Bias) const override
    {
        Out=Data->Lumen ? &Data->Lumen->Volume : nullptr;
        Bias=0;
    }
    const FCardRepresentationData* GetMeshCardRepresentation() const override
    {
        return Data->Lumen ? &Data->Lumen->Cards : nullptr;
    }

    FIndexBuffer* DrawIndices() const
    {
        return Data->Gpu ? &Data->Gpu->Index : static_cast<FIndexBuffer*>(&Data->Indices);
    }

    void FillBatch(FMeshBatch& Batch)
    {
        Batch.VertexFactory=&Factory;
        Batch.MaterialRenderProxy=Material;
        Batch.ReverseCulling=IsLocalToWorldDeterminantNegative();
        Batch.Type=PT_TriangleList;
        Batch.DepthPriorityGroup=SDPG_World;
        Batch.LODIndex=0;
        auto& Element=Batch.Elements[0];
        Element.IndexBuffer=DrawIndices();
        Element.VertexFactoryUserData=Factory.GetUniformBuffer();
        Element.FirstIndex=Data->Gpu ? Data->Gpu->FirstIndex : 0;
        Element.MinVertexIndex=0;
        Element.MaxVertexIndex=Data->VertexCount-1;
        Element.NumPrimitives=Data->IndexCount/3;
    }

#if RHI_RAYTRACING
    bool IsRayTracingRelevant() const override { return true; }
    bool HasRayTracingRepresentation() const override { return TraceEnabled; }

    void GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector) override
    {
        if(!TraceEnabled || !Data->TraceGeometry || !Collector.GetVisibilityMap()) return;
        const auto& Geometry=*Data->TraceGeometry;
        // A valid initializer can outlive an evicted BLAS. Reference it even
        // while skipping the draw so UE can make it resident on a later frame.
        if(Geometry.IsEvicted() || Geometry.HasPendingBuildRequest())
        {
            const auto Handle=Geometry.GetGeometryHandle();
            if(!Handle.IsNull()) Collector.AddReferencedGeometry(Handle);
            if(Geometry.IsEvicted())
            {
                if(!AwaitingResidency.exchange(true)) ++SdfEvictedMeshes;
            }
            else ++SdfPendingBuilds;
            return;
        }
        if(!Geometry.IsValid()) return;
        if(AwaitingResidency.load(std::memory_order_relaxed) && AwaitingResidency.exchange(false))
            ++SdfResumedMeshes;
        if(!Submitted.load(std::memory_order_relaxed) && !Submitted.exchange(true))
            ++SdfSubmittedMeshes;
        FRayTracingInstance Instance;
        Instance.Geometry=Data->TraceGeometry.Get();
        Instance.InstanceTransforms.Add(GetLocalToWorld());
        FMeshBatch& Batch=Instance.Materials.AddDefaulted_GetRef();
        FillBatch(Batch);
        Batch.SegmentIndex=0;
        Batch.bCanApplyViewModeOverrides=false;
        for(int32 I=0; I<Collector.GetViews().Num(); ++I)
            if(Collector.GetVisibilityMap() & (1u<<I))
                Collector.AddRayTracingInstance(I,Instance);
    }
#endif

    void DrawStaticElements(FStaticPrimitiveDrawInterface* PDI) override
    {
        if(!StaticDraw) return;
        FMeshBatch Batch;
        FillBatch(Batch);
        PDI->DrawMesh(Batch,1.f);
    }

    void CreateRenderThreadResources(FRHICommandListBase& Cmd) override
    {
        auto& V = Data->Vertices;
        if (++Data->ProxyCount == 1)
        {
            if(Data->Gpu) Data->Gpu->Init(Cmd);
            else
            {
                V.PositionVertexBuffer.InitResource(Cmd);
                V.StaticMeshVertexBuffer.InitResource(Cmd);
                V.ColorVertexBuffer.InitResource(Cmd);
                Data->Indices.InitResource(Cmd);
            }
#if RHI_RAYTRACING
            // Tiles are immutable. Only a newly published mesh needs a new BLAS.
            if(TraceEnabled)
            {
                FRayTracingGeometryInitializer Init;
                Init.DebugName=FName(TEXT("SdfTile"));
                Init.IndexBuffer=DrawIndices()->IndexBufferRHI;
                Init.IndexBufferStride=Init.IndexBuffer->GetStride();
                if(Data->Gpu) Init.IndexBufferOffset=Data->Gpu->FirstIndex*Init.IndexBufferStride;
                Init.TotalPrimitiveCount=Data->IndexCount/3;
                Init.GeometryType=RTGT_Triangles;
                Init.bFastBuild=true;
                Init.bAllowUpdate=false;
                auto& Segment=Init.Segments.AddDefaulted_GetRef();
                Segment.VertexBuffer=Data->Gpu ? Data->Gpu->Buffers[0] : V.PositionVertexBuffer.VertexBufferRHI;
                if(Data->Gpu) Segment.VertexBufferOffset=Data->Gpu->FirstVertex*Segment.VertexBufferStride;
                Segment.MaxVertices=Data->VertexCount;
                Segment.NumPrimitives=Init.TotalPrimitiveCount;
                Data->TraceGeometry=MakeUnique<FRayTracingGeometry>();
                ++SdfLiveTraceGeometry;
                Data->TraceGeometry->SetInitializer(Init);
                Data->TraceGeometry->InitResource(Cmd);
            }
#endif
        }
        FLocalVertexFactory::FDataType Layout;
        if(Data->Gpu) Data->Gpu->Bind(Layout);
        else
        {
            V.PositionVertexBuffer.BindPositionVertexBuffer(&Factory, Layout);
            V.StaticMeshVertexBuffer.BindTangentVertexBuffer(&Factory, Layout);
            V.StaticMeshVertexBuffer.BindPackedTexCoordVertexBuffer(&Factory, Layout);
            V.StaticMeshVertexBuffer.BindLightMapVertexBuffer(&Factory, Layout, 0);
            V.ColorVertexBuffer.BindColorVertexBuffer(&Factory, Layout);
        }
        Factory.SetData(Cmd, Layout);
        Factory.InitResource(Cmd);
        Initialized = true;
    }

    ~FSdfTileProxy() override
    {
        if (!Initialized) return;
        Factory.ReleaseResource();
        if (--Data->ProxyCount == 0)
        {
#if RHI_RAYTRACING
            if(Data->TraceGeometry)
            {
                Data->TraceGeometry->ReleaseResource();
                Data->TraceGeometry.Reset();
                --SdfLiveTraceGeometry;
            }
#endif
            if(Data->Gpu) Data->Gpu->Release();
            else
            {
                Data->Indices.ReleaseResource();
                Data->Vertices.ColorVertexBuffer.ReleaseResource();
                Data->Vertices.StaticMeshVertexBuffer.ReleaseResource();
                Data->Vertices.PositionVertexBuffer.ReleaseResource();
            }
        }
    }

    SIZE_T GetTypeHash() const override
    {
        static uint8 Type;
        return reinterpret_cast<SIZE_T>(&Type);
    }

    uint32 GetMemoryFootprint() const override
    {
        return sizeof(*this) + GetAllocatedSize() + Data->Indices.Indices.GetAllocatedSize()
            + (Data->Gpu ? 0 : Data->VertexCount * (12 + 8 + 16 + 4));
    }

    FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
    {
        FPrimitiveViewRelevance Flags;
        Flags.bStaticRelevance = StaticDraw;
        Flags.bDynamicRelevance = !Flags.bStaticRelevance;
        Flags.bDrawRelevance = IsShown(View);
        Flags.bShadowRelevance = IsShadowCast(View);
        Flags.bRenderInDepthPass = ShouldRenderInDepthPass();
        Flags.bRenderInMainPass = ShouldRenderInMainPass();
        Flags.bRenderCustomDepth = ShouldRenderCustomDepth();
        Relevance.SetPrimitiveViewRelevance(Flags);
        Flags.bVelocityRelevance = DrawsVelocity() && (Flags.bOpaque || Flags.bMasked) && Flags.bRenderInMainPass;
#if !UE_BUILD_SHIPPING
        static std::atomic<int> Reports{0};
        if(Data->Adaptive && Reports.load()<2 && Reports.fetch_add(1)<2)
        {
            bool Trace=false;
#if RHI_RAYTRACING
            Trace=IsRayTracingRelevant() && HasRayTracingRepresentation();
#endif
            UE_LOG(LogTemp,Display,TEXT("Adaptive proxy shadow=%d depth=%d velocity=%d distanceField=%d rayTracing=%d"),
                int(Flags.bShadowRelevance),int(Flags.bRenderInDepthPass),int(Flags.bVelocityRelevance),
                int(HasDistanceFieldRepresentation()),int(Trace));
        }
#endif
        return Flags;
    }

    void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily&,
                                uint32 Visible, FMeshElementCollector& Collector) const override
    {
        if(Data->Lumen) return;
        for (int32 I=0; I<Views.Num(); ++I)
        {
            if (!(Visible & (1u << I))) continue;
            auto& Batch = Collector.AllocateMesh();
            Batch.VertexFactory = &Factory;
            Batch.MaterialRenderProxy = Material;
            Batch.ReverseCulling = IsLocalToWorldDeterminantNegative();
            Batch.Type = PT_TriangleList;
            Batch.DepthPriorityGroup = SDPG_World;
            auto& Element = Batch.Elements[0];
            Element.IndexBuffer = DrawIndices();
            Element.FirstIndex = Data->Gpu ? Data->Gpu->FirstIndex : 0;
            Element.MinVertexIndex = 0;
            Element.MaxVertexIndex = Data->VertexCount-1;
            Element.NumPrimitives = Data->IndexCount/3;
            auto& Uniforms = Collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>();
            FPrimitiveUniformShaderParametersBuilder Builder;
            BuildUniformShaderParameters(Builder);
            Uniforms.Set(Collector.GetRHICommandList(), Builder);
            Element.PrimitiveUniformBufferResource = &Uniforms.UniformBuffer;
            Collector.AddMesh(I, Batch);
        }
    }
};
}

FBoxSphereBounds USdfTileComponent::CalcBounds(const FTransform& LocalToWorld) const
{
    return Data ? FBoxSphereBounds(Data->Bounds).TransformBy(LocalToWorld) : Super::CalcBounds(LocalToWorld);
}

FPrimitiveSceneProxy* USdfTileComponent::CreateSceneProxy()
{
    return Data && Data->IndexCount && GetMaterial(0) ? new FSdfTileProxy(this) : nullptr;
}

bool USdfTileComponent::ContainsPhysicsTriMeshData(bool) const
{
    return Data && !Data->Faces.IsEmpty();
}

bool USdfTileComponent::GetPhysicsTriMeshData(FTriMeshCollisionData* Out, bool)
{
    if (!ContainsPhysicsTriMeshData(false)) return false;
    Out->Vertices = Data->Points;
    Out->Indices.SetNumUninitialized(Data->Faces.Num()/3);
    for (int32 I=0; I<Out->Indices.Num(); ++I)
    {
        auto& Face = Out->Indices[I];
        Face.v0 = Data->Faces[3*I];
        Face.v1 = Data->Faces[3*I+1];
        Face.v2 = Data->Faces[3*I+2];
    }
    Out->MaterialIndices.SetNumZeroed(Out->Indices.Num());
    Out->bFlipNormals = true;
    Out->bFastCook = true;
    return true;
}

#include "TerrainStream.h"
#include "HAL/PlatformMemory.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SdfTracing.h"
#include "SdfTransfer.h"
#include "SdfBasin.h"
#include "Engine/Texture2D.h"
#include "Forest.h"
#include "Grass.h"
#include "HillsideLight.h"
#include "Watermill.h"
#include "RenderCommandFence.h"
#include "DynamicRHI.h"
#include "RHIStats.h"
#include "Engine/Console.h"
#include "SdfViews.h"
#include "InputCoreTypes.h"
#include "UnrealClient.h"
#include "UnrealEngine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "SceneView.h"
#include "ConvexVolume.h"
#include "Misc/FileHelper.h"
#include "Async/Async.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SdfTileComponent.h"
#include "SdfRenderData.h"
#include "SdfLumen.h"
#include "Async/ParallelFor.h"
#include "SdfCoordinates.h"
#include "SdfNative.h"
#include "WorkshopRoute.h"
#include "SdfTerrain.h"

namespace
{
TAutoConsoleVariable<int32> GenerationRadius(TEXT("sdf.GenerationRadius"),1,
    TEXT("View and generation radius in 64m tiles (0-20). Ordinary play only."));
TAutoConsoleVariable<int32> DetailRadius(TEXT("sdf.DetailRadius"),8,
    TEXT("Full-detail terrain radius in tiles (8-20). Limited by sdf.GenerationRadius."));
static const auto& MillView=SdfViews::HillViews[0];

struct FNativeWorld
{
    FForestWorker Forest;
    bool Lumen=true;
    bool Baseline=false;
    decltype(&SdfVisibleChunks) Visible=nullptr;
    bool Prefabs=false;
    bool Mill=false;
    TArray<SdfBlock> InitialBlocks;
    decltype(&SdfGetBlocks) GetBlocks=nullptr;
    decltype(&SdfCatalog) Catalog=nullptr;
    decltype(&SdfForestRegion) Populate=nullptr;
    bool Play = false, Initialized = false;
    decltype(&SdfEdit) Edit = nullptr;
    decltype(&SdfSetStreamWindow) SetWindow=nullptr;
    decltype(&SdfBuildHorizon) Horizon=nullptr;
    void* Library = nullptr;
    void* Adapter=nullptr;
    decltype(&SdfTransferTile) Transfer=nullptr;
    decltype(&SdfTransferEditTile) TransferEdit=nullptr;
    bool Verify=false;
    bool BatchEdits=FPlatformMisc::GetEnvironmentVariable(TEXT("SDF_ADAPTIVE_WORKERS"))!=TEXT("1");
    decltype(&SdfGpuFrame) GpuFrame=nullptr;
    decltype(&SdfTryLimitFrame) TryLimitFrame=nullptr;
    decltype(&SdfBuildParts) Parts = nullptr;
    decltype(&SdfBuild) Build = nullptr;
    decltype(&SdfDestroy) Destroy = nullptr;
    SdfSession* Session = nullptr;

    decltype(&SdfCreate) Create = nullptr;
    TSharedFuture<int32> Device;

    FNativeWorld(void* Handle, TSharedFuture<int32> Prepared) : Library(Handle), Device(MoveTemp(Prepared))
    {
        if (!Library) return;
        Create = reinterpret_cast<decltype(&SdfCreate)>(FPlatformProcess::GetDllExport(Library, TEXT("SdfCreate")));
        TryLimitFrame=reinterpret_cast<decltype(TryLimitFrame)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfTryLimitFrame")));
        GpuFrame=reinterpret_cast<decltype(GpuFrame)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfGpuFrame")));
        Parts = reinterpret_cast<decltype(Parts)>(FPlatformProcess::GetDllExport(Library, TEXT("SdfBuildParts")));
        Build = reinterpret_cast<decltype(Build)>(FPlatformProcess::GetDllExport(Library, TEXT("SdfBuild")));
        Destroy = reinterpret_cast<decltype(Destroy)>(FPlatformProcess::GetDllExport(Library, TEXT("SdfDestroy")));
        Edit = reinterpret_cast<decltype(Edit)>(FPlatformProcess::GetDllExport(Library, TEXT("SdfEdit")));
        GetBlocks=reinterpret_cast<decltype(GetBlocks)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfGetBlocks")));
        SetWindow=reinterpret_cast<decltype(SetWindow)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfSetStreamWindow")));
        Horizon=reinterpret_cast<decltype(Horizon)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfBuildHorizon")));
        Visible=reinterpret_cast<decltype(Visible)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfVisibleChunks")));
        Catalog=reinterpret_cast<decltype(Catalog)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfCatalog")));
        Populate=reinterpret_cast<decltype(Populate)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfForestRegion")));
        Verify=FParse::Param(FCommandLine::Get(),TEXT("SdfCheckTransfer"));
        if(GDynamicRHI && RHIGetInterfaceType()==ERHIInterfaceType::D3D12 &&
           FRHIGPUMask::All()==FRHIGPUMask::GPU0() &&
           !FParse::Param(FCommandLine::Get(),TEXT("SdfHostMesh")))
        {
            Adapter=GDynamicRHI->RHIGetNativeDevice();
            TransferEdit=reinterpret_cast<decltype(TransferEdit)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfTransferEditTile")));
            Transfer=reinterpret_cast<decltype(Transfer)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfTransferTile")));
        }
        if (Create && !Device.IsValid()) Session = Create(SdfTerrain::FindCudaDevice());
    }

    ~FNativeWorld()
    {
        if (Session) Destroy(Session);

    }
};

FColor SurfaceColor(const SdfVertex& V)
{
    // Linear vertex colors. Tree texture layers have their own numbering.
    static const FColor Ground[] = {
        {76,128,31}, {67,94,26}, {95,50,24}, {61,66,75}, {218,157,76},
        {64,32,14}, {133,82,36}, {34,82,18}, {122,75,34}, {230,239,252}, {117,43,26}
    };
    if (V.Layers[1] == 8)
    {
        if (V.Layers[0] < 6) return V.Layers[0] == 1 ? FColor(165,145,113) : FColor(58,27,12);
        const float Shade = FMath::Clamp(V.Blend[1] / 128.f, .3f, 1.6f);
        return FColor(uint8(29*Shade), uint8(85*Shade), uint8(16*Shade));
    }
    if (V.UV[0] < 0)
    {
        if (V.Layers[1] == 1) return Ground[0];
        if (V.Layers[1] == 2) return Ground[9];
        if (V.Layers[1] == 3) return FColor(42,72,23);
    }
    const int Layer = V.Layers[0] & 15;
    return Layer < UE_ARRAY_COUNT(Ground) ? Ground[Layer] : Ground[3];
}

struct FTile
{
    bool Coarse=false, Pinned=false;
    FIntPoint Key;
    int Visible=0;
    TSharedPtr<FSdfRenderData> Mesh[16];
    TArray<FTreeSite> Trees;
    FString Error;
    SdfTileView Metrics{};
    TSharedPtr<FSdfCook> Cooks[16];
    SdfTransfer Upload{};
    double ConversionStart=0, CpuStart=0, CpuEnd=0, SnapshotMs=0;
    double TransferMs=0;
    int TransferResult=0;
    double Started = 0, Converted = 0, DeviceMs=0, CatalogMs=0, Finished=0;
};

TSharedPtr<FSdfRenderData> ConvertMesh(const SdfTileView& View, bool Play, bool Direct=false, bool LaunchCook=false)
{
    auto Mesh = MakeShared<FSdfRenderData>();
    auto& Data = *Mesh;
    auto& Positions = Data.Vertices.PositionVertexBuffer;
    auto& Attributes = Data.Vertices.StaticMeshVertexBuffer;
    auto& Colors = Data.Vertices.ColorVertexBuffer;
    Data.VertexCount=View.VertexCount;
    Data.IndexCount=View.IndexCount;
    Positions.Init(View.VertexCount);
    if(!Direct)
    {
        Attributes.Init(View.VertexCount,4);
        Colors.Init(View.VertexCount);
    }

    // Disjoint ranges write directly into the final streams. The native view
    // remains valid until the next tile is requested on this session.
    constexpr int32 BatchSize = 8192;
    TArray<FBox> Bounds;
    Bounds.SetNumUninitialized(FMath::DivideAndRoundUp(View.VertexCount, BatchSize));
    ParallelFor(Bounds.Num(), [&](int32 Batch)
    {
        FBox Box(ForceInit);
        const int32 End = FMath::Min(View.VertexCount, (Batch+1)*BatchSize);
        for (int32 I = Batch*BatchSize; I < End; ++I)
        {
            const auto& V = View.Vertices[I];
            const auto P = SdfTerrain::PositionCm({V.Position[0], V.Position[1], V.Position[2]});
            Positions.VertexPosition(I) = FVector3f(P.X, P.Y, P.Z);
            Box += FVector(P.X, P.Y, P.Z);
            if(Direct) continue;
            const FVector Normal = FVector(V.Normal[0], V.Normal[2], V.Normal[1]).GetSafeNormal();
            FVector Tangent, Bitangent;
            Normal.FindBestAxisVectors(Tangent, Bitangent);
            const FVector3f N(Normal), T(Tangent);
            Attributes.SetVertexTangents(I, T, N ^ T, N);
            Attributes.SetVertexUV(I, 0, FVector2f(V.UV[0], V.UV[1]));
            Attributes.SetVertexUV(I, 1, FVector2f(V.Layers[0], V.Layers[1]));
            Attributes.SetVertexUV(I, 2, FVector2f(V.Layers[2], V.Layers[3]));
            Attributes.SetVertexUV(I, 3, FVector2f(V.Blend[0]/255.f,V.Blend[1]/255.f));
            Colors.VertexColor(I) = !Play ? SurfaceColor(V) : V.Layers[1]==8 ?
                FColor(V.Blend[0],V.Blend[1],V.Blend[2],255) : FColor(V.Blend[2],V.Blend[3],0,255);
        }
        Bounds[Batch] = Box;
    });
    Data.Adaptive = View.AdaptiveCount>0;
    for (const FBox& Box : Bounds) Data.Bounds += Box;

    auto& Indices = Data.Indices.Indices;
    Indices.SetNumUninitialized(View.IndexCount);
    constexpr int32 IndexBatch = 3*4096;
    ParallelFor(FMath::DivideAndRoundUp(View.IndexCount, IndexBatch), [&](int32 Batch)
    {
        const int32 End = FMath::Min(View.IndexCount, (Batch+1)*IndexBatch);
        for (int32 I = Batch*IndexBatch; I < End; I += 3)
        {
            const uint32 A = View.Indices[I], B = View.Indices[I+1], C = View.Indices[I+2];
            const auto& PA = Positions.VertexPosition(A);
            const FVector3f Cross = (Positions.VertexPosition(B)-PA) ^ (Positions.VertexPosition(C)-PA);
            const auto Normal = [&](uint32 J)
            {
                const auto& N = View.Vertices[J].Normal;
                return FVector3f(N[0],N[2],N[1]).GetSafeNormal();
            };
            const bool Flip = (Cross | (Normal(A)+Normal(B)+Normal(C))) > 0;
            Indices[I] = A;
            Indices[I+1] = Flip ? C : B;
            Indices[I+2] = Flip ? B : C;
        }
    });
    if (Play)
    {
        if (Data.Adaptive)
            for (int I=0; I<View.VertexCount; ++I)
                if (View.Vertices[I].Layers[1]!=8) ++Data.Features[(View.Vertices[I].Normal[3]>>5)&3];
        // Weld only exact positions before Chaos constructs its duplicate
        // search tree. Keep all render vertices and material seams independent.
        Data.Welded=Data.Adaptive || LaunchCook;
        TMap<FVector3f,int32> Welded;
        if(Data.Welded) Welded.Reserve(View.VertexCount/4);
        Data.Points.Reserve(Data.Welded?View.VertexCount/4:View.VertexCount);
        Data.Faces.Reserve(View.IndexCount);
        TArray<int32> Map;
        Map.Init(INDEX_NONE,View.VertexCount);
        for (int32 I=0; I<View.IndexCount; I+=3)
        {
            if (View.Vertices[Indices[I]].Layers[1]==8) continue;
            for (int J=0; J<3; ++J)
            {
                const uint32 V = Indices[I+J];
                if (Map[V]==INDEX_NONE)
                {
                    const auto& Point=Positions.VertexPosition(V);
                    int32 Index=Data.Points.Num();
                    if(Data.Welded) Index=Welded.FindOrAdd(Point,Index);
                    if(Index==Data.Points.Num()) Data.Points.Add(Point);
                    Map[V]=Index;
                    checkSlow(Data.Points[Index]==Point);
                }
                Data.Faces.Add(Map[V]);
            }
        }
    }
    if(Direct)
    {
        Positions.CleanUp();
        Indices.Empty();
    }
    return Mesh;
}

constexpr const TCHAR* WaterNames[]={TEXT("Original"),TEXT("MI_Water"),TEXT("MI_Water2"),TEXT("MI_Water3"),TEXT("MI_Basin")};
UMaterialInterface* CoveMaterial(int& Index, UMaterialInterface* Original)
{
    if (Index>0 && Index<UE_ARRAY_COUNT(WaterNames))
    {
        const FString Path=FString::Printf(TEXT("/Game/Shader_Water/%s.%s"),WaterNames[Index],WaterNames[Index]);
        if (auto* Loaded=LoadObject<UMaterialInterface>(nullptr,*Path)) return Loaded;
    }
    Index=0;
    return Original;
}

struct FEditSnapshot
{
    SdfTileView Parts[16]{};
    TArray<SdfVertex> Vertices[16];
    TArray<uint32> Indices[16];

    FEditSnapshot(const SdfTileView* Source,uint16 Mask)
    {
        for (int N=0;N<16;++N) if (Mask & (1<<N))
        {
            auto& Part=Parts[N];
            Part=Source[N];
            if (Part.VertexCount) Vertices[N].Append(Part.Vertices,Part.VertexCount);
            if (Part.IndexCount) Indices[N].Append(Part.Indices,Part.IndexCount);
            Part.Vertices=Vertices[N].GetData();
            Part.Indices=Indices[N].GetData();
        }
    }
};

bool InLightWindow(FIntPoint Key,FIntPoint Center)
{
    // One complete tile of lookahead around the 3x3 material atlas.
    return FMath::Abs(Key.X-Center.X)<=2 && FMath::Abs(Key.Y-Center.Y)<=2;
}

TUniquePtr<Cave::Brick> BuildLightBrick(const FSdfRenderData& M,int N)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_CaveBrick);
    auto Brick=MakeUnique<Cave::Brick>();
    const FVector3f Offset((N%4)*16,(N/4)*16,0);
    for(int I=0;I<M.Faces.Num();I+=3)
    {
        float Q[3][3];
        for(int J=0;J<3;++J)
        {
            auto V=M.Points[M.Faces[I+J]]*.01f-Offset;
            Q[J][0]=V.X; Q[J][1]=V.Y; Q[J][2]=V.Z;
        }
        Brick->triangle(Q[0],Q[1],Q[2]);
    }
    return Brick;
}

// No native session calls or UObject access. Forest preparation can write
// the separate tree list while conversion starts independent Chaos jobs.
void ConvertParts(FTile& Output,const SdfTileView* Parts,uint16 Mask,bool Baseline,bool Lumen,bool LaunchCook=false,bool BuildLight=true,bool Simulate=true)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_ConvertTile);
    FTile* Tile=&Output;
    const FIntPoint Key=Tile->Key;
    Tile->CpuStart=FPlatformTime::Seconds();
    ParallelFor(16, [&](int N)
    {
        if (!(Mask & (1<<N))) return;
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_ConvertPart);
        Tile->Mesh[N] = ConvertMesh(Parts[N],true,(Tile->Upload.Mask&(1<<N))!=0,LaunchCook);
        if(Simulate && (!Baseline || LaunchCook)) Tile->Cooks[N]=USdfTileComponent::PrepareCook(Tile->Mesh[N]);
        if(Baseline) return;
        auto& M=*Tile->Mesh[N];
        if(!FParse::Param(FCommandLine::Get(),TEXT("SdfNoGrass")))
            M.Grass=SdfGrass::scatter(Parts[N],Key.X,Key.Y,N);
        if (!FParse::Param(FCommandLine::Get(),TEXT("SdfStandardWater")))
            for (int Page=0;Page<2;++Page)
            {
                auto Pool=FSdfBasin::ForPage(Page);
                if(!Pool.Intersects({Key.X*4+N%4,Key.Y*4+N/4})) continue;
                Pool.Begin();
                Pool.Add(M,FVector(Key.X*6400.,Key.Y*6400.,0));
                M.Crossings[Page]=MoveTemp(Pool.Grid);
            }
        if(M.Faces.Num() && Lumen)
            M.Lumen=MakeShared<FSdfLumen>(M);
        if(BuildLight) M.Light=BuildLightBrick(M,N);
    });
    Tile->CpuEnd=FPlatformTime::Seconds();
}

TSharedPtr<FTile> MakeTile(TSharedPtr<FNativeWorld> Native, FIntPoint Key, uint16 Mask=0xffff,
                          bool FinishTile=true, TFuture<void>* Background=nullptr, uint32 HeldSlots=0, bool LaunchCook=false,bool BuildLight=true,bool Simulate=true,
                          bool Distant=false)
{
    auto Tile = MakeShared<FTile>();
    Tile->Key = Key;
    Tile->Started = FPlatformTime::Seconds();
    // An unfinished device startup can only stall this worker.
    if (!Native->Session) Native->Session = Native->Create(Native->Device.Get());
    const double Prepared=FPlatformTime::Seconds();
    Tile->DeviceMs=(Prepared-Tile->Started)*1000.;
    if (Native->Play && !Native->Initialized)
    {
        if (Native->Prefabs)
        {
            const SdfTree* Library=nullptr;
            int Count=0;
            if (const char* Error=Native->Catalog(Native->Session,&Library,&Count))
            {
                Tile->Error=UTF8_TO_TCHAR(Error);
                return Tile;
            }
            Tile->CatalogMs=(FPlatformTime::Seconds()-Prepared)*1000.;
        }
        SdfCommand Cmd{};
        SdfResult Result{};
        Cmd.Action = Native->Mill ? SdfAction::Watermill : SdfAction::Workshop;
        Cmd.InitialBlocks=Native->InitialBlocks.GetData();
        Cmd.InitialCount=Native->InitialBlocks.Num();
        Native->Initialized = true;
        if (!Native->Baseline && !Native->Edit(Native->Session,&Cmd,&Result))
            UE_LOG(LogTemp, Warning, TEXT("%s"), UTF8_TO_TCHAR(Result.Message));
    }
    SdfTileView View{};
    SdfTileView Parts[16]{};
    {
        // Native call wall time includes scheduling, CUDA and host readback.
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_NativeMesh);
        if(Distant && Mask==0xffff && Native->Horizon)
        {
            // Both basin meshes depend on exact local triangle crossings.
            bool Basin=false;
            for(int Page=0;Page<2;++Page)
            {
                const auto Pool=FSdfBasin::ForPage(Page);
                for(int N=0;N<16;++N) Basin|=Pool.Intersects({Key.X*4+N%4,Key.Y*4+N/4});
            }
            if(!Basin)
            {
                if(const char* Error=Native->Horizon(Native->Session,Key.X,Key.Y,&View))
                {
                    Tile->Error=UTF8_TO_TCHAR(Error);
                    return Tile;
                }
                Tile->Coarse=View.IndexCount>0;
            }
            Tile->Pinned=!Tile->Coarse;
        }
        if (!Tile->Coarse)
        {
            const char* Error = Native->Play
                ? Native->Parts(Native->Session, Key.X, Key.Y, Mask, &View, Parts)
                : Native->Build(Native->Session, Key.X, Key.Y, &View);
            if(Error)
            {
                Tile->Error = UTF8_TO_TCHAR(Error);
                return Tile;
            }
        }
    }
    const double Conversion = FPlatformTime::Seconds();
    Tile->ConversionStart=Conversion;
    Tile->Metrics = View;
    Tile->Metrics.Vertices = nullptr;
    Tile->Metrics.Indices = nullptr;
    if(Tile->Coarse)
    {
        // One raster draw with normal material and directional shadows.
        // The near square supplies Lumen cards, distance fields and BLAS.
        Tile->Mesh[0]=ConvertMesh(View,true,false,true);
    }
    else if (Native->Play)
    {
        if(Native->Transfer && Native->Adapter)
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_Transfer);
            Tile->TransferResult=HeldSlots
                ? Native->TransferEdit(Native->Session,Native->Adapter,Key.X,Key.Y,Parts,Native->Verify,HeldSlots,&Tile->Upload)
                : Native->Transfer(Native->Session,Native->Adapter,Key.X,Key.Y,Parts,Native->Verify,&Tile->Upload);
            Tile->TransferMs=(FPlatformTime::Seconds()-Conversion)*1000.;
            if(Tile->TransferResult)
            {
                UE_LOG(LogTemp,Warning,TEXT("SDF GPU transfer fell back to host (%d)"),Tile->TransferResult);
                // No shared resources for this adapter. Keep the CUDA
                // session for meshing and avoid retrying every partition.
                if(Tile->TransferResult==-2) Native->Adapter=nullptr;
                Tile->Upload={};
            }
        }
        if (Background && int64(View.VertexCount)*sizeof(SdfVertex)+int64(View.IndexCount)*sizeof(uint32)<=32*1024*1024)
        {
            // Only the leading tile needs an owned snapshot. The session
            // reuses every part buffer on the following SdfBuildParts call.
            TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_Snapshot);
            const double CopyStart=FPlatformTime::Seconds();
            auto Snapshot=MakeShared<FEditSnapshot>(Parts,Mask);
            Tile->SnapshotMs=(FPlatformTime::Seconds()-CopyStart)*1000.;
            *Background=Async(EAsyncExecution::TaskGraph,[Tile,Snapshot,Mask,Lumen=Native->Lumen]
            {
                ConvertParts(*Tile,Snapshot->Parts,Mask,false,Lumen);
            });
        }
        else ConvertParts(*Tile,Parts,Mask,Native->Baseline,Native->Lumen,LaunchCook,BuildLight,Simulate);
    }
    else Tile->Mesh[0]=ConvertMesh(View,false);
    if (Native->Prefabs && FinishTile)
    {
        const SdfTree* Trees=nullptr;
        int Count=0;
        if (const char* Error=Native->Populate(Native->Session,Key.X,Key.Y,Native->Baseline?Mask:0xffff,&Trees,&Count))
            Tile->Error=UTF8_TO_TCHAR(Error);
        else Native->Forest.Convert(Trees,Count,Tile->Trees,Native->Lumen && !Native->Baseline);
        if (Native->Baseline) Tile->Visible=Native->Visible(Native->Session,Key.X,Key.Y);
    }
    Tile->Finished=FPlatformTime::Seconds();
    Tile->Converted = (Tile->Finished-Conversion)*1000.;
    return Tile;
}

// One launch job for the packaged game. The module or the first world owns
// its future until completion. No components or materials are created here.
struct FLaunchTile
{
    TSharedPtr<FNativeWorld> Native;
    TFuture<TSharedPtr<FTile>> Job;
    double Dispatch=0;
};
TUniquePtr<FLaunchTile> LaunchTile;

template<typename T>
T* AddComponent(AActor* Actor)
{
    auto* Component = NewObject<T>(Actor);
    Component->SetMobility(EComponentMobility::Movable);
    Actor->AddInstanceComponent(Component);
    Component->RegisterComponent();
    return Component;
}
}

// A staged edit shares the live tile's owner until the atomic swap.
struct FChunkGroup
{
    bool Coarse=false,Pinned=false;
    bool Simulated=false;
    AActor* Owner=nullptr;
    int Visible=0;
    TArray<FTreeSite> Trees;
    USdfTileComponent* Mesh[16]{};
};
static bool TestSceneRequested()
{
    return FParse::Param(FCommandLine::Get(),TEXT("SdfTestScene")) ||
           FParse::Param(FCommandLine::Get(),TEXT("SdfWatermill"));
}

void SdfTerrain::StartLaunchTile(void* Handle,TSharedFuture<int32> Prepared)
{
    if (TestSceneRequested()) return;
    if (GIsEditor || IsRunningCommandlet() || FParse::Param(FCommandLine::Get(),TEXT("SdfNoPrefetch"))) return;
    auto Native=MakeShared<FNativeWorld>(Handle,MoveTemp(Prepared));
    if(!Native->Create || !Native->Parts || !Native->Edit || !Native->Build ||
       !Native->Catalog || !Native->Populate || !Native->Destroy || !Native->Visible) return;
    FString Path;
    Native->Play=!FParse::Value(FCommandLine::Get(),TEXT("SdfBench="),Path);
    Native->Baseline=Native->Play && FParse::Value(FCommandLine::Get(),TEXT("SdfArrival="),Path) && !Path.IsEmpty();
    Native->Prefabs=Native->Play && (Native->Baseline || !FParse::Param(FCommandLine::Get(),TEXT("SdfProcedural")));
    Native->Lumen=!FParse::Param(FCommandLine::Get(),TEXT("SdfRaster"));
    // Both spawn cameras are inside a complete 4x4 tile, including the radius-eight test.
    const FIntPoint Key(Native->Play ? 0 : -1,-5);
    LaunchTile=MakeUnique<FLaunchTile>();
    LaunchTile->Native=Native;
    LaunchTile->Dispatch=FPlatformTime::Seconds();
    // Use spare launch time for the initial collision shapes. Subsequent
    // streaming and edits keep their existing partition scheduling.
    const bool Cook=Native->Prefabs && !FParse::Param(FCommandLine::Get(),TEXT("SdfNoLaunchCook"))
        && !FParse::Param(FCommandLine::Get(),TEXT("SdfStandardCook"));
    LaunchTile->Job=Async(EAsyncExecution::Thread,[Native,Key,Cook]
    {
        return MakeTile(Native,Key,0xffff,true,nullptr,0,Cook);
    });
}

void SdfTerrain::DrainLaunchTile()
{
    if(LaunchTile) LaunchTile->Job.Wait();
    LaunchTile.Reset();
}

struct FRebuild
{
    FIntPoint Key;
    uint16 Mask;
};

using FCompletedTiles=TArray<TSharedPtr<FTile>,TInlineAllocator<2>>;

struct FEditBatch
{
    SdfResult Result{};
    TOptional<TArray<SdfBlock>> Blocks;
    TArray<FRebuild> Dirty;
    FCompletedTiles Tiles;
    double OverlapMs=0;
};

// A single producer owns the session from the command through the last
// transfer. Neither tile is exposed to the game thread until both are done.
FEditBatch RunEdit(const TSharedPtr<FNativeWorld>& Native,SdfCommand Cmd,const FString& File,
                   const FVector& Eye,bool Pipeline,const TArray<FIntPoint>& Keys,const TSet<FIntPoint>& Coarse)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_EditWorker);
    FEditBatch Batch;
    Cmd.File=*File;
    constexpr int Capacity=UE_ARRAY_COUNT(Cmd.TileX);
    for(int Base=0;Base<Keys.Num();Base+=Capacity)
    {
        Cmd.TileCount=FMath::Min(Capacity,Keys.Num()-Base);
        for(int I=0;I<Cmd.TileCount;++I)
        {
            Cmd.TileX[I]=Keys[Base+I].X;
            Cmd.TileZ[I]=Keys[Base+I].Y;
        }
        SdfResult Probe{};
        auto& Result=Base ? Probe : Batch.Result;
        if(!Native->Edit(Native->Session,&Cmd,&Result) ||
           Cmd.Action==SdfAction::PreviewCut || Cmd.Action==SdfAction::PreviewAdd) return Batch;
        if (!Base && Native->Mill && (Cmd.Action==SdfAction::PlacePart || Cmd.Action==SdfAction::MinePart ||
            Cmd.Action==SdfAction::Load || Cmd.Action==SdfAction::Undo || Cmd.Action==SdfAction::Redo))
        {
            const SdfBlock* Blocks=nullptr;
            const int Count=Native->GetBlocks(Native->Session,&Blocks);
            if (Count>=0)
            {
                Batch.Blocks.Emplace();
                if (Count) Batch.Blocks->Append(Blocks,Count);
            }
        }
        for(int I=0;I<Cmd.TileCount;++I)
            if(Result.Chunks[I])
            {
                const auto Key=Keys[Base+I];
                // A distant undo can touch one partition of a combined draw.
                // Replace the whole draw so the other fifteen stay visible.
                Batch.Dirty.Add({Key,Coarse.Contains(Key) ? uint16(0xffff) : Result.Chunks[I]});
            }
        // Apply the action once. Further batches only read invalidation masks.
        Cmd.Action=SdfAction::QueryDirty;
    }
    // Larger loads and serial-worker runs use incremental dispatch.
    auto& Jobs=Batch.Dirty;
    const int Count=Jobs.Num();
    if (!Count || Count>2 || !Pipeline || !Native->BatchEdits || (Native->Transfer && !Native->TransferEdit))
        return Batch;
    auto Dist=[&Eye](FIntPoint K){return FVector::DistSquared2D(Eye,FVector((K.X+.5)*6400.,(K.Y+.5)*6400.,0));};
    if (Count==2 && Dist(Jobs[1].Key)<Dist(Jobs[0].Key)) Swap(Jobs[0],Jobs[1]);

    TFuture<void> Convert;
    auto First=MakeTile(Native,Jobs[0].Key,Jobs[0].Mask,true,Count==2 ? &Convert : nullptr);
    Batch.Tiles.Add(First);
    if (Count==2 && First->Error.IsEmpty())
    {
        const uint32 Held=First->Upload.Mask ? 1u<<First->Upload.Slot : 0;
        Batch.Tiles.Add(MakeTile(Native,Jobs[1].Key,Jobs[1].Mask,true,nullptr,Held));
    }
    if (Convert.IsValid())
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_JoinConvert);
        Convert.Wait(); // Producer only. Chaos jobs can still be running.
        First->Finished=FMath::Max(First->Finished,First->CpuEnd);
        First->Converted=(First->Finished-First->ConversionStart)*1000.;
        if (Batch.Tiles.Num()==2)
        {
            const auto& Second=*Batch.Tiles[1];
            Batch.OverlapMs=1000.*FMath::Max(0.,FMath::Min(First->CpuEnd,Second.ConversionStart)
                                           -FMath::Max(First->CpuStart,Second.Started));
        }
    }
    return Batch;
}

#include "HorizonQueue.inl"

struct FStreamState
{
    FWatermill Mill;
    FHillsideLight Lighting;
    FForestScene Forest;
    FGrassScene Grass;
    TArray<double> GrassFrameTimes,GrassGpuTimes;
    int GrassBefore=0;
    double Arrival=0;
    UTexture2D* Water=nullptr;
    FSdfBasin Pools[2]={FSdfBasin::ForPage(0),FSdfBasin::ForPage(1)};
    void Changed(FIntPoint Tile,int N)
    {
        if(Water) for(auto& Pool:Pools)
            Pool.Dirty|=Pool.Intersects({Tile.X*4+N%4,Tile.Y*4+N/4});
    }
    void RefreshWater();
    void SetWater(UMaterialInterface* Terrain);
    int WaterIndex=4;
    bool WaterProbe=false;
    int OriginalWet=0,EditedWet=0;
    int WaterFrame=0;
    double LastWaterFrame=0;
    FString WaterFrames=TEXT("block,visible,ms\n");
    FString WaterRows=TEXT("view,coveCells,bridgeCells,underwater,focusCm,photo,frameMs\n");
    void CaptureWater(APlayerController* PC,float Dt);
    int Pack=2;
    void ApplyPack(UMaterialInstanceDynamic* Surface,int Index)
    {
        Surface->SetScalarParameterValue(TEXT("Pack"),Index);
        if(Lighting.Foliage) Lighting.Foliage->SetScalarParameterValue(TEXT("Pack"),Index);
        if(Lighting.Distant) Lighting.Distant->SetScalarParameterValue(TEXT("Pack"),Index);
    }
    int TreeCount=0,InitialDamage=0;
    uint64 OriginalTreeField=0;
    bool TreeProbe=false;
    TFuture<FEditBatch> Editing;
    bool Pipeline=FPlatformMisc::GetEnvironmentVariable(TEXT("SDF_EDIT_PIPELINE"))!=TEXT("0");
    int32 Chained=0;
    double OverlapMs=0,SnapshotMs=0;
    TArray<SdfCommand> Commands;
    TArray<FRebuild> Rebuild;
    double MeshMs=0, AdaptiveMs=0, KernelMs=0, ConvertMs=0, CookStart=0;
    int32 Chunks=0,RenderVerts=0,CollisionVerts=0,Faces=0;
    FString TraceRows=TEXT("action,tiles,chunks,mesh_ms,adaptive_ms,kernel_ms,convert_ms,cook_window_ms,total_ms,longest_cook_ms,swap_ms,render_vertices,collision_vertices,collision_faces,worker_cooks,worker_max_ms,water_ms,chained_tiles,overlap_ms,snapshot_ms\n");
    SdfAction Action{};
    TMap<FIntPoint, FChunkGroup> Staged;
    FString Save, Test, Views, ArrivalDir, LightTest, PipelineStats;
    FGraphEventArray LaunchPSOs;
    int PendingPSOs() const
    {
        int Count=0;
        for(const auto& Job:LaunchPSOs) if(Job && !Job->IsComplete()) ++Count;
        return Count;
    }
    int PendingAtPublish=0;
    TSharedPtr<struct FWorkshopJourney> Journey;
    TSharedPtr<struct FStreamAudit> Audit;
    TSharedPtr<struct FMotionAudit> Motion;
    TSharedPtr<struct FFlightBench> Flight;
    FString LightFrames=TEXT("step,ms\n");
    int Target=9, Radius=1, Visible=0, Queued=0;
    FHorizonQueue Frontier;
    int Detail=1,CoarseTiles=0,Upgrades=0,Downgrades=0;
    bool DistanceControl=false;
    bool Retiring=false;
    double NextBudgetCheck=0;
    FString DistanceLimit;
    FString DistanceCapture;
    FString DistanceRows=TEXT("elapsed_ms,frame_ms,radius,target_tiles,resident_tiles,ready,process_mib,trees,process_commit_mib,free_commit_mib,gpu_used_mib,gpu_budget_mib\n");
    int DistanceSteady=0;
    int DistanceProbe=-1;
    double DistancePrevious=0;
    struct FSample { int Count; FRenderCommandFence Fence; double Ms=0; };
    TArray<TUniquePtr<FSample>> Samples;
    double PreviousTick=0, WorstMs=0;
    FString Frames=TEXT("tick_ms,visible_sources,instances,variants\n");
    uint16 Mask(FIntPoint Key) const
    {
        if (ArrivalDir.IsEmpty()) return 0xffff;
        uint16 Bits=0;
        for (int N=0;N<16;++N)
        {
            const int X=Key.X*4+N%4-1, Z=Key.Y*4+N/4+19;
            if (X*X+Z*Z<=64) Bits|=1<<N;
        }
        return Bits;
    }
    int Capture=0, Settle=0;
    int32 PreviewPending = 0;
    double NextPreview = 0;
    double LandingStart = 0, WalkStart = 0;
    bool Landed = false, Checks = true;
    double OtherSide=0, Mined=0, OriginalWall=0;
    int CutChunks=0;
    int32 Step = 0, Before = 0;
    TSharedPtr<struct FWindowBench> Window;
    TSharedPtr<struct FRouteBench> Route;
    bool Replay=false;
    bool VisibilityProbe=false;
    int32 ProbeFrame=0;
    int32 EditFPS=128;
    int32 AppliedFPS=0;
    double LastFrame=0,NextMemorySample=0;
    uint64 WorkingMiB=0;
    double FrameCookSubmit=0, FrameSwap=0, FrameWater=0;
    FString PlayFrames=TEXT("step,elapsed_ms,frame_ms,gpu_ms,live_tiles,staged,queue,working_mib,cook_submit_ms,swap_ms,water_ms,pacing_target_us,pacing_rounds,pacing_requested_us,edit_limit_fps\n");
    FString Presented=TEXT("step,collision_ms,fence_ms\n");
    struct FPresentation
    {
        FRenderCommandFence Fence;
        int Step;
        double Dispatch,Collision;
        bool Started=false;
    };
    TArray<TUniquePtr<FPresentation>> PendingPresentation;
    // The launch job may still be creating Native->Session. Only publish
    // after the first completed tile hands the session to the game thread.
    SdfSession* FeedbackSession=nullptr;
    void RecordFrame(float GpuMs,const SdfPacingStats& Pacing)
    {
        const double Now=FPlatformTime::Seconds();
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_FrameSample);
        for(int I=PendingPresentation.Num()-1;I>=0;--I)
        {
            auto& P=*PendingPresentation[I];
            if(!P.Started)
            {
                // Start on the tick following publication, after the scene update.
                P.Fence.BeginFence(FRenderCommandFence::ESyncDepth::Swapchain);
                P.Started=true;
            }
            else if(P.Fence.IsFenceComplete())
            {
                TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("Sdf_Present_%d"),P.Step));
                Presented+=FString::Printf(TEXT("%d,%.3f,%.3f\n"),P.Step,P.Collision,(Now-P.Dispatch)*1000.);
                PendingPresentation.RemoveAt(I);
            }
        }
        if(Now>=NextMemorySample)
        {
            WorkingMiB=FPlatformMemory::GetStats().UsedPhysical>>20;
            NextMemorySample=Now+.25;
        }
        if(LastFrame)
            PlayFrames+=FString::Printf(TEXT("%d,%.3f,%.3f,%.3f,%d,%d,%d,%llu,%.4f,%.4f,%.4f,%u,%u,%u,%d\n"),Step,
                (Now-Start)*1000.,(Now-LastFrame)*1000.,GpuMs,
                Tiles.Num(),Staged.Num(),Commands.Num()+Rebuild.Num()+int(Editing.IsValid())+int(Pending.IsValid())+int(Neighbor.IsValid()),
                WorkingMiB,FrameCookSubmit,FrameSwap,FrameWater,Pacing.TargetUs,Pacing.Rounds,Pacing.RequestedUs,AppliedFPS);
        AppliedFPS=0;
        FrameCookSubmit=FrameSwap=FrameWater=0;
        LastFrame=Now;
    }
    double Heights[4]{}, NextMine = 0, EditStart = 0;
    TSharedPtr<FNativeWorld> Native;
    // A single producer can build the next neighbor while the game thread
    // picks up the first. Pending always owns the head of the queue.
    TFuture<TSharedPtr<FTile>> Pending,Neighbor;
    const bool ReadAhead=!FParse::Param(FCommandLine::Get(),TEXT("SdfSingleTile"));
    TMap<FIntPoint, FChunkGroup> Tiles;
    TMap<FIntPoint,double> Promotions;
    TSet<FIntPoint> Releases;
    double MaxPromotionMs=0;
    int Promoted=0,Released=0,SourceColumns=0;
    bool LocalPhysics() const { return DistanceControl && Radius>3; }
    void SchedulePhysics(FIntPoint Key,FChunkGroup& Group,FIntPoint Center);
    bool PumpPhysics(FIntPoint Center);
    float FocusDistance(const FVector& Start,const FVector& Direction,float MaxDistance) const;
    struct FLightTile
    {
        TSharedPtr<FSdfRenderData> Data[16];
        TUniquePtr<Cave::Brick> Bricks[16];
    };
    TMap<FIntPoint,TFuture<TSharedPtr<FLightTile>>> LightJobs;
    int PeakBricks=0;
    double Start = FPlatformTime::Seconds();
    double Dispatched = 0;
    FString StartupDir;
    bool Prefetched=false,SubmittedTransfers=false;
    FString TransferDir;
    FString TransferRows=TEXT("tile_x,tile_z,status,mask,generated_mask,slot,fence,bytes,source_bytes,host_mesh_bytes,validation_bytes,transfer_ms,conversion_ms,adaptive_workers,generated_chunks,source_ms\n");
    bool Trace = false;
    bool Failed = false;
};

#include "TerrainSimulation.inl"
#include "WorkshopJourney.inl"
#include "StreamAudit.inl"
#include "MotionAudit.inl"
#include "FlightBench.inl"
#include "WindowBench.inl"
#include "RouteBench.inl"

void FStreamState::SetWater(UMaterialInterface* Terrain)
{
    auto* Mat=CoveMaterial(WaterIndex,Terrain);
    if(WaterProbe) Checks &= WaterIndex==4;
    for(auto& Pool:Pools) Pool.Mesh->SetMaterial(0,Mat);
}

void FStreamState::RefreshWater()
{
    if(!Water) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_RefreshWater);
    for(int Page=0;Page<2;Page++)
    {
        auto& Pool=Pools[Page];
        if(!Pool.Dirty) continue;
        Pool.Begin();
        auto Original=FSdfBasin::ForPage(Page);
        if(FParse::Param(FCommandLine::Get(),TEXT("SdfCheckCook"))) Original.Begin();
        for(const auto& Pair:Tiles) for(int N=0;N<16;N++)
        {
            auto* Part=Pair.Value.Mesh[N];
            if(Part && Pool.Intersects({Pair.Key.X*4+N%4,Pair.Key.Y*4+N/4}))
            {
                const auto& Cached=Part->Data->Crossings[Page];
                if(Cached) Pool.Grid->merge(*Cached);
                else Pool.Add(*Part->Data,Part->GetComponentLocation());
                if(Original.Grid) Original.Add(*Part->Data,Part->GetComponentLocation());
            }
        }
        if(Original.Grid && (Original.Grid->cells!=Pool.Grid->cells || Original.Grid->rim!=Pool.Grid->rim ||
           Original.Grid->floorHit!=Pool.Grid->floorHit || Original.Grid->open!=Pool.Grid->open))
        {
            UE_LOG(LogTemp,Error,TEXT("Water crossing mismatch on page %d"),Page);
            Failed=true;
        }
        // Streaming boundaries stay closed until the neighbouring terrain arrives.
        if(Pool.Grid->open)
        {
            for(int Y=0;Y<Pool.Height;Y++) for(int X=0;X<Pool.Width;X++)
            {
                FIntPoint Key(FMath::FloorToInt((Pool.Origin.X+(X+.5)*Pool.Cell)/6400.),
                              FMath::FloorToInt((Pool.Origin.Y+(Y+.5)*Pool.Cell)/6400.));
                if(!Tiles.Contains(Key)) Pool.Grid->exclude(X,Y);
            }
        }
        auto* Mask=new uint8[128*128]{};
        TArray<SdfVertex> V;
        TArray<uint32> Indices;
        Pool.Finish(V,Indices,Mask);
        auto* Region=new FUpdateTextureRegion2D(0,128*Page,0,0,128,128);
        Water->UpdateTextureRegions(0,1,Region,128,1,Mask,
            [](uint8* Bytes,const FUpdateTextureRegion2D* R){ delete[] Bytes; delete R; });
        auto* C=Pool.Mesh;
        if(C->IsRegistered()) C->UnregisterComponent();
        C->Data.Reset();
        if(!V.IsEmpty())
        {
            SdfTileView View{};
            View.Vertices=V.GetData(); View.VertexCount=V.Num();
            View.Indices=Indices.GetData(); View.IndexCount=Indices.Num();
            C->Data=ConvertMesh(View,false);
            C->RegisterComponent();
        }
        UE_LOG(LogTemp,Display,TEXT("Basin %d wet cells %d triangles %d"),Page,Pool.Grid->surface,Indices.Num()/3);
    }
}

void FStreamState::CaptureWater(APlayerController* PC,float Dt)
{
    using A=SdfAction;
    // Use the same queued commands and streaming path as the editor tools.
    const TCHAR* Names[]={TEXT("Bridge"),TEXT("Cove"),TEXT("Ripples"),TEXT("Dusk"),TEXT("DuskLater"),
        TEXT("Below"),TEXT("Bank"),TEXT("Cut"),TEXT("Undo"),TEXT("Reload"),TEXT("Photo"),TEXT("Return")};
    if(Step==UE_ARRAY_COUNT(Names))
    {
        FFileHelper::SaveStringToFile(WaterRows,*(Views/TEXT("basins.csv")));
        FFileHelper::SaveStringToFile(Checks?TEXT("pass"):TEXT("fail"),*(Views/TEXT("result.txt")));
        FPlatformMisc::RequestExit(false);
        return;
    }
    if(Settle++==0)
    {
        auto Pose=[&](FVector Eye,FVector Target)
        {
            PC->GetPawn()->SetActorLocation(Eye*100.-FVector(0,0,PC->GetPawn()->BaseEyeHeight));
            PC->SetControlRotation((Target-Eye).Rotation());
        };
        switch(Step)
        {
        case 0: Pose({-3,-316,51.2},{-5.5,-324.8,49}); break;
        case 1: Pose({-40,-217,47.6},{-43,-224,42.9}); break;
        case 3: Lighting.Hour=17.5f; break;
        case 5: Lighting.Hour=12; Pose({-43,-223,41.9},{-44,-227,42.2}); break;
        case 6: Pose({-43,-222,46},{-43,-217.7,42.4}); break;
        case 7: Commands.Add(SdfCommand{A::Cut,{-43,42.4f,-223},{0,0,1},nullptr,0,{},{}}); break;
        case 8: Commands.Add(SdfCommand{A::Save}); Commands.Add(SdfCommand{A::Undo}); break;
        case 9: Commands.Add(SdfCommand{A::Load}); break;
        case 10: Lighting.SetPhoto(true); Lighting.Goal=240; break;
        case 11: Lighting.SetPhoto(false); break;
        }
        return;
    }
    // Uncapped ABBA sequence at a fixed camera. Drop the first 60 frames
    // after each visibility change and keep both terrain and wet shading live.
    if(Step==2 && WaterFrame<960 && FParse::Param(FCommandLine::Get(),TEXT("SdfWaterTiming")))
    {
        const int Block=WaterFrame/240;
        const bool DrawWater=Block==0 || Block==3;
        if(WaterFrame%240==0) Pools[0].Mesh->SetVisibility(DrawWater);
        const double Now=FPlatformTime::Seconds();
        if(WaterFrame%240>=60)
            WaterFrames+=FString::Printf(TEXT("%d,%d,%.4f\n"),Block,int(DrawWater),(Now-LastWaterFrame)*1000);
        LastWaterFrame=Now;
        if(++WaterFrame==960) FFileHelper::SaveStringToFile(WaterFrames,*(Views/TEXT("waterFrames.csv")));
        return;
    }
    if(Settle<100 || (Step==10 && Settle<600 && FMath::Abs(Lighting.Focus-240)>4)) return;
    const int Wet=Pools[0].Grid->surface,Bridge=Pools[1].Grid->surface;
    Checks &= (Step==0?Bridge>100:Wet>100) && Lighting.Underwater==(Step==5);
    if(Step==6) OriginalWet=Wet;
    if(Step==7) { EditedWet=Wet; Checks &= Wet>OriginalWet+4; }
    if(Step==8) Checks &= FMath::Abs(Wet-OriginalWet)<=4;
    if(Step==9) Checks &= FMath::Abs(Wet-EditedWet)<=4;
    if(Step==10) Checks &= Lighting.Photo && FMath::Abs(Lighting.Focus-240)<5;
    if(Step==11) Checks &= !Lighting.Photo && Lighting.Paused;
    WaterRows+=FString::Printf(TEXT("%s,%d,%d,%d,%.2f,%d,%.3f\n"),Names[Step],Wet,Bridge,
        int(Lighting.Underwater),Lighting.Focus,int(Lighting.Photo),Dt*1000);
    FScreenshotRequest::RequestScreenshot(Views/(FString(Names[Step])+TEXT(".png")),false,false);
    ++Step;
    Settle=0;
}

TStatId UTerrainStream::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(UTerrainStream, STATGROUP_Tickables);
}

FString UTerrainStream::Inspector() const
{
    if (!State) return {};
    int Counts[4]{}, Adaptive=0, Resident=0;
    for (const auto& Group : State->Tiles)
        for (const auto* Mesh : Group.Value.Mesh)
            if (Mesh)
            {
                ++Resident;
                Adaptive+=Mesh->Data->Adaptive;
                for (int I=0; I<4; ++I) Counts[I]+=Mesh->Data->Features[I];
            }
    return FString::Printf(TEXT("View %d    Detail %d    %d / %d tiles    %d distant\n"),State->Radius,State->Detail,State->Tiles.Num(),State->Target,State->CoarseTiles)+
        FString::Printf(TEXT("%d trees    %d batches    %d damaged\n%d meshes    %d adaptive    %d pending    %d cooking / staged\nSmooth %d    Crease %d    Corner %d    Seam %d\nLast edit    %d chunks    %.1f ms"),
        State->Forest.Sites.Num(),State->Forest.Batches.Num(),State->Forest.DamagedCount(),Resident,Adaptive,State->Commands.Num()+State->Rebuild.Num()+int(State->Pending.IsValid())+int(State->Neighbor.IsValid())+int(State->Editing.IsValid()),
        State->Chunks,Counts[0],Counts[1],Counts[2],Counts[3],LastChunks,LastEditMs)+
        FString::Printf(TEXT("\n%d grass clumps    %d patches"),State->Grass.Instances(),State->Grass.Patches.Num());
}

// Sample at the engine's frame boundary. Keep the user's lower limit and
// release our budget before conversion, Chaos cooking and scene publication.
float UTerrainStream::EditTickRate(float ExistingRate) const
{
    if (!State || !State->EditFPS || !State->EditStart || !State->FeedbackSession ||
        !State->Native->TryLimitFrame || (ExistingRate>0 && ExistingRate<=State->EditFPS))
        return ExistingRate;
    using A=SdfAction;
    if (State->Action==A::Undo || State->Action==A::Redo || State->Action==A::Load ||
        !State->Native->TryLimitFrame(State->FeedbackSession))
        return ExistingRate;
    State->AppliedFPS=State->EditFPS;
    return float(State->EditFPS);
}

bool UTerrainStream::Ready() const
{
    return State && !State->Frontier.Count && State->Promotions.IsEmpty() && State->Releases.IsEmpty()
        && !State->Retiring && State->Tiles.Num() == State->Target && !State->Pending.IsValid() && !State->Editing.IsValid()
        && State->LightJobs.IsEmpty() && State->Rebuild.IsEmpty() && State->Staged.IsEmpty() && State->Commands.IsEmpty();
}

void UTerrainStream::Deinitialize()
{
    if (State && State->Pending.IsValid())
    {
        const double Start = FPlatformTime::Seconds();
        State->Pending.Wait();
        if(State->Neighbor.IsValid()) State->Neighbor.Wait();
        UE_LOG(LogTemp, Display, TEXT("Terrain teardown waited %.2f ms"), (FPlatformTime::Seconds()-Start)*1000.);
    }
    if (State && State->Editing.IsValid()) State->Editing.Wait();
    if(State)
    {
        for(auto& Job:State->LightJobs) Job.Value.Wait();
        if(!State->DistanceCapture.IsEmpty())
            UE_LOG(LogTemp,Display,TEXT("Terrain light peak %d bricks, RT evicted %llu resumed %llu pending %llu"),
                State->PeakBricks,SdfEvictedMeshes.load(),SdfResumedMeshes.load(),SdfPendingBuilds.load());
    }
    if(State && State->Lighting.Photo) State->Lighting.SetPhoto(false);
    if(State && State->SubmittedTransfers)
    {
        // Retire queued RHI work before the native session releases its imports.
        FlushRenderingCommands();
    }
    if(State && !State->TransferDir.IsEmpty())
        FFileHelper::SaveStringToFile(State->TransferRows,*(State->TransferDir/TEXT("transfer.csv")));
    if(State && State->Audit && State->Audit->Draining)
    {
        auto& Audit=*State->Audit;
        Audit.Note(FString::Printf(TEXT("drained worker=%d queued=%d stale=%d evicted=%d urgent=%d dispatched=%d"),
            int(State->Editing.IsValid()),State->Commands.Num(),Audit.Stale,Audit.Evicted,Audit.Priority,Audit.Dispatched));
        if(!State->Editing.IsValid() || State->Commands.Num()!=1) Audit.Fail(TEXT("one completed worker and one undispatched command"));
        FFileHelper::SaveStringToFile(Audit.Events,*(Audit.Dir/TEXT("events.csv")));
        FFileHelper::SaveStringToFile(State->TraceRows,*(Audit.Dir/TEXT("edits.csv")));
        if(!Audit.Failed) FFileHelper::SaveStringToFile(Audit.Log+TEXT("PASS\n"),*(Audit.Dir/TEXT("result.txt")));
    }
    if(State) State->Grass.Clear();
    State.Reset();
    Super::Deinitialize();
}

void UTerrainStream::Tick(float DeltaSeconds)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_Tick);
    UWorld* World = GetWorld();
    auto* PC = World->GetFirstPlayerController();
    if (!PC || !PC->GetPawn() || FParse::Param(FCommandLine::Get(), TEXT("SdfEmpty"))) return;
    if (!State)
    {
        State = MakeShared<FStreamState>();
        // Set the depth before the first terrain view. An extra buffered
        // result can predate a camera cut even on the frame after the cut.
        int32 QueryFrames=0;
        if (FParse::Value(FCommandLine::Get(),TEXT("SdfOcclusionFrames="),QueryFrames) &&
            (QueryFrames==1 || QueryFrames==2))
        {
            auto& Console=IConsoleManager::Get();
            auto* Depth=Console.FindConsoleVariable(TEXT("r.NumBufferedOcclusionQueries"));
            auto* Reset=Console.FindConsoleVariable(TEXT("r.Occlusion.ResetHoldsBufferedFrames"));
            if (Depth && Reset)
            {
                Reset->Set(QueryFrames==2 ? 1 : 0,ECVF_SetByCode);
                Depth->Set(QueryFrames,ECVF_SetByCode);
            }
        }
        int32 Limit;
        if (LexTryParseString(Limit,*FPlatformMisc::GetEnvironmentVariable(TEXT("SDF_EDIT_FPS"))))
            State->EditFPS=Limit==0 ? 0 : FMath::Clamp(Limit,120,240);
        if(FParse::Param(FCommandLine::Get(),TEXT("SdfRaster")))
        {
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.DynamicGlobalIlluminationMethod"))->Set(0,ECVF_SetByCode);
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.ReflectionMethod"))->Set(2,ECVF_SetByCode);
        }
        if(!SdfHardwareLumen())
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.HardwareRayTracing"))->Set(0,ECVF_SetByCode);
        UE_LOG(LogTemp,Display,TEXT("SDF lighting mode %s"),FParse::Param(FCommandLine::Get(),TEXT("SdfRaster"))
            ? TEXT("Raster") : SdfHardwareLumen() ? TEXT("Hardware") : TEXT("Software"));
        State->Native = MakeShared<FNativeWorld>(SdfTerrain::LibraryHandle(),SdfTerrain::PreparedDevice());
        State->Native->Lumen=!FParse::Param(FCommandLine::Get(),TEXT("SdfRaster"));
        Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Terrain/M_Terrain.M_Terrain"));
        if (!Material || !State->Native->Catalog || !State->Native->Populate || !State->Native->Parts || !State->Native->Edit || !State->Native->Create || !State->Native->Build || !State->Native->Destroy)
        {
            UE_LOG(LogTemp, Error, TEXT("Terrain material or native library unavailable"));
            State->Failed = true;
            return;
        }
        PC->GetPawn()->SetActorLocation(FVector(-800,-30600,7400));
        PC->SetControlRotation(FRotator(-13,-97,0));
        PC->FOV(72.f);
        FString BenchmarkPath;
        if (FParse::Value(FCommandLine::Get(), TEXT("SdfBench="), BenchmarkPath))
        {
            State->Trace = true;
            PC->SetIgnoreLookInput(true);
            PC->SetIgnoreMoveInput(true);
        }
        else
        {
            Interactive = State->Native->Play = true;
            State->Native->Prefabs=!FParse::Param(FCommandLine::Get(),TEXT("SdfProcedural"));
            const FString Level=UWorld::RemovePIEPrefix(World->GetOutermost()->GetName());
            State->Native->Mill=State->Native->Prefabs &&
                (Level==TEXT("/Game/Maps/test_scene") ||
                 (Level!=TEXT("/Game/Maps/Workshop") && TestSceneRequested()));
            // Procedural chunks contain both surfaces in the same index buffer.
            // In prefab worlds only the tree batches need an opacity mask.
            const bool Split=State->Native->Prefabs && !FParse::Param(FCommandLine::Get(),TEXT("SdfSharedMaterial"));
            auto* Landscape=LoadObject<UMaterialInterface>(nullptr,Split && State->Native->Mill ?
                TEXT("/Game/Terrain/M_MillTerrain.M_MillTerrain") : Split ?
                TEXT("/Game/Terrain/M_SolidTerrain.M_SolidTerrain") : TEXT("/Game/Terrain/M_Landscape.M_Landscape"));
            if (!Landscape) { State->Failed=true; return; }
            Material=UMaterialInstanceDynamic::Create(Landscape,this);
            if(Split)
            {
                auto* Leaves=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Terrain/M_TreePrefab.M_TreePrefab"));
                if(!Leaves) { State->Failed=true; return; }
                PrefabMaterial=UMaterialInstanceDynamic::Create(Leaves,this);
                State->Lighting.Foliage=PrefabMaterial;
            }
            State->PipelineStats=SdfTerrain::TakePipelineStats(State->Start,State->LaunchPSOs);
            int32 FrameLimit=0;
            if (World->WorldType==EWorldType::Game && GEngine &&
                FParse::Value(FCommandLine::Get(),TEXT("SdfMaxFPS="),FrameLimit) && FrameLimit>0)
                GEngine->SetMaxFPS(float(FrameLimit));
            UE_LOG(LogTemp,Display,TEXT("SDF level %s, scene %s"),*Level,
                State->Native->Mill ? TEXT("test_scene") : TEXT("Workshop"));
            if (State->Native->Mill) SdfViews::Apply(PC,MillView);
            else SdfViews::Apply(PC,0);
            FParse::Value(FCommandLine::Get(),TEXT("SdfViews="),State->Views);
            if (FParse::Value(FCommandLine::Get(),TEXT("SdfArrival="),State->ArrivalDir) && !State->ArrivalDir.IsEmpty())
            {
                if (!State->Native->Visible) { State->Failed=true; return; }
                State->Native->Baseline=State->Native->Prefabs=true;
                State->Radius=2;
                State->Target=0;
                for (int X=-2;X<=2;++X) for (int Z=-7;Z<=-3;++Z)
                    State->Target+=State->Mask({X,Z})!=0;
                PC->GetPawn()->SetActorLocation(FVector(2050,-29050,5340-PC->GetPawn()->BaseEyeHeight));
                PC->SetControlRotation(FVector(-4.5,-8,-1.6).Rotation());
                // This preset specifies a horizontal angle for a 16:9 frame.
                // Avoid a second conversion from the pawn's default aspect.
                PC->GetLocalPlayer()->AspectRatioAxisConstraint=AspectRatio_MaintainXFOV;
                PC->FOV(2*FMath::RadiansToDegrees(FMath::Atan(FMath::Tan(FMath::DegreesToRadians(35.f))*16.f/9.f)));
                PC->SetIgnoreLookInput(true);
                PC->SetIgnoreMoveInput(true);
                HideHud=true;
                IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"))->Set(1,ECVF_SetByCode);
            }
            if (!State->Views.IsEmpty())
            {
                PC->SetIgnoreLookInput(true);
                PC->SetIgnoreMoveInput(true);
                HideHud=true;
            }
            FParse::Value(FCommandLine::Get(), TEXT("SdfEditTest="), State->Test);
            FParse::Value(FCommandLine::Get(),TEXT("SdfLightTest="),State->LightTest);
            State->Replay=State->Native->Prefabs && !State->Test.IsEmpty() && FParse::Param(FCommandLine::Get(),TEXT("SdfReplay"));
            if(State->Replay)
            {
                State->VisibilityProbe=FParse::Param(FCommandLine::Get(),TEXT("SdfVisibilityProbe"));
                if(State->VisibilityProbe)
                {
                    // Screenshot runs are separate from the timed replay.
                    auto& Console=IConsoleManager::Get();
                    Console.FindConsoleVariable(TEXT("r.MotionBlurQuality"))->Set(0,ECVF_SetByCode);
                    Console.FindConsoleVariable(TEXT("r.AntiAliasingMethod"))->Set(0,ECVF_SetByCode);
                    if(FParse::Param(FCommandLine::Get(),TEXT("SdfNoQueries")))
                        Console.FindConsoleVariable(TEXT("r.AllowOcclusionQueries"))->Set(0,ECVF_SetByCode);
                }
                State->Radius=0;
                State->Target=1;
                HideHud=true;
                PC->SetIgnoreLookInput(true);
            }
            State->TreeProbe=State->Native->Prefabs && FParse::Param(FCommandLine::Get(),TEXT("SdfTreeProbe"));
            if(!State->LightTest.IsEmpty())
            {
                HideHud=true;
                PC->SetIgnoreLookInput(true);
                PC->SetIgnoreMoveInput(true);
            }
            State->WaterProbe=State->Native->Prefabs && !State->Views.IsEmpty() &&
                FParse::Param(FCommandLine::Get(),TEXT("SdfWaterProbe"));
            const FString Dir = State->WaterProbe ? State->Views : !State->LightTest.IsEmpty()?State->LightTest:State->Test.IsEmpty() ? FPaths::ProjectSavedDir()/TEXT("SaveGames/Hillside") : State->Test;
            IFileManager::Get().MakeDirectory(*Dir,true);
            State->Save = FPaths::ConvertRelativePathToFull(Dir/(State->Native->Prefabs ? TEXT("forest-v4.sdf") : TEXT("world-v3.sdf")));
            if (State->Native->Mill) State->Save=FPaths::ConvertRelativePathToFull(Dir/TEXT("hill-castle-v2.sdf"));
        }
        const bool Motion=FParse::Param(FCommandLine::Get(),TEXT("SdfMotion"));
        const bool Match=Motion && FParse::Param(FCommandLine::Get(),TEXT("SdfMatch"));
        FString WindowScene;
        const bool Window=FParse::Value(FCommandLine::Get(),TEXT("SdfWindow="),WindowScene);
        if(Window || FParse::Param(FCommandLine::Get(),TEXT("SdfRoute")))
        {
            if(State->Test.IsEmpty() || State->Replay || State->Native->Baseline ||
               !State->Views.IsEmpty() || !State->LightTest.IsEmpty() ||
               State->Native->Prefabs==Window)
            {
                FPlatformMisc::RequestExitWithStatus(false,1);
                return;
            }
            HideHud=true;
            PC->SetIgnoreLookInput(true);
            PC->SetIgnoreMoveInput(true);
            PC->GetLocalPlayer()->AspectRatioAxisConstraint=AspectRatio_MaintainXFOV;
            if(Window) State->Window=MakeShared<FWindowBench>();
            else
            {
                State->Route=MakeShared<FRouteBench>();
                FParse::Value(FCommandLine::Get(),TEXT("SdfLoops="),State->Route->Loops);
                State->Route->Loops=FMath::Clamp(State->Route->Loops,1,20);
                PC->FOV(2*FMath::RadiansToDegrees(FMath::Atan(FMath::Tan(FMath::DegreesToRadians(35.f))*16.f/9.f)));
            }
            if(!State->Native->Lumen)
                IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"))->Set(0,ECVF_SetByCode);
        }
        else if(Motion || FParse::Param(FCommandLine::Get(),TEXT("SdfStress")))
        {
            if(State->Test.IsEmpty() || !State->Native->Prefabs || State->Native->Baseline ||
                State->Replay || !State->Views.IsEmpty() || !State->LightTest.IsEmpty() ||
                FPaths::FileExists(State->Save)!=Match)
            {
                FPlatformMisc::RequestExitWithStatus(false,1);
                return;
            }
            if(Motion)
            {
                State->Motion=MakeShared<FMotionAudit>();
                State->Journey=State->Motion;
                State->Motion->PassOnly=FParse::Param(FCommandLine::Get(),TEXT("SdfPass"));
                State->Motion->Match=Match;
                if(!Match)
                {
                    auto& Console=IConsoleManager::Get();
                    Console.FindConsoleVariable(TEXT("r.MotionBlurQuality"))->Set(0,ECVF_SetByCode);
                    Console.FindConsoleVariable(TEXT("r.AntiAliasingMethod"))->Set(0,ECVF_SetByCode);
                    if(FParse::Param(FCommandLine::Get(),TEXT("SdfNoQueries")))
                        Console.FindConsoleVariable(TEXT("r.AllowOcclusionQueries"))->Set(0,ECVF_SetByCode);
                }
            }
            else
            {
                State->Audit=MakeShared<FStreamAudit>();
                State->Journey=State->Audit;
            }
            State->Journey->Dir=State->Test;
            State->Lighting.Paused=true;
            HideHud=true;
            PC->SetIgnoreLookInput(true);
            PC->SetIgnoreMoveInput(true);
        }
        else if(FParse::Param(FCommandLine::Get(),TEXT("SdfJourney")))
        {
            const bool Reload=FParse::Param(FCommandLine::Get(),TEXT("SdfJourneyReload"));
            // Never fall back to the player's save slot. The runner creates
            // two sibling folders and only the first launch may write a save.
            if(State->Test.IsEmpty() || !State->Native->Prefabs || State->Native->Baseline ||
               State->Replay || !State->Views.IsEmpty() || !State->LightTest.IsEmpty() ||
               FPaths::GetCleanFilename(State->Test)!=(Reload?TEXT("Reload"):TEXT("Create")))
            {
                FPlatformMisc::RequestExitWithStatus(false,1);
                return;
            }
            State->Save=FPaths::GetPath(State->Test)/TEXT("Create/forest-v4.sdf");
            State->Journey=MakeShared<FWorkshopJourney>();
            auto& Journey=*State->Journey;
            Journey.Dir=State->Test;
            Journey.Reload=Reload;
            Journey.Note(FString::Printf(TEXT("Workshop PrefabsV1, process %u"),FPlatformProcess::GetCurrentProcessId()));
            if(FPaths::FileExists(State->Save)!=Reload)
                Journey.Fail(Reload?TEXT("existing journey save"):TEXT("unused journey slot"));
            HideHud=true;
            PC->SetIgnoreLookInput(true);
            PC->SetIgnoreMoveInput(true);
        }
        State->StartupDir=State->Trace ? BenchmarkPath : State->Native->Baseline ? State->ArrivalDir : State->Test;
        State->TransferDir=State->Native->Baseline ? State->ArrivalDir :
            !State->LightTest.IsEmpty() ? State->LightTest : !State->Test.IsEmpty() ? State->Test : State->Views;
        if(State->ArrivalDir.IsEmpty() && !State->Route) State->LaunchPSOs.Reset();
        if(LaunchTile)
        {
            const auto& N=*LaunchTile->Native;
            if (N.Play==Interactive && N.Prefabs==State->Native->Prefabs && N.Baseline==State->Native->Baseline &&
                N.Lumen==State->Native->Lumen && N.Mill==State->Native->Mill)
            {
                State->Native=MoveTemp(LaunchTile->Native);
                State->Pending=MoveTemp(LaunchTile->Job);
                State->Dispatched=LaunchTile->Dispatch;
                State->Prefetched=true;
                LaunchTile.Reset();
            }
            else SdfTerrain::DrainLaunchTile();
        }
        Root = World->SpawnActor<AActor>();
        if (State->Native->Mill)
        {
            auto& Kit=State->Mill;
            Kit.Trace=reinterpret_cast<decltype(Kit.Trace)>(FPlatformProcess::GetDllExport(State->Native->Library,TEXT("SdfTracePart")));
            Kit.Outline=reinterpret_cast<decltype(Kit.Outline)>(FPlatformProcess::GetDllExport(State->Native->Library,TEXT("SdfPartOutline")));
            Kit.PrimitiveOutline=reinterpret_cast<decltype(Kit.PrimitiveOutline)>(FPlatformProcess::GetDllExport(State->Native->Library,TEXT("SdfPrimitiveOutline")));
            if (!State->Native->GetBlocks || !Kit.Trace || !Kit.Outline || !Kit.PrimitiveOutline)
            {
                UE_LOG(LogTemp,Error,TEXT("Rebuild SdfCuda for editable building parts"));
                State->Failed=true;
                return;
            }
            HasBuildingKit=true;
            Kit.GetBlocks=State->Native->GetBlocks;
            State->Native->InitialBlocks=Kit.Create(Root);
            Kit.RefreshPanels(Root,State->Native->InitialBlocks);
        }
        if (State->Native->Prefabs && !State->Native->Baseline)
        {
            FParse::Value(FCommandLine::Get(),TEXT("SdfWater="),State->WaterIndex);
            State->Water=UTexture2D::CreateTransient(128,256,PF_G8);
            State->Water->SRGB=false;
            State->Water->Filter=TF_Bilinear;
            State->Water->AddressX=State->Water->AddressY=TA_Clamp;
            State->Water->UpdateResource();
            auto* Landscape=CastChecked<UMaterialInstanceDynamic>(Material);
            Landscape->SetTextureParameterValue(TEXT("Shore"),State->Water);
            Landscape->SetScalarParameterValue(TEXT("ShoreEnabled"),1);
            for(auto& Pool:State->Pools)
            {
                auto* C=Pool.Mesh=NewObject<USdfTileComponent>(Root);
                Root->AddInstanceComponent(C);
                C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                C->SetWorldLocation(Pool.Origin);
                C->SetCastShadow(false);
                Pool.Dirty=true;
            }
            State->SetWater(Material);
            State->RefreshWater();
        }
        auto* Sun = AddComponent<UDirectionalLightComponent>(Root);
        Sun->SetWorldRotation(FRotator(-42,-55,0));
        Sun->SetIntensity(Interactive ? 4.2f : 6.f);
        Sun->SetAtmosphereSunLight(true);
        AddComponent<USkyAtmosphereComponent>(Root);
        auto* Sky = AddComponent<USkyLightComponent>(Root);
        Sky->SetRealTimeCaptureEnabled(true);
        Sky->SetIntensity(.7f);
        if(Interactive && !State->Native->Baseline)
        {
            auto& L=State->Lighting;
            L.Start(Root,CastChecked<UMaterialInstanceDynamic>(Material),Sun,Sky);
            if (State->Native->Mill) L.Hour=8.5f;
            L.Paused=!State->LightTest.IsEmpty() || !State->Views.IsEmpty() || !State->Test.IsEmpty() || FParse::Param(FCommandLine::Get(),TEXT("SdfFreeze"));
            FParse::Value(FCommandLine::Get(),TEXT("SdfHour="),L.Hour);
            L.Hour=FMath::Clamp(L.Hour,0.f,23.999f);
        }
    }
    if (State->Failed)
    {
        Status=TEXT("Terrain unavailable");
        if(State->Window || State->Route || !State->DistanceCapture.IsEmpty()) FPlatformMisc::RequestExitWithStatus(false,1);
        if(State->Journey) State->Journey->Fail(TEXT("terrain and collision ready"));
        if (State->Replay && FParse::Param(FCommandLine::Get(),TEXT("SdfCheckCook")))
            FPlatformMisc::RequestExitWithStatus(false,1);
        return;
    }
    auto& S = *State;
    const int PreviousRadius=S.Radius;
    if(S.Window) return S.Window->Tick(S,Root,PC,Material);
    if (!S.DistanceControl && Interactive && !S.Native->Baseline && S.Test.IsEmpty() &&
        S.LightTest.IsEmpty() && (S.Views.IsEmpty() || FParse::Param(FCommandLine::Get(),TEXT("SdfGrassProbe"))) && !S.Route && !S.Trace)
    {
        S.DistanceControl=true;
        int32 Radius=1;
        if(FParse::Value(FCommandLine::Get(),TEXT("SdfRadius="),Radius))
            GenerationRadius.AsVariable()->Set(FMath::Clamp(Radius,0,SdfMaxGenerationRadius),ECVF_SetByCode);
        int32 Detail=8;
        if(FParse::Value(FCommandLine::Get(),TEXT("SdfDetailRadius="),Detail))
            DetailRadius.AsVariable()->Set(FMath::Clamp(Detail,8,SdfMaxGenerationRadius),ECVF_SetByCode);
        FParse::Value(FCommandLine::Get(),TEXT("SdfDistanceCapture="),S.DistanceCapture);
        if (!S.DistanceCapture.IsEmpty())
        {
            IFileManager::Get().MakeDirectory(*S.DistanceCapture,true);
            if(FParse::Param(FCommandLine::Get(),TEXT("SdfDistanceProbe"))) S.DistanceProbe=0;
            if(FParse::Param(FCommandLine::Get(),TEXT("SdfFlight")))
            {
                S.Flight=MakeShared<FFlightBench>();
                S.TransferDir=S.DistanceCapture;
                HideHud=true;
            }
            PC->SetIgnoreLookInput(true);
            PC->SetIgnoreMoveInput(true);
        }
    }
    if (S.DistanceControl)
    {
        int Requested=FMath::Clamp(GenerationRadius.GetValueOnGameThread(),0,SdfMaxGenerationRadius);
        if(Requested>1 && !S.Native->SetWindow)
        {
            UE_LOG(LogTemp,Error,TEXT("Extended terrain streaming requires rebuilding SdfCuda.dll"));
            GenerationRadius.AsVariable()->Set(1,ECVF_SetByConsole);
            Status=TEXT("Rebuild SdfCuda for larger radii");
            return;
        }
        const double Now=FPlatformTime::Seconds();
        const bool ResizeRequested=S.Radius!=Requested;
        if(ResizeRequested) S.DistanceLimit.Reset();
        const bool CheckBudget=Requested>1 && (ResizeRequested || Now>=S.NextBudgetCheck);
        FPlatformMemoryStats Memory;
        FRHIMemoryStats Video{};
        if(CheckBudget || (!S.DistanceCapture.IsEmpty() && !S.Flight))
        {
            Memory=FPlatformMemory::GetStats();
            RHIGetMemoryStats(Video);
        }
        if(CheckBudget)
        {
            // D3D12 heap creation also charges Windows commit. Leave room for
            // queued uploads, collision and resources awaiting render retirement.
            constexpr uint64 MiB=1024ull*1024;
            const bool LowCommit=Memory.AvailableVirtual<4096*MiB;
            const bool LowPhysical=Memory.AvailablePhysical<2048*MiB;
            const bool LowGPU=Video.BudgetLocal && Video.UsedLocal+1024*MiB>Video.BudgetLocal;
            if(LowCommit || LowPhysical || LowGPU)
            {
                const int Filled=(FMath::FloorToInt(FMath::Sqrt(double(S.Tiles.Num())))-1)/2;
                const int Reduced=FMath::Clamp(Filled,1,Requested-1);
                S.DistanceLimit=LowCommit ? TEXT("System commit") : LowPhysical ? TEXT("RAM") : TEXT("GPU memory");
                UE_LOG(LogTemp,Warning,TEXT("Terrain radius reduced %d -> %d (%s): free commit %llu MiB, free RAM %llu MiB, GPU %llu/%llu MiB"),
                    Requested,Reduced,*S.DistanceLimit,Memory.AvailableVirtual/MiB,Memory.AvailablePhysical/MiB,Video.UsedLocal/MiB,Video.BudgetLocal/MiB);
                // Keep the lower setting until the player explicitly retries.
                GenerationRadius.AsVariable()->Set(Reduced,ECVF_SetByConsole);
                Requested=Reduced;
                S.NextBudgetCheck=Now+.5;
            }
            else S.NextBudgetCheck=Now+.1;
        }
        if(S.Radius!=Requested)
            UE_LOG(LogTemp,Display,TEXT("Terrain radius %d -> %d, %d tiles resident"),S.Radius,Requested,S.Tiles.Num());
        S.Radius=Requested;
        S.Detail=S.Native->Horizon && S.Native->Prefabs ?
            FMath::Min(Requested,FMath::Clamp(DetailRadius.GetValueOnGameThread(),8,SdfMaxGenerationRadius)) : Requested;
        S.Target=(2*S.Radius+1)*(2*S.Radius+1);
        if(!S.DistanceLimit.IsEmpty())
            DistanceText=FString::Printf(TEXT("%s low   /   Radius reduced to %d   /   %d of %d tiles"),*S.DistanceLimit,S.Radius,S.Tiles.Num(),S.Target);
        else if(S.Radius>1 && S.Tiles.Num()!=S.Target)
            DistanceText=FString::Printf(TEXT("Radius %d   /   %d of %d tiles"),S.Radius,S.Tiles.Num(),S.Target);
        else DistanceText.Reset();
        if(S.Flight)
        {
            if(S.Flight->Tick(S,PC,Now,Ready(),Committed)) return;
        }
        else if (!S.DistanceCapture.IsEmpty())
        {
            const double FrameMs=S.DistancePrevious ? (Now-S.DistancePrevious)*1000. : 0.;
            S.DistancePrevious=Now;
            S.DistanceRows+=FString::Printf(TEXT("%.3f,%.3f,%d,%d,%d,%d,%.3f,%d,%.3f,%.3f,%.3f,%.3f\n"),
                (Now-S.Start)*1000.,FrameMs,S.Radius,S.Target,S.Tiles.Num(),int(Ready()),
                Memory.UsedPhysical/1048576.,S.Forest.Sites.Num(),Memory.UsedVirtual/1048576.,
                Memory.AvailableVirtual/1048576.,Video.UsedLocal/1048576.,Video.BudgetLocal/1048576.);
            S.DistanceSteady=Ready() ? S.DistanceSteady+1 : 0;
            // Exercise console changes in one world, including a seam edit
            // and a crossing that brings previously distant pages into view.
            if(S.DistanceProbe>=0 && S.DistanceSteady>=40 && !FScreenshotRequest::IsScreenshotRequested())
            {
                auto Shot=[&](const TCHAR* Name){ FScreenshotRequest::RequestScreenshot(S.DistanceCapture/Name,false,false); };
                auto Resize=[](int Radius){ GenerationRadius.AsVariable()->Set(Radius,ECVF_SetByConsole); };
                S.DistanceSteady=0;
                switch(S.DistanceProbe++)
                {
                case 0:
#if !UE_BUILD_SHIPPING
                    if(auto* Console=World->GetGameViewport()->ViewportConsole.Get())
                    {
                        Console->InputKey(INPUTDEVICEID_NONE,EKeys::Tab,IE_Pressed);
                        Console->InputKey(INPUTDEVICEID_NONE,EKeys::Tab,IE_Released);
                        const bool Opened=Console->ConsoleActive();
                        Console->InputKey(INPUTDEVICEID_NONE,EKeys::Escape,IE_Pressed);
                        Console->InputKey(INPUTDEVICEID_NONE,EKeys::Escape,IE_Released);
                        if(!Opened || Console->ConsoleActive()) { S.Failed=true; return; }
                        UE_LOG(LogTemp,Display,TEXT("Terrain probe: Tab opened the console and Escape closed it"));
                    }
                    else { S.Failed=true; return; }
#endif
                    Shot(TEXT("Initial.png")); break;
                case 1: Resize(4); break;
                case 2: Shot(TEXT("Expanded.png")); break;
                case 3: S.Commands.Add(SdfCommand{SdfAction::Cut,{.05f,115,-306.5f},{0,-1,0},nullptr,0,{},{}}); break;
                case 4:
                    if(LastChunks!=4) { S.Failed=true; return; }
                    LastChunks=0;
                    S.Commands.Add(SdfCommand{SdfAction::Undo,{},{},nullptr,0,{},{}}); break;
                case 5:
                    if(LastChunks!=4 || S.Action!=SdfAction::Undo) { S.Failed=true; return; }
                    SdfViews::Apply(PC,{TEXT("Overview"),{22,-288,155},{16,-446,46}}); break;
                case 6: Shot(TEXT("Overview.png")); break;
                case 7: SdfViews::Apply(PC,3); break;
                case 8: Shot(TEXT("Moved.png")); break;
                case 9: Resize(2); break;
                case 10: Shot(TEXT("Reduced.png")); break;
                case 11: SdfViews::Apply(PC,0); Resize(4); break;
                case 12: Shot(TEXT("Restored.png")); break;
                default: S.DistanceSteady=720; break;
                }
            }
            if(S.DistanceSteady==720)
            {
                const bool Saved=FFileHelper::SaveStringToFile(S.DistanceRows,*(S.DistanceCapture/TEXT("distance.csv")));
                FPlatformMisc::RequestExitWithStatus(false,Saved ? 0 : 1);
                return;
            }
        }
    }
    using A = SdfAction;
    if (Interactive && !S.Native->Baseline)
    {
        const float GpuMs=FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
        SdfPacingStats Pacing{};
        if (S.FeedbackSession && S.Native->GpuFrame)
            S.Native->GpuFrame(S.FeedbackSession,GpuMs,&Pacing);
        if (S.Replay || S.Route) S.RecordFrame(GpuMs,Pacing);
        if(S.Route)
        {
            S.Route->Tick(S,PC,Ready());
            if(S.Route->Finish) return;
        }
    }
    if (S.Native->Baseline)
    {
        // Mark the previous frame only after the scene update reached the renderer.
        const double Now=FPlatformTime::Seconds();
        const double Dt=S.PreviousTick ? (Now-S.PreviousTick)*1000. : 0.;
        S.PreviousTick=Now;
        S.WorstMs=FMath::Max(S.WorstMs,Dt);
        S.Frames+=FString::Printf(TEXT("%.3f,%d,%d,%d\n"),Dt,S.Visible,S.Forest.Sites.Num(),S.Forest.Batches.Num());
        if (S.Visible>S.Queued)
        {
            auto& Mark=S.Samples.Add_GetRef(MakeUnique<FStreamState::FSample>());
            Mark->Count=S.Queued=S.Visible;
            Mark->Fence.BeginFence(FRenderCommandFence::ESyncDepth::Swapchain);
        }
        for (auto& Mark:S.Samples)
            if (!Mark->Ms && Mark->Fence.IsFenceComplete()) Mark->Ms=(Now-S.Start)*1000.;
        if (Ready() && S.Samples.Num() && S.Samples.Last()->Ms)
        {
            double Half=0;
            for (auto& Mark:S.Samples) if (Mark->Count*2>=S.Visible) { Half=Mark->Ms; break; }
            FFileHelper::SaveStringToFile(S.Frames,*(S.ArrivalDir/TEXT("frames.csv")));
            FFileHelper::SaveStringToFile(FString::Printf(TEXT(R"({"terrainMs":%.3f,"visible":%d,"firstMs":%.2f,"halfMs":%.2f,"allMs":%.2f,"worstMs":%.2f,"tiles":%d,"readyMs":%.2f,"instances":%d,"variants":%d,"pendingPublish":%d,"pendingEnd":%d})"),
                double(FirstTileMs),S.Visible,S.Samples[0]->Ms,Half,S.Samples.Last()->Ms,S.WorstMs,S.Target,S.Arrival,S.Forest.Sites.Num(),S.Forest.Batches.Num(),S.PendingAtPublish,S.PendingPSOs()),*(S.ArrivalDir/TEXT("arrival.json")));
            FPlatformMisc::RequestExit(false);
            return;
        }
    }
    if(!S.LightTest.IsEmpty() && S.Step>=8 && S.Step<24)
    {
        double Now=FPlatformTime::Seconds();
        if(S.PreviousTick) S.LightFrames+=FString::Printf(TEXT("%d,%.4f\n"),S.Step,(Now-S.PreviousTick)*1000.);
        S.PreviousTick=Now;
    }
    if (Interactive && S.DistanceCapture.IsEmpty() && S.LightTest.IsEmpty() && S.Test.IsEmpty() && S.Views.IsEmpty() && S.ArrivalDir.IsEmpty())
    {
        auto Press = [PC](FKey Key){ return PC->WasInputKeyJustPressed(Key); };
        auto& L=S.Lighting;
        if(Press(EKeys::F6))
        {
            L.SetPhoto(!L.Photo);
            HideHud=L.Photo;
            PreviewTool=0;
        }
        if(L.Photo)
        {
            const int Wheel=int(Press(EKeys::MouseScrollDown))-int(Press(EKeys::MouseScrollUp));
            if(Wheel) L.Goal=FMath::Clamp(L.Goal*(Wheel>0?1.16f:.862f),30.f,50000.f);
            if(Press(EKeys::LeftMouseButton))
            {
                FVector P; FRotator R; FHitResult Hit;
                PC->GetPlayerViewPoint(P,R);
                const bool Blocked=World->LineTraceSingleByChannel(Hit,P,P+R.Vector()*50000.,ECC_Visibility);
                const float Distance=S.FocusDistance(P,R.Vector(),Blocked ? Hit.Distance : 50000.f);
                if(Blocked || Distance<50000.f) L.Goal=FMath::Max(30.f,Distance);
            }
            if(Press(EKeys::Enter)) FScreenshotRequest::RequestScreenshot(false);
        }
        if (S.Water && Press(EKeys::V))
        {
            S.WaterIndex=(S.WaterIndex+1)%UE_ARRAY_COUNT(WaterNames);
            S.SetWater(Material);
            Status=WaterNames[S.WaterIndex];
        }
        if (Press(EKeys::M))
        {
            S.Pack=(S.Pack+1)%4;
            S.ApplyPack(CastChecked<UMaterialInstanceDynamic>(Material),S.Pack);
            const TCHAR* Names[]={TEXT("Procedural"),TEXT("Classic"),TEXT("Baked"),TEXT("Generated")};
            Status=Names[S.Pack];
        }
        if (Press(EKeys::I)) ShowInspector=!ShowInspector;
        if (!L.Photo && Press(EKeys::P)) L.Paused=!L.Paused;
        int Scrub=int(PC->IsInputKeyDown(EKeys::RightBracket))-int(PC->IsInputKeyDown(EKeys::LeftBracket));
        if(Scrub) L.Hour=FMath::Fmod(L.Hour+24+Scrub*DeltaSeconds*4,24.f);
        if(!L.Photo)
        {
            if (Press(EKeys::Five)) Tool=4;
            if (Press(EKeys::One)) Tool=0;
            if (Press(EKeys::Two)) Tool=1;
            if (Press(EKeys::Three)) Tool=2;
            if (Press(EKeys::Four)) Tool=3;
            if (HasBuildingKit)
            {
                auto& Mill=S.Mill;
                if (Press(EKeys::Six)) Tool=5;
                if (Press(EKeys::J)) ShowShapes=!ShowShapes;
                if (ShowShapes)
                {
                    const int Step=int(Press(EKeys::Period))-int(Press(EKeys::Comma));
                    if (Step) { Mill.Section+=Step; Mill.ShapesDirty=true; }
                    if (Press(EKeys::U)) ShapeFilter=(ShapeFilter+1)%3;
                    if (Ready()) Mill.Inspect(S.Native->Session,*this);
                }
                if (Tool==5)
                {
                    if (Press(EKeys::MouseScrollUp)) Mill.Select(1);
                    if (Press(EKeys::MouseScrollDown)) Mill.Select(-1);
                    if (Press(EKeys::R)) Mill.Selected.Turn=(Mill.Selected.Turn+1)%4;
                    if (Press(EKeys::X))
                    {
                        auto& Part=Mill.Selected;
                        switch (Part.Part)
                        {
                        case MillPart::Entry: Part.Detail=(Part.Detail+1)%4; break;
                        case MillPart::Steps: Part.Detail=(Part.Detail&2) ? 0 : 2; break;
                        case MillPart::Deck:
                        case MillPart::StairFlight:
                        case MillPart::Masonry: Part.Detail^=1; break;
                        case MillPart::Partition:
                        case MillPart::Standard:
                        case MillPart::Beam:
                        case MillPart::Window:
                        case MillPart::Wall: Part.Detail=(Part.Detail+1)%3; break;
                        case MillPart::Post: Part.Detail^=4; break;
                        case MillPart::Gable: Part.Detail=(Part.Detail+1)%8; break;
                        default: break;
                        }
                    }
                    if (Press(EKeys::PageUp)) ++Mill.Lift;
                    if (Press(EKeys::PageDown)) --Mill.Lift;
                }
                Mill.Aim(PC,Ready() ? S.Native->Session : nullptr,Tool==5,PartHint,PartLines);
                if (Press(EKeys::MiddleMouseButton) && Mill.Aimed)
                {
                    Mill.Selected=*Mill.Aimed;
                    Mill.Lift=0;
                    Tool=5;
                    Mill.Aim(PC,S.Native->Session,true,PartHint,PartLines);
                }
            }
            A Action = A::Pick;
            if (Press(EKeys::F5)) Action=A::Save;
            else if (Press(EKeys::F9)) Action=A::Load;
            else if (Tool!=5 && Press(EKeys::R)) Action=A::Rotate;
            else if (Tool!=5 && Press(EKeys::G)) Action=A::Tilt;
            else if (Tool!=5 && Press(EKeys::PageUp)) Action=A::Raise;
            else if (Tool!=5 && Press(EKeys::PageDown)) Action=A::Lower;
            else if (Tool!=5 && Press(EKeys::Up)) Action=A::Grow;
            else if (Tool!=5 && Press(EKeys::Down)) Action=A::Shrink;
            else if (Press(EKeys::Z)) Action=A::Undo;
            else if (Press(EKeys::Y)) Action=A::Redo;
            else if (Press(EKeys::RightMouseButton)) Action=A::Place;
            else if (Press(EKeys::LeftMouseButton) || (Tool==0 && !(HasBuildingKit && S.Mill.Aimed) && PC->IsInputKeyDown(EKeys::LeftMouseButton)
                && !S.EditStart && S.Commands.IsEmpty() && !S.Editing.IsValid() && !S.Pending.IsValid()
                && S.Staged.IsEmpty() && World->GetTimeSeconds()>=S.NextMine))
            {
                constexpr A Tools[] = {A::Mine,A::Cut,A::Add,A::Paint,A::Torch,A::Mine};
                Action=Tools[Tool];
                S.NextMine=World->GetTimeSeconds()+.15;
            }
            else if ((Tool==1 || Tool==2) && Ready() && World->GetTimeSeconds()>=S.NextPreview)
            {
                Action=Tool==1 ? A::PreviewCut : A::PreviewAdd;
                S.NextPreview=World->GetTimeSeconds()+.05;
            }
            if (Action!=A::Pick && S.Commands.Num()<8)
            {
                FVector P;
                FRotator R;
                PC->GetPlayerViewPoint(P,R);
                const FVector D=R.Vector();
                SdfCommand Cmd{Action,{float(P.X/100),float(P.Z/100),float(P.Y/100)},
                    {float(D.X),float(D.Z),float(D.Y)},nullptr,0,{},{}};
                const bool History=Action==A::Save || Action==A::Load || Action==A::Undo || Action==A::Redo;
                if (!HasBuildingKit || History || (Ready() && S.Mill.Intercept(Cmd,Tool==5,Status))) S.Commands.Add(Cmd);
            }
        }
        else if (HasBuildingKit) PartLines.Reset();
    }
    if(S.Audit)
    {
        if(S.Audit->Draining) return;
        S.Audit->TickStress(S,PC,Ready());
        if(S.Audit->Failed) return;
    }
    FVector Camera; FRotator Look;
    PC->GetPlayerViewPoint(Camera,Look);
    S.Lighting.Camera(S.Pools[0].Submerged(Camera) || S.Pools[1].Submerged(Camera),DeltaSeconds);
    const FVector Eye = PC->GetPawn()->GetActorLocation();
    S.Lighting.Tick(Root,Eye,DeltaSeconds);
    const int Minutes=int(S.Lighting.Hour*60);
    ClockText=FString::Printf(TEXT("%02d:%02d%s"),Minutes/60,Minutes%60,S.Lighting.Paused?TEXT("  ||"):TEXT(""));
    const FIntPoint Center(FMath::FloorToInt(Eye.X/6400.), FMath::FloorToInt(Eye.Y/6400.));
    const FIntPoint PreviousCenter=S.Lighting.AtlasTile;
    const bool Moved=PreviousCenter!=Center;
    if(Moved)
    {
        S.Lighting.AtlasTile=Center;
        S.Lighting.AtlasMoved=true;
        S.Lighting.Refresh=true;
    }
    auto TileMaterial=[&](FIntPoint Key,bool HasBrick)->UMaterialInterface*
    {
        if(!S.Lighting.Atlas || (HasBrick && FMath::Abs(Key.X-Center.X)<=1 && FMath::Abs(Key.Y-Center.Y)<=1)) return Material.Get();
        if(!DistantMaterial)
        {
            auto* Source=CastChecked<UMaterialInstanceDynamic>(Material.Get());
            DistantMaterial=UMaterialInstanceDynamic::Create(Source->Parent,this);
            DistantMaterial->CopyInterpParameters(Source);
            DistantMaterial->SetScalarParameterValue(TEXT("FieldEnabled"),0);
            S.Lighting.Distant=DistantMaterial.Get();
        }
        return DistantMaterial.Get();
    };
    // Capture immutable triangles only. An edit, reversal or teleport can
    // replace the live component before the worker finishes.
    auto PrefetchLight=[&](FIntPoint Key,const FChunkGroup& Group)
    {
        if(Group.Coarse || !S.Lighting.Atlas || !InLightWindow(Key,Center) || S.LightJobs.Contains(Key)) return;
        TSharedPtr<FStreamState::FLightTile> Job;
        for(int N=0;N<16;++N)
        {
            const auto* Mesh=Group.Mesh[N];
            if(!Mesh || Mesh->Data->Light) continue;
            if(!Job) Job=MakeShared<FStreamState::FLightTile>();
            Job->Data[N]=Mesh->Data;
        }
        if(Job) S.LightJobs.Add(Key,Async(EAsyncExecution::ThreadPool,[Job]
        {
            ParallelFor(16,[&](int N)
            {
                if(Job->Data[N]) Job->Bricks[N]=BuildLightBrick(*Job->Data[N],N);
            });
            return Job;
        }));
    };
    auto Wanted = [Center,Radius=S.Radius](FIntPoint Key)
    {
        return FMath::Abs(Key.X-Center.X) <= Radius && FMath::Abs(Key.Y-Center.Y) <= Radius;
    };
    // Only retire completed cooks. Scene proxies hold their own shared
    // reference until the renderer processes the removal. A dead component
    // need not pin vertex arrays, light bricks or buffers until the next GC.
    auto Retire=[&S](USdfTileComponent* Mesh)
    {
        check(Mesh->Cooked || !Mesh->Body);
        if(S.Audit) S.Audit->Retired.Add(Mesh->Data);
        Mesh->DestroyComponent();
        Mesh->Data.Reset();
    };
    // Ordinary motion can retire the far edge incrementally. Keep each
    // remaining tile intact (including collision) so a reversal can reuse it.
    // Drain before taking an edit snapshot, shrinking or teleporting.
    const bool Spread=S.DistanceControl && S.Radius>=2 && S.Radius==PreviousRadius &&
        S.Tiles.Contains(Center) && !S.EditStart && !S.Editing.IsValid() && S.Commands.IsEmpty();
    const bool Shift=S.DistanceControl && S.Frontier.Move(Center,S.Radius,S.Detail);
    const bool Scan=Shift || S.Retiring || !S.DistanceControl;
    S.Retiring=false;
    int Removed=0;
    if(Scan) for (auto It = State->Tiles.CreateIterator(); It; ++It)
    {
        if (Wanted(It.Key()))
        {
            if(Shift)
            {
                S.Frontier.Refresh(It.Key(),It.Value());
                S.SchedulePhysics(It.Key(),It.Value(),Center);
            }
            if(Moved && S.Lighting.Atlas)
            {
                const bool Keep=InLightWindow(It.Key(),Center);
                if(!Keep && !InLightWindow(It.Key(),PreviousCenter)) continue;
                for(int N=0;N<16;++N) if(auto* Mesh=It.Value().Mesh[N])
                {
                    if(!Keep && Mesh->Data->Light)
                    {
                        S.Lighting.Field.change({It.Key().X*4+N%4,It.Key().Y*4+N/4},nullptr);
                        Mesh->Data->Light.Reset();
                    }
                    auto* Surface=TileMaterial(It.Key(),Mesh->Data->Light.IsValid());
                    if(Mesh->GetMaterial(0)!=Surface) Mesh->SetMaterial(0,Surface);
                }
                if(Keep) PrefetchLight(It.Key(),It.Value());
            }
            continue;
        }
        if(Spread && Removed>=(It.Value().Coarse?2:1) && FMath::Abs(It.Key().X-Center.X)<=S.Radius+1 &&
           FMath::Abs(It.Key().Y-Center.Y)<=S.Radius+1)
        {
            S.Retiring=true;
            continue;
        }
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_EvictTile);
        if(It.Value().Coarse) --S.CoarseTiles;
        S.Promotions.Remove(It.Key());
        S.Releases.Remove(It.Key());
        ++Removed;
        if(S.Audit) { ++S.Audit->Evicted; S.Audit->Event(TEXT("evict"),It.Key(),S); }
        for(int N=0;N<16;N++) if(auto* Mesh=It.Value().Mesh[N])
        {
            S.Lighting.LoadedChunks.Remove({It.Key().X*4+N%4,It.Key().Y*4+N/4});
            if(Mesh->Data->Light) S.Lighting.Field.change({It.Key().X*4+N%4,It.Key().Y*4+N/4},nullptr);
            S.Changed(It.Key(),N);
            Retire(Mesh);
        }
        S.Lighting.Refresh=true;
        S.Forest.Remove(It.Key());
        for(int N=0;N<16;++N) S.Grass.Remove({It.Key().X*4+N%4,It.Key().Y*4+N/4});
        if(It.Value().Owner && !S.Staged.Contains(It.Key())) It.Value().Owner->Destroy();
        It.RemoveCurrent();
    }
    S.RefreshWater();
    // Spread the new outer row over multiple frames. A teleport uses the
    // outdoor material until the corresponding page is ready for upload.
    for(auto It=S.LightJobs.CreateIterator();It;++It)
    {
        if(!It.Value().IsReady()) continue;
        const FIntPoint Key=It.Key();
        auto Built=It.Value().Get();
        It.RemoveCurrent();
        auto* Group=S.Tiles.Find(Key);
        if(!Group || !InLightWindow(Key,Center)) continue;
        for(int N=0;N<16;++N)
        {
            auto* Mesh=Group->Mesh[N];
            if(!Mesh || !Built->Bricks[N] || Mesh->Data!=Built->Data[N] || Mesh->Data->Light) continue;
            Mesh->Data->Light=MoveTemp(Built->Bricks[N]);
            S.Lighting.Field.change({Key.X*4+N%4,Key.Y*4+N/4},Mesh->Data->Light.Get());
            auto* Surface=TileMaterial(Key,true);
            if(Mesh->GetMaterial(0)!=Surface) Mesh->SetMaterial(0,Surface);
            S.Lighting.Refresh=true;
        }
        PrefetchLight(Key,*Group);
        break;
    }
    if(S.Lighting.Refresh) S.Lighting.Flush(Root);
    S.PeakBricks=FMath::Max(S.PeakBricks,int(S.Lighting.Field.live.size()));
    if(!S.PumpPhysics(Center)) { Status=TEXT("Collision failed"); S.Failed=true; return; }
    FCompletedTiles Completed;
    if (S.Editing.IsValid())
    {
        if (!S.Editing.IsReady()) return;
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_EditPickup);
        auto Batch=S.Editing.Get();
        S.Mill.ShapesDirty=true;
        const auto& Result=Batch.Result;
        if (Batch.Blocks)
        {
            S.Mill.Blocks=MoveTemp(*Batch.Blocks);
            S.Mill.RefreshPanels(Root,S.Mill.Blocks);
        }
        if(S.Route && !Result.Valid)
        {
            FFileHelper::SaveStringToFile(FString::Printf(TEXT("Step %d %s"),S.Step,UTF8_TO_TCHAR(Result.Message)),*(S.Test/TEXT("failure.txt")));
            FPlatformMisc::RequestExitWithStatus(false,1);
            return;
        }
        if(S.Journey && !Result.Valid)
            S.Journey->Fail(FString(TEXT("successful edit, got "))+UTF8_TO_TCHAR(Result.Message));
        S.Editing={};
        if (S.PreviewPending)
        {
            PreviewTool=Result.HasHit ? S.PreviewPending : 0;
            Preview=FVector(Result.Hit[0],Result.Hit[2],Result.Hit[1])*100.;
            S.PreviewPending=0;
        }
        else
        {
            S.Lighting.Update(Result);
            if(Result.Valid && S.Action==A::Load)
            {
                S.Lighting.Hour=Result.Hour;
                S.Lighting.Paused=Result.Paused;
            }
            Status=UTF8_TO_TCHAR(Result.Message);
            if (Status.IsEmpty()) Status=FString::Printf(TEXT("%d shapes   %d blocks"),Result.PrimitiveCount,Result.VoxelCount);
            if (Batch.Tiles.IsEmpty())
            {
                for (const auto& Job:Batch.Dirty)
                    if (Wanted(Job.Key)) S.Rebuild.Add(Job);
            }
            else
            {
                Completed=MoveTemp(Batch.Tiles);
                S.Chained=Completed.Num();
                S.OverlapMs=Batch.OverlapMs;
                S.SnapshotMs=Completed[0]->SnapshotMs;
            }
            if (S.Rebuild.IsEmpty() && Completed.IsEmpty()) { S.EditStart=0; S.Lighting.Flush(Root); }
            S.Rebuild.Sort([Eye](const FRebuild& L,const FRebuild& R)
            {
                auto Dist=[Eye](FIntPoint K){ return FVector::DistSquared2D(Eye,FVector((K.X+.5)*6400.,(K.Y+.5)*6400.,0)); };
                return Dist(L.Key)>Dist(R.Key);
            });
        }
    }
    if (S.Pending.IsValid() && !S.Pending.IsReady())
    {
        // A different streaming tile may finish cooking during a long mesh job.
        // Keep edits atomic and never dispatch a second job into the same session.
        if (S.EditStart || !S.Rebuild.IsEmpty() || S.Staged.IsEmpty()) return;
    }
    else if (State->Pending.IsValid())
    {
        do
        {
            Completed.Add(S.Pending.Get());
            S.Pending=MoveTemp(S.Neighbor);
        } while(S.Pending.IsValid() && S.Pending.IsReady());
        S.FeedbackSession=S.Native->Session;
    }
    for (const auto& Tile : Completed)
    {
        if (!Tile->Error.IsEmpty())
        {
            UE_LOG(LogTemp, Error, TEXT("Terrain build failed: %s"), *Tile->Error);
            State->Failed = true;
            return;
        }
        if(S.Audit && !Wanted(Tile->Key))
        {
            ++S.Audit->Stale;
            S.Audit->Event(S.EditStart?TEXT("drop_edit"):TEXT("drop_stream"),Tile->Key,S);
        }
        if (Wanted(Tile->Key) && !(Tile->Coarse && !S.Frontier.Distant(Tile->Key)))
        {
            const double Start = FPlatformTime::Seconds();
            TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_StageTile);
            const auto& Upload=Tile->Upload;
            if(Upload.Mask)
            {
                SdfQueueTransfer(Upload,Tile->Mesh);
                S.SubmittedTransfers=true;
            }
            if(!S.TransferDir.IsEmpty())
                S.TransferRows+=FString::Printf(TEXT("%d,%d,%d,%u,%u,%u,%llu,%u,%u,%u,%u,%.4f,%.4f,%d,%d,%.4f\n"),
                    Tile->Key.X,Tile->Key.Y,Tile->TransferResult,uint32(Upload.Mask),uint32(Upload.Columns),Upload.Slot,
                    Upload.Ready,Upload.Bytes,Upload.SourceBytes,Upload.HostMeshBytes,Upload.CheckBytes,Tile->TransferMs,Tile->Converted,Tile->Metrics.AdaptiveWorkers,
                    Tile->Metrics.Generated,Tile->Metrics.SourceMs);
            FString StartupReport;
            if(!S.StartupDir.IsEmpty())
            {
                int Workers=0;
                for(const auto& Job:Tile->Cooks) if(Job) ++Workers;
                StartupReport=FString::Printf(TEXT(R"({"prefetched":%d,"dispatchMs":%.3f,"deviceWaitMs":%.3f,"catalogMs":%.3f,"workerMs":%.3f,"convertMs":%.3f,"readyMs":%.3f,"pickupMs":%.3f,"cookJobs":%d})"),
                    int(S.Prefetched),(S.Dispatched-S.Start)*1000.,Tile->DeviceMs,Tile->CatalogMs,
                    (Tile->Finished-Tile->Started)*1000.,Tile->Converted,(Tile->Finished-S.Start)*1000.,(Start-S.Start)*1000.,Workers);
            }
            auto CreateMesh = [&](int N,AActor* Owner)
            {
                auto* Mesh = NewObject<USdfTileComponent>(Owner);
                Mesh->Data = MoveTemp(Tile->Mesh[N]);
                Mesh->SetMobility(EComponentMobility::Movable);
                Owner->AddInstanceComponent(Mesh);
                Mesh->SetCanEverAffectNavigation(false);
                Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Mesh->SetWorldLocation(FVector(Tile->Key.X*6400., Tile->Key.Y*6400., 0));
                if(!Interactive) Mesh->SetMaterial(0,Material);
                return Mesh;
            };
            if (Interactive)
            {
                auto& Group=S.Staged.FindOrAdd(Tile->Key);
                if(!Group.Owner)
                {
                    // Bound component list scans during physics registration
                    // and teardown to a single 4x4 terrain tile.
                    const auto* Live=S.Tiles.Find(Tile->Key);
                    Group.Owner=Live ? Live->Owner : World->SpawnActor<AActor>();
                }
                Group.Visible=Tile->Visible;
                Group.Coarse=Tile->Coarse;
                Group.Pinned=Tile->Pinned || S.EditStart!=0;
                S.SourceColumns=Tile->Metrics.Resident;
                Group.Trees=MoveTemp(Tile->Trees);
                S.MeshMs+=Tile->Metrics.MeshMs;
                S.AdaptiveMs+=Tile->Metrics.AdaptiveMs;
                S.KernelMs+=Tile->Metrics.KernelMs;
                S.ConvertMs+=Tile->Converted;
                if (!S.CookStart) S.CookStart=Start;
                const double SubmitStarted=FPlatformTime::Seconds();
                for (int N=0; N<16; ++N)
                    if (Tile->Mesh[N])
                    {
                        ++S.Chunks;
                        Group.Mesh[N]=CreateMesh(N,Group.Owner);
                        const auto& D=*Group.Mesh[N]->Data;
                        S.RenderVerts+=D.VertexCount;
                        S.CollisionVerts+=D.Points.Num();
                        S.Faces+=D.Faces.Num()/3;
                        if(!Group.Coarse && (!S.LocalPhysics() || InSimulationWindow(Tile->Key,Center)))
                            Group.Mesh[N]->BeginCook(MoveTemp(Tile->Cooks[N]));
                    }
                S.FrameCookSubmit+=(FPlatformTime::Seconds()-SubmitStarted)*1000.;
            }
            else
            {
                auto* Mesh=CreateMesh(0,Root);
                Mesh->RegisterComponent();
                State->Tiles.Add(Tile->Key).Mesh[0]=Mesh;
                if (++Committed == 1) FirstTileMs = (FPlatformTime::Seconds()-State->Start)*1000.;
                const double Done = FPlatformTime::Seconds();
                MaxSubmitMs = FMath::Max(MaxSubmitMs, (Done-Start)*1000.);
                if (State->Trace)
                {
                    const auto& M = Tile->Metrics;
                    TileTrace += FString::Printf(TEXT("%d,%d,%d,%d,%d,%d,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n"),
                        Tile->Key.X, Tile->Key.Y, M.Generated, M.Resident, M.VertexCount, M.TreeVertices, M.IndexCount,
                        (State->Dispatched-State->Start)*1000., (Tile->Started-State->Dispatched)*1000.,
                        M.SourceMs, M.MeshMs, M.AssembleMs, Tile->Converted, (Done-Start)*1000., (Done-State->Start)*1000.);
                }
            }
            if(!StartupReport.IsEmpty())
            {
                FFileHelper::SaveStringToFile(StartupReport,*(S.StartupDir/TEXT("startup.json")));
                if(!S.PipelineStats.IsEmpty()) FFileHelper::SaveStringToFile(S.PipelineStats,*(S.StartupDir/TEXT("pipeline.json")));
                S.StartupDir.Empty();
            }
        }
    }
    if (!Completed.IsEmpty() && S.EditStart && S.Staged.IsEmpty() && S.Rebuild.IsEmpty())
    {
        // All dirty tiles left the live neighbourhood while the edit ran.
        S.EditStart=0;
        S.Chained=0;
        S.OverlapMs=S.SnapshotMs=0;
        S.Lighting.Flush(Root);
    }
    // Publish the entire edit in one game tick, keeping the previous collision
    // and render proxies live until all replacement cooks have completed.
    if (!S.Rebuild.IsEmpty())
    {
        auto Key=S.Rebuild.Pop();
        // Keep same-tile edits together for parallel refinement and conversion.
        // In serial mode start cooking the largest adaptive partition early.
        bool FinishTile=true;
        if(auto* Live=S.Tiles.Find(Key.Key); Live && !S.Native->BatchEdits && FMath::CountBits64(uint64(Key.Mask))<=4 && (Key.Mask&(Key.Mask-1)))
        {
            int Largest=0,First=0;
            for(int N=0;N<16;++N) if((Key.Mask&(1<<N)) && Live->Mesh[N])
            {
                const auto& Data=*Live->Mesh[N]->Data;
                if(Data.Adaptive && Data.Faces.Num()>Largest)
                {
                    First=1<<N;
                    Largest=Data.Faces.Num();
                }
            }
            if(First)
            {
                S.Rebuild.Add(FRebuild{Key.Key,uint16(Key.Mask^First)});
                Key.Mask=uint16(First);
                FinishTile=false;
            }
        }
        S.Pending=Async(EAsyncExecution::ThreadPool,[Native=S.Native,Key,FinishTile]{
            return MakeTile(Native,Key.Key,Key.Mask,FinishTile);
        });
        return;
    }
    if (!S.Staged.IsEmpty())
    {
        double LongestCook=0,LongestWorker=0;
        int WorkerCooks=0;
        TArray<FIntPoint> Finished;
        for (auto& Pair : S.Staged)
        {
            bool ReadyToSwap=true;
            for (auto* Mesh : Pair.Value.Mesh)
            {
                if (!Mesh) continue;
                if(!Pair.Value.Coarse && !Mesh->Body && (!S.LocalPhysics() || InSimulationWindow(Pair.Key,Center)))
                    Mesh->BeginCook(USdfTileComponent::PrepareCook(Mesh->Data));
                const bool ReadyForPhysics=!Mesh->Body || Mesh->PollCook();
                if(Mesh->WorkerMs>0)
                {
                    ++WorkerCooks;
                    LongestWorker=FMath::Max(LongestWorker,Mesh->WorkerMs);
                }
                if (Mesh->Failed) { Status=TEXT("Collision failed"); S.Failed=true; return; }
                if (!ReadyForPhysics) ReadyToSwap=false;
                else LongestCook=FMath::Max(LongestCook,Mesh->CookFinished-Mesh->CookStarted);
            }
            if (!ReadyToSwap && S.EditStart) return;
            if (ReadyToSwap) Finished.Add(Pair.Key);
        }
        // Bound streaming bursts, never split the revisions of one edit.
        if(S.DistanceControl && !S.EditStart && Finished.Num()>1)
        {
            if(Finished.Contains(Center)) Finished[0]=Center;
            if(!S.Staged.FindChecked(Finished[0]).Coarse || !S.Staged.FindChecked(Finished[1]).Coarse)
                Finished.SetNum(1);
            else if(Finished.Num()>2) Finished.SetNum(2);
        }
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_Publish);
        const double SwapStarted=FPlatformTime::Seconds();
        for (auto& Pair : S.Staged)
        {
            if (!Finished.Contains(Pair.Key)) continue;
            // A teleport can unload this tile between two partition jobs.
            // A partial edit must never masquerade as a fully streamed tile.
            if (!Wanted(Pair.Key) || (S.EditStart && !S.Tiles.Contains(Pair.Key)) ||
                (Pair.Value.Coarse && !S.Frontier.Distant(Pair.Key)))
            {
                for (auto* Mesh : Pair.Value.Mesh) if (Mesh) Retire(Mesh);
                if(!S.Tiles.Contains(Pair.Key)) Pair.Value.Owner->Destroy();
                continue;
            }
            auto& Live=S.Tiles.FindOrAdd(Pair.Key);
            const bool Replacing=Live.Owner!=nullptr;
            if(Live.Coarse!=Pair.Value.Coarse)
            {
                S.CoarseTiles+=Pair.Value.Coarse ? 1 : -1;
                if(Replacing)
                {
                    if(Pair.Value.Coarse) ++S.Downgrades;
                    else ++S.Upgrades;
                }
            }
            Live.Coarse=Pair.Value.Coarse;
            Live.Pinned=Pair.Value.Pinned;
            Live.Owner=Pair.Value.Owner;
            // A full-to-distant swap replaces all sixteen proxies in this
            // tick. Never mix the combined draw with stale partitions.
            if(Live.Coarse) for(int N=1;N<16;++N) if(Live.Mesh[N])
            {
                S.Lighting.LoadedChunks.Remove({Pair.Key.X*4+N%4,Pair.Key.Y*4+N/4});
                Retire(Live.Mesh[N]);
                Live.Mesh[N]=nullptr;
            }
            for (int N=0; N<16; ++N)
            {
                auto* Mesh=Pair.Value.Mesh[N];
                if (!Mesh) continue;
                const FIntPoint Chunk(Pair.Key.X*4+N%4,Pair.Key.Y*4+N/4);
                S.Lighting.LoadedChunks.Add(Chunk);
                if(!InLightWindow(Pair.Key,Center)) Mesh->Data->Light.Reset();
                if (Live.Mesh[N])
                {
                    if(Live.Mesh[N]->Data->Light && !Mesh->Data->Light)
                        S.Lighting.Field.change({Chunk.X,Chunk.Y},nullptr);
                    Retire(Live.Mesh[N]);
                }
                Mesh->SetMaterial(0,TileMaterial(Pair.Key,Mesh->Data->Light.IsValid()));
                {
                    TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_RegisterChunk);
                    Mesh->RegisterComponent();
                }
                Live.Mesh[N]=Mesh;
                S.Changed(Pair.Key,N);
                if(Mesh->Data->Light)
                {
                    S.Lighting.Field.change({Pair.Key.X*4+N%4,Pair.Key.Y*4+N/4},Mesh->Data->Light.Get());
                }
            }
            Live.Simulated=true;
            for(auto* Part:Live.Mesh) if(Part && !Part->Cooked) Live.Simulated=false;
            if(S.DistanceControl)
            {
                S.Frontier.Refresh(Pair.Key,Live);
                S.SchedulePhysics(Pair.Key,Live,Center);
            }
            if(!S.EditStart && (InLightWindow(Pair.Key,Center) || !S.Lighting.Lamps.IsEmpty()))
                S.Lighting.Refresh=true;
            PrefetchLight(Pair.Key,Live);
            S.Visible+=Pair.Value.Visible;
            if (S.Native->Prefabs)
            {
                TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_UpdateTrees);
                S.Forest.Update(Root,PrefabMaterial ? PrefabMaterial.Get() : Material.Get(),Pair.Key,Pair.Value.Trees,Live.Coarse);
            }
            if (++Committed==1)
            {
                S.PendingAtPublish=S.PendingPSOs();
                Status=HasBuildingKit ? TEXT("test_scene   6 Build   Middle click picks a part") : TEXT("Hillside");
                FirstTileMs=(FPlatformTime::Seconds()-S.Start)*1000.;
            }
        }
        const double WaterStarted=FPlatformTime::Seconds();
        S.RefreshWater();
        S.FrameWater=(FPlatformTime::Seconds()-WaterStarted)*1000.;
        S.Lighting.Flush(Root);
        S.FrameSwap=(FPlatformTime::Seconds()-SwapStarted)*1000.;
        if (S.EditStart)
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_CollisionReady);
            const double End=FPlatformTime::Seconds();
            LastEditMs=(End-S.EditStart)*1000.;
            LastChunks=S.Chunks;
            if(S.Replay || S.Route)
            {
                auto& Mark=*S.PendingPresentation.Add_GetRef(MakeUnique<FStreamState::FPresentation>());
                if(S.VisibilityProbe && S.Step>=11 && S.Step<=14)
                    FScreenshotRequest::RequestScreenshot(S.Test/FString::Printf(TEXT("Edit%02d.png"),S.Step),false,false);
                Mark.Step=S.Step;
                Mark.Dispatch=S.EditStart;
                Mark.Collision=LastEditMs;
            }
            UE_LOG(LogTemp,Display,TEXT("Edit to collision %.2f ms for %d chunks"),LastEditMs,LastChunks);
            if (!S.Test.IsEmpty() || !S.LightTest.IsEmpty())
                S.TraceRows+=FString::Printf(TEXT("%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d,%d,%d,%.3f,%.3f,%d,%.3f,%.3f\n"),
                    int(S.Action),S.Staged.Num(),S.Chunks,S.MeshMs,S.AdaptiveMs,S.KernelMs,S.ConvertMs,(End-S.CookStart)*1000.,LastEditMs,
                    LongestCook*1000.,(End-SwapStarted)*1000.,S.RenderVerts,S.CollisionVerts,S.Faces,WorkerCooks,LongestWorker,S.FrameWater,
                    S.Chained,S.OverlapMs,S.SnapshotMs);
            S.Chained=0;
            S.OverlapMs=S.SnapshotMs=0;
        }
        S.MeshMs=S.AdaptiveMs=S.KernelMs=S.ConvertMs=S.CookStart=0;
        S.Chunks=S.RenderVerts=S.CollisionVerts=S.Faces=0;
        for (const auto& Pair:S.Staged)
            if (!Finished.Contains(Pair.Key))
                for (auto* M:Pair.Value.Mesh) S.Chunks+=M!=nullptr;
        if (!S.Retiring && S.Tiles.Num()==S.Target && !S.Arrival && (!S.Replay || S.Radius==1))
        {
            S.Arrival=(FPlatformTime::Seconds()-S.Start)*1000.;
            S.TreeCount=S.Forest.Sites.Num();
            S.InitialDamage=S.Forest.DamagedCount();
            UE_LOG(LogTemp,Display,TEXT("Forest ready %d trees, %d batches, %.2f ms"),S.TreeCount,S.Forest.Batches.Num(),S.Arrival);
        }
        // New tiles can mesh while earlier, independent tiles cook. Edits
        // continue to publish atomically and cannot race a partial stream.
        for (auto Key:Finished) S.Staged.Remove(Key);
        S.EditStart=0;
    }
    if(Interactive)
    {
        TArray<FGrassChunk> GrassChunks;
        for(const auto& Pair:S.Tiles)
        {
            if(Pair.Value.Coarse || FMath::Abs(Pair.Key.X-Center.X)>3 || FMath::Abs(Pair.Key.Y-Center.Y)>3) continue;
            for(int N=0;N<16;++N) if(auto* Mesh=Pair.Value.Mesh[N])
                GrassChunks.Add({{Pair.Key.X*4+N%4,Pair.Key.Y*4+N/4},
                    FVector(Pair.Key.X*6400.,Pair.Key.Y*6400.,0),Mesh->Data});
        }
        S.Grass.Update(Root,Eye,GrassChunks);
        S.Lighting.Grass=S.Grass.Material.Get();
    }
    if (S.Pending.IsValid()) return;
    if(Ready() && !S.Views.IsEmpty() && FParse::Param(FCommandLine::Get(),TEXT("SdfGrassProbe"))
        && !FScreenshotRequest::IsScreenshotRequested())
    {
        static const TCHAR* Names[]={TEXT("Off"),TEXT("Mixed"),TEXT("Short"),TEXT("Medium"),TEXT("Long"),TEXT("Cut"),TEXT("Undo")};
        if(S.Capture>=UE_ARRAY_COUNT(Names))
        {
            FFileHelper::SaveStringToFile(S.Checks?TEXT("pass"):TEXT("fail"),*(S.Views/TEXT("result.txt")));
            FPlatformMisc::RequestExitWithStatus(false,S.Checks?0:1); return;
        }
        if(S.Settle++==0)
        {
            SdfViews::Apply(PC,{TEXT("Grass"),{-16,-306,52.1},{-17,-310,50.8}});
            S.Lighting.Hour=12;
            FParse::Value(FCommandLine::Get(),TEXT("SdfGrassHour="),S.Lighting.Hour);
            S.Lighting.Hour=FMath::Clamp(S.Lighting.Hour,0.f,23.999f);
            auto& Console=IConsoleManager::Get();
            Console.FindConsoleVariable(TEXT("sdf.Grass"))->Set(S.Capture==0 ? 0 : 1,ECVF_SetByCode);
            Console.FindConsoleVariable(TEXT("sdf.GrassStyle"))->Set(S.Capture<2 || S.Capture>=5 ? -1 : S.Capture-2,ECVF_SetByCode);
            S.GrassFrameTimes.Reset(); S.GrassGpuTimes.Reset();
            if(S.Capture==5)
            {
                FVector P;
                if(!S.Grass.NearestClump(FVector(-1650,-30850,0),P))
                { FPlatformMisc::RequestExitWithStatus(false,1); return; }
                S.Commands.Add(SdfCommand{A::Mine,{float(P.X*.01),float(P.Z*.01+2),float(P.Y*.01)},
                    {0,-1,0},nullptr,0,{},{}});
            }
            if(S.Capture==6) S.Commands.Add(SdfCommand{A::Undo,{},{},nullptr,0,{},{}});
        }
        if(S.Settle>120 && S.Settle<=180)
        {
            S.GrassFrameTimes.Add(DeltaSeconds*1000.);
            S.GrassGpuTimes.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
        }
        if(S.Settle>180)
        {
            const int Count=S.Grass.Instances();
            if(S.Capture==1) { S.GrassBefore=Count; S.Checks&=Count>1000; }
            if(S.Capture==5) S.Checks&=Count<S.GrassBefore;
            if(S.Capture==6) S.Checks&=Count==S.GrassBefore;
            S.GrassFrameTimes.Sort(); S.GrassGpuTimes.Sort();
            const FString Row=FString::Printf(TEXT("%s,%d,%d,%.3f,%.3f,%.3f\n"),Names[S.Capture],Count,S.Grass.Patches.Num(),
                S.GrassFrameTimes[30],S.GrassFrameTimes[57],S.GrassGpuTimes[30]);
            if(!S.Capture) FFileHelper::SaveStringToFile(TEXT("view,clumps,patches,median_ms,p95_ms,gpu_median_ms\n"),*(S.Views/TEXT("grass.csv")));
            FFileHelper::SaveStringToFile(Row,*(S.Views/TEXT("grass.csv")),FFileHelper::EEncodingOptions::AutoDetect,
                &IFileManager::Get(),FILEWRITE_Append);
            FScreenshotRequest::RequestScreenshot(S.Views/(FString(Names[S.Capture])+TEXT(".png")),false,false);
            ++S.Capture; S.Settle=0;
        }
    }
    if(Ready() && !S.LightTest.IsEmpty() && !FScreenshotRequest::IsScreenshotRequested())
    {
        auto& L=S.Lighting;
        if(S.Step<8)
        {
            const TCHAR* Labels[]={TEXT("Noon"),TEXT("Dusk"),TEXT("Midnight"),TEXT("Tunnel"),TEXT("Wall"),TEXT("Pair"),TEXT("Removed"),TEXT("Restored")};
            if(S.Settle++==0)
            {
                SdfViews::Apply(PC,S.Step<3?0:2);
                L.Hour=S.Step==1?17.6f:S.Step==2?0.f:12.f;
                if(S.Step>=4)
                {
                    SdfCommand Cmd{A::Torch,{11,51.5f,-301},{1,0,0},nullptr,0,{},{}};
                    if(S.Step==5) { Cmd.Direction[0]=0; Cmd.Direction[1]=-1; }
                    if(S.Step==7) Cmd.Action=A::Undo;
                    S.Commands.Add(Cmd);
                }
            }
            if(S.Settle>100)
            {
                const int Expected[]={0,0,0,0,1,2,1,2};
                S.Checks &= L.Lamps.Num()==Expected[S.Step] && L.Flames.Num()==Expected[S.Step];
                UE_LOG(LogTemp,Display,TEXT("Light test %d lamps %d %s"),S.Step,L.Lamps.Num(),*Status);
                FScreenshotRequest::RequestScreenshot(S.LightTest/(FString(Labels[S.Step])+TEXT(".png")),false,false);
                S.Settle=0;
                ++S.Step;
            }
        }
        else if(S.Step<24)
        {
            if(S.Step==8) SdfViews::Apply(PC,0);
            // Allow the surface cache to capture newly published geometry.
            if((S.Step==9 || S.Step==10) && S.Settle==90)
            {
                FScreenshotRequest::RequestScreenshot(S.LightTest/(S.Step==9?TEXT("Cut.png"):TEXT("Undo.png")),false,false);
            }
            if(++S.Settle>=(S.Step<=10?120:10))
            {
                S.Commands.Add(SdfCommand{S.Step%2?A::Undo:A::Cut,{16,51.9f,-296},{0,0,-1},nullptr,0,{},{}});
                S.Settle=0;
                ++S.Step;
            }
        }
        else if(S.TreeProbe && S.Step<27)
        {
            if(S.Settle++==0)
            {
                if(S.Step==24)
                {
                    PC->GetPawn()->SetActorLocation(FVector(4550,-31350,6300));
                    PC->SetControlRotation(FRotator(-90,0,0));
                }
                else S.Commands.Add(SdfCommand{S.Step==25?A::Mine:A::Undo,{45.5f,85,-313.5f},{0,-1,0},nullptr,0,{},{}});
            }
            if(S.Settle>100)
            {
                const FIntPoint Key(45,-314);
                const auto* Site=S.Forest.Sites.Find(Key);
                const uint64 Field=S.Forest.LightFieldId(Key);
                if(S.Step==24) S.OriginalTreeField=Field;
                const bool Mined=S.Step==25;
                S.Checks &= Site && (Mined ? Site->Damaged!=nullptr : Site->Batch!=nullptr);
                if(S.Native->Lumen) S.Checks &= Field!=0 && (Mined ? Field!=S.OriginalTreeField : Field==S.OriginalTreeField);
                FString Report;
                S.Checks &= S.Forest.CheckLightFields(S.Native->Lumen,Report);
                const TCHAR* Labels[]={TEXT("Tree"),TEXT("TreeMined"),TEXT("TreeUndo")};
                const FString Label=Labels[S.Step-24];
                FFileHelper::SaveStringToFile(FString::Printf(TEXT("site field %llu, %s"),Field,*Report),*(S.LightTest/(Label+TEXT(".txt"))));
                FScreenshotRequest::RequestScreenshot(S.LightTest/(Label+TEXT(".png")),false,false);
                S.Settle=0;
                ++S.Step;
            }
        }
        else
        {
            const bool Hardware=SdfHardwareLumen();
            const auto Submitted=SdfSubmittedMeshes.load();
            S.Checks &= Hardware==(Submitted>0);
            const TCHAR* Mode=Hardware ? TEXT("Hardware") : S.Native->Lumen ? TEXT("Software") : TEXT("Raster");
            FFileHelper::SaveStringToFile(FString::Printf(TEXT(R"({"mode":"%s","readyMs":%.2f,"terrainProxiesSubmitted":%llu})"),
                Mode,S.Arrival,Submitted),*(S.LightTest/TEXT("renderer.json")));
            FFileHelper::SaveStringToFile(S.TraceRows,*(S.LightTest/TEXT("edits.csv")));
            FFileHelper::SaveStringToFile(S.LightFrames,*(S.LightTest/TEXT("frames.csv")));
            FFileHelper::SaveStringToFile(S.Checks?TEXT("pass"):TEXT("fail"),*(S.LightTest/TEXT("result.txt")));
            FPlatformMisc::RequestExit(false);
            return;
        }
    }
    if (Ready() && !S.Views.IsEmpty() && FParse::Param(FCommandLine::Get(),TEXT("SdfDetailProbe"))
        && !FScreenshotRequest::IsScreenshotRequested())
    {
        // Use the live edit path, with the clock frozen between paired views.
        struct FDetail { SdfViews::FView View; float Hour; };
        static const FDetail Shots[]={
            {{TEXT("Sunset"),{-12,-301,55},{-35,-308,59}},17.6f},
            {{TEXT("Twilight"),{-12,-301,55},{-35,-308,59}},18.15f},
            {{TEXT("Night"),{-12,-301,55},{-35,-308,59}},0},
            {{TEXT("BushNear"),{-18,-305,52},{-19.5,-307.5,50.6}},12},
            {{TEXT("BushBack"),{-17,-303,53},{-19.5,-307.5,50.6}},12},
            {{TEXT("Split"),{-28.2,-302.1,52.5},{-29.65,-300.4,52.5}},12},
            {{TEXT("UnlitBank"),{-30,-357,64.2},{-32.5,-362,63.5}},0},
            {{TEXT("LitBank"),{-30,-357,64.2},{-32.5,-362,63.5}},0},
            {{TEXT("Torch"),{-32.5,-359,63.5},{-32.5,-363,63.5}},0}
        };
        if (S.Capture>=int(UE_ARRAY_COUNT(Shots))) { FPlatformMisc::RequestExit(false); return; }
        const auto& Shot=Shots[S.Capture];
        if (S.Settle++==0)
        {
            SdfViews::Apply(PC,Shot.View);
            S.Lighting.Hour=Shot.Hour;
            if (S.Capture==5)
                S.Commands.Add(SdfCommand{A::Mine,{-29.5f,52.5f,-307},{0,0,1},nullptr,0,{},{}});
            if (S.Capture==6 || S.Capture==7)
                for (int I=0;I<(S.Capture==6 ? 3 : 1);++I)
                    S.Commands.Add(SdfCommand{S.Capture==6 ? A::Mine : A::Torch,{-32.5f,63.5f,-355},{0,0,-1},nullptr,0,{},{}});
        }
        if (S.Settle>100)
        {
            if (S.Capture>=7 && S.Lighting.Lamps.Num()!=1) { FPlatformMisc::RequestExitWithStatus(false,1); return; }
            FScreenshotRequest::RequestScreenshot(S.Views/(FString(Shot.View.Name)+TEXT(".png")),false,false);
            ++S.Capture;
            S.Settle=0;
        }
    }
    else if (Ready() && S.WaterProbe && !FScreenshotRequest::IsScreenshotRequested())
        S.CaptureWater(PC,DeltaSeconds);
    else if (Ready() && !S.Views.IsEmpty() && !FParse::Param(FCommandLine::Get(),TEXT("SdfGrassProbe")) && !FScreenshotRequest::IsScreenshotRequested())
    {
        if (S.Native->Mill)
        {
            // Exercise native SDF picks and serialized edits in an isolated capture directory.
            if (FParse::Param(FCommandLine::Get(),TEXT("SdfPartProbe")) && S.Step<16)
            {
                if (S.Step==15 && !S.Settle)
                    SdfViews::Apply(PC,{TEXT("Joinery"),{-1.5,-322.7,52.3},{-4.25,-326.4,52.2}});
                if (S.Step==10 && !S.Settle)
                    SdfViews::Apply(PC,{TEXT("Glass"),{-10.7,-321,51.7},{-10.7,-325,51.7}});
                if (S.Step==14 && !S.Settle)
                    SdfViews::Apply(PC,{TEXT("Eaves"),{-1.2,-319.5,57.7},{-6,-324,56.65}});
                if (++S.Settle<((S.Step==2 || S.Step==9 || S.Step==10 || S.Step>=12) ? 45 : 5)) return;
                S.Settle=0;
                auto& Mill=S.Mill;
                if (S.Step==0)
                {
                    S.Save=FPaths::ConvertRelativePathToFull(S.Views/TEXT("parts-test.sdf"));
                    SdfViews::Apply(PC,{TEXT("Entry"),{-7.5,-319,51.2},{-7.5,-325,51.2}});
                    ++S.Step;
                    return;
                }
                if (S.Step==15)
                {
                    FScreenshotRequest::RequestScreenshot(S.Views/TEXT("Joinery.png"),false,false);
                    ++S.Step;
                    return;
                }
                if (S.Step==14)
                {
                    FScreenshotRequest::RequestScreenshot(S.Views/TEXT("Eaves.png"),false,false);
                    ++S.Step;
                    return;
                }
                Mill.Aim(PC,S.Native->Session,true,PartHint,PartLines);
                const bool Window=S.Step>=10;
                const SdfBlock Cell=Window ? SdfBlock{MillPart::Window,-11,-325,51,0,0,0,MillForm::Panel}
                    : SdfBlock{MillPart::Entry,-8,-325,51,0,0,0,MillForm::Panel,3};
                const bool Present=Mill.Aimed && *Mill.Aimed==Cell;
                const bool Expected=S.Step!=2 && S.Step!=3 && S.Step!=5 && S.Step!=7 && S.Step!=11;
                if (Present!=Expected || Mill.Blocks.Contains(Cell)!=Expected ||
                    (!Expected && (!Mill.CanPlace || !(Mill.Target==Cell))))
                {
                    UE_LOG(LogTemp,Error,TEXT("Part probe step %d failed: hit %d, expected entry %d, %s, %s"),
                        S.Step,Mill.Aimed ? int(Mill.Aimed->Part) : -1,int(Expected),*PartHint,*Status);
                    FPlatformMisc::RequestExitWithStatus(false,1);
                    return;
                }
                if (S.Step==13)
                {
                    UE_LOG(LogTemp,Display,TEXT("test_scene part probe passed"));
                    PartLines.Reset();
                }
                else
                {
                    constexpr A Sequence[]={A::Pick,A::Mine,A::Save,A::Place,A::Undo,A::Redo,A::Load,A::Undo,A::Save,A::Save,A::Mine,A::Place,A::Undo};
                    if (S.Step==2 || S.Step==9 || S.Step==10 || S.Step==11)
                        FScreenshotRequest::RequestScreenshot(S.Views/(S.Step==2 ? TEXT("Mined.png") : S.Step==9 ? TEXT("Entry.png") : S.Step==10 ? TEXT("Glass.png") : TEXT("WindowMined.png")),false,false);
                    if(S.Step==9 || S.Step==12) { ++S.Step; return; }
                    SdfCommand Cmd{Sequence[S.Step],{-7.5f,51.2f,-319},{0,0,-1}};
                    if (!Mill.Intercept(Cmd,true,Status)) { FPlatformMisc::RequestExitWithStatus(false,1); return; }
                    S.Commands.Add(Cmd);
                }
                ++S.Step;
                return;
            }
            if (S.Step>=16 && FParse::Param(FCommandLine::Get(),TEXT("SdfPartProbe")))
            {
                static const SdfViews::FView Tour[]={
                    SdfViews::HillViews[2],SdfViews::HillViews[4],
                    {TEXT("Room"),{-7.4,-327.5,54.45},{-6,-324.5,54.35}},
                    SdfViews::HillViews[1],SdfViews::HillViews[3],
                    {TEXT("PorchSteps"),{-5.3,-320.5,50.8},{-8,-323.25,49.6}},
                    {TEXT("GateSteps"),{1.25,-341,55.4},{-2.5,-346.8,54.1}},
                    {TEXT("KeepHall"),{-1,-358.6,58.6},{-3,-362,59}},
                    {TEXT("WallWalk"),{-8.4,-359.5,62.6},{-8.8,-355,63}},
                    {TEXT("GateWalk"),{-2.5,-352.5,64.6},{-7,-353.3,65}},
                    {TEXT("KeepRoof"),{-.2,-362,70.6},{-3.5,-354,66}},
                    {TEXT("CastleOverview"),{11,-336,84},{-2.5,-357,63}},
                    {TEXT("GateArch"),{-2.5,-348.3,58.8},{-2.5,-352,59.25}},
                    {TEXT("GateJamb"),{-1.8,-349.4,59.2},{-3.75,-351.6,59.55}},
                    {TEXT("Stringers"),{-8.5,-327.4,51.55},{-8.5,-330.5,51.5}},
                    {TEXT("Valley"),{0,-309,56},{-6,-330,55.7}}
                };
                const int Index=S.Step-16;
                if(Index<UE_ARRAY_COUNT(Tour))
                {
                    if(!S.Settle) SdfViews::Apply(PC,Tour[Index]);
                    if(++S.Settle<70) return;
                    FScreenshotRequest::RequestScreenshot(S.Views/(FString(Tour[Index].Name)+TEXT(".png")),false,false);
                    S.Settle=0;
                    ++S.Step;
                    return;
                }
                if(Index==UE_ARRAY_COUNT(Tour))
                {
                    SdfViews::Apply(PC,MillView);
                    ++S.Step;
                    return;
                }
            }
            if (S.Capture) FPlatformMisc::RequestExit(false);
            else if (++S.Settle>240)
            {
                if (FParse::Param(FCommandLine::Get(),TEXT("SdfShapeProbe")))
                {
                    HideHud=false;
                    ShowShapes=true;
                    S.Mill.Inspect(S.Native->Session,*this);
                    UE_LOG(LogTemp,Display,TEXT("House overlay %d unions / %d cuts"),SolidCount,CutCount);
                }
                FScreenshotRequest::RequestScreenshot(S.Views/TEXT("test_scene.png"),false,false);
                ++S.Capture;
            }
            return;
        }
        if (FParse::Param(FCommandLine::Get(),TEXT("SdfMoonProbe")))
        {
            // Hold the viewpoint and clouds still while the real-time sky
            // capture and indirect lighting settle at each clock position.
            constexpr int Times[]={1730,1745,1800,1815,1817,1830,1845,1900,1910,1915,1930,2000,2200,0,500,530,545,600,615};
            if (S.Capture>=int(UE_ARRAY_COUNT(Times))) { FPlatformMisc::RequestExit(false); return; }
            const int Time=Times[S.Capture];
            if (S.Settle++==0)
            {
                if (!S.Capture) SdfViews::Apply(PC,{TEXT("Valley"),{45,-314,61},{0,-310,52}});
                S.Lighting.Hour=Time/100+(Time%100)/60.f;
            }
            if (S.Settle>90)
            {
                FScreenshotRequest::RequestScreenshot(S.Views/FString::Printf(TEXT("Valley%04d.png"),Time),false,false);
                ++S.Capture;
                S.Settle=0;
            }
            return;
        }
        if (FParse::Param(FCommandLine::Get(),TEXT("SdfSurfaceProbe")))
        {
            static const SdfViews::FView Shots[]={
                {TEXT("Roots"),{-36,-303,52.8},{-50,-299,52.3}},
                {TEXT("Canopy"),{-36,-303,52.8},{-50,-299,61}},
                {TEXT("Underside"),{-36,-303,46},{-49,-288,53}},
                {TEXT("CastleSeam"),{.18,-312,48.85},{-5,-324,49.6}},
                {TEXT("CastleBelow"),{2,-311,44},{-6,-323,51}},
                {TEXT("Slope"),{-39,-365,73},{-44,-375,76}},
                {TEXT("Ridge"),{-38,-380,91},{-59,-390,93}},
                {TEXT("Shadow"),{-3,-315,52},{-5.5,-322,49}}
            };
            constexpr int Bridge=UE_ARRAY_COUNT(Shots)-1;
            const auto& Shot=Shots[FMath::Min(int(S.Capture),Bridge)];
            if (S.Settle++==0)
            {
                SdfViews::Apply(PC,Shot);
                S.Lighting.Hour=S.Capture==1 ? 0.f : 12.f;
                return;
            }
            if (S.Settle<=90) return;
            // Step the sun by one 60 Hz frame per capture, independent of
            // screenshot readback cost, with the camera and clouds fixed.
            const int Frame=S.Capture-Bridge;
            FString Label=Shot.Name;
            if (Frame>=0)
            {
                if (Frame>=16) { FPlatformMisc::RequestExit(false); return; }
                Label+=FString::Printf(TEXT("%02d"),Frame);
                S.Lighting.Hour=12.f+(Frame+1)/3600.f;
            }
            FScreenshotRequest::RequestScreenshot(S.Views/(Label+TEXT(".png")),false,false);
            if (Frame<0) S.Settle=0;
            ++S.Capture;
            return;
        }
        constexpr int Num=UE_ARRAY_COUNT(SdfViews::Views);
        constexpr int WaterStart=Num+3;
        const int WaterView=S.Capture-WaterStart;
        if (WaterView>=(S.Water ? int(UE_ARRAY_COUNT(WaterNames)) : 0)) { FPlatformMisc::RequestExit(false); return; }
        if (S.Settle++==0)
        {
            SdfViews::Apply(PC,WaterView>=0 ? 3 : S.Capture<Num ? S.Capture : 0);
            if (WaterView>=0)
            {
                S.ApplyPack(CastChecked<UMaterialInstanceDynamic>(Material),S.Pack);
                S.WaterIndex=WaterView;
                S.SetWater(Material);
                if (S.WaterIndex!=WaterView) { FPlatformMisc::RequestExit(false); return; }
            }
            else if (S.Capture>=Num)
            {
                constexpr int Modes[]={0,1,3};
                S.ApplyPack(CastChecked<UMaterialInstanceDynamic>(Material),Modes[S.Capture-Num]);
            }
            return;
        }
        if (S.Settle>90)
        {
            const TCHAR* Packs[]={TEXT("Procedural"),TEXT("Classic"),TEXT("Generated")};
            const FString Label=WaterView>=0 ? WaterNames[WaterView] :
                S.Capture<Num ? SdfViews::Views[S.Capture].Name : Packs[S.Capture-Num];
            FScreenshotRequest::RequestScreenshot(S.Views/(Label+TEXT(".png")),false,false);
            ++S.Capture;
            S.Settle=0;
        }
    }
    if(S.Replay && S.Radius==0 && Ready())
    {
        S.Radius=1;
        S.Target=9;
        return;
    }
    if(S.Replay && S.Step>=20)
    {
        APawn* Pawn=PC->GetPawn();
        if(S.Step==20)
        {
            if(S.VisibilityProbe && S.ProbeFrame<132)
            {
                // Stay in the same resident tile for every reveal. The regular
                // flight below separately covers streaming and distant jumps.
                const int32 Frame=S.ProbeFrame++;
                if(Frame==0) SdfViews::Apply(PC,2); // inside the tunnel
                if(Frame==30) SdfViews::Apply(PC,4); // reveal the forest
                if(Frame==60) SdfViews::Apply(PC,0); // back to the terrace
                if(Frame>=86 && Frame<=106)
                {
                    const double T=(Frame-86)/20.;
                    const FVector ProbeEye=FMath::Lerp(FVector(22.2,-288.,57.4),FVector(7.,-293.,53.7),T);
                    Pawn->SetActorLocation(ProbeEye*100.-FVector(0,0,Pawn->BaseEyeHeight));
                    PC->SetControlRotation((FVector(16.,-300.,53.3)-ProbeEye).Rotation());
                }
                if(Frame==131) SdfViews::Apply(PC,0);
                if(Frame==29 || (Frame>=30 && Frame<=34) || Frame==55 ||
                   (Frame>=60 && Frame<=64) || Frame==80 ||
                   (Frame>=86 && Frame<=106) || Frame==125)
                    FScreenshotRequest::RequestScreenshot(S.Test/FString::Printf(TEXT("View%03d.png"),Frame),false,false);
                return;
            }
            // Scripted flight traverses positive and negative tile coordinates.
            const double T=FMath::Min(++S.Settle/600.,1.);
            Pawn->SetActorLocation(FVector(2220-10800*T,-28800+2300*T,5676+1500*T));
            if(S.Settle==600) { ++S.Step; S.Settle=0; }
        }
        else if(Ready() && ++S.Settle>=120)
        {
            S.Settle=0;
            if(S.Step==21) Pawn->SetActorLocation(FVector(38400,-64000,10200));
            else if(S.Step==22) SdfViews::Apply(PC,0);
            else if(S.PendingPresentation.IsEmpty())
            {
                auto& Console=IConsoleManager::Get();
                const FString Settings=FString::Printf(
                    TEXT(R"({"frames":%d,"holdReset":%d,"queries":%d,"probe":%d,"tileQueries":%d})"),
                    Console.FindConsoleVariable(TEXT("r.NumBufferedOcclusionQueries"))->GetInt(),
                    Console.FindConsoleVariable(TEXT("r.Occlusion.ResetHoldsBufferedFrames"))->GetInt(),
                    Console.FindConsoleVariable(TEXT("r.AllowOcclusionQueries"))->GetInt(),
                    int32(S.VisibilityProbe),int32(USdfTileComponent::UseOcclusionQueries()));
                FFileHelper::SaveStringToFile(Settings,*(S.Test/TEXT("occlusion.json")));
                FFileHelper::SaveStringToFile(S.PlayFrames,*(S.Test/TEXT("play.csv")));
                FFileHelper::SaveStringToFile(S.Presented,*(S.Test/TEXT("presentation.csv")));
                FScreenshotRequest::OnScreenshotRequestProcessed().AddLambda([]{ FPlatformMisc::RequestExit(false); });
                FScreenshotRequest::RequestScreenshot(S.Test/TEXT("Workshop.png"),false,false);
                S.Replay=false;
                return;
            }
            ++S.Step;
            return;
        }
    }
    if(S.Journey)
    {
        if(S.Motion && Ready()) S.Motion->TickViews(S,PC,CastChecked<UMaterialInstanceDynamic>(Material));
        else if(!S.Motion && !S.Audit && Ready()) S.Journey->Tick(S,PC);
    }
    else if (!S.Route && Ready() && !S.Test.IsEmpty() && S.Step<20)
    {
        FHitResult Hit;
        if (S.Step==0)
        {
            auto* Player=CastChecked<ACharacter>(PC->GetPawn());
            if (!S.LandingStart)
            {
                S.LandingStart=World->GetTimeSeconds();
                Player->SetActorLocation(FVector(1650,-29600,5350));
                Player->SetActorEnableCollision(true);
                Player->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
                return;
            }
            if (!Player->GetCharacterMovement()->IsMovingOnGround() && World->GetTimeSeconds()-S.LandingStart<3) return;
            // Walk west across the x=16 seam between the two terrace chunks.
            if (!S.WalkStart) S.WalkStart=World->GetTimeSeconds();
            if (Player->GetActorLocation().X>1550 && World->GetTimeSeconds()-S.WalkStart<2)
            {
                Player->AddMovementInput(-FVector::ForwardVector);
                return;
            }
            S.Landed=Player->GetCharacterMovement()->IsMovingOnGround() && Player->GetActorLocation().X<=1550
                && FMath::Abs(Player->GetActorLocation().Z-5115)<15;
            Player->SetActorEnableCollision(false);
            Player->GetCharacterMovement()->StopMovementImmediately();
            Player->GetCharacterMovement()->SetMovementMode(MOVE_Flying);
            Player->SetActorLocation(FVector(2220,-28800,5676));
        }
        const FVector Top(5,-30650,11500);
        World->LineTraceSingleByChannel(Hit,Top,FVector(5,-30650,100),ECC_Visibility);
        const double Height=Hit.ImpactPoint.Z;
        FHitResult Left,Wall;
        S.Checks &= World->LineTraceSingleByChannel(Left,FVector(-5,-30650,11500),FVector(-5,-30650,100),ECC_Visibility);
        S.Checks &= World->LineTraceSingleByChannel(Wall,FVector(1600,-29600,5190),FVector(1600,-30600,5190),ECC_Visibility);
        const double Face=Wall.ImpactPoint.Y;
        auto& H=S.Heights;
        switch (S.Step)
        {
        case 0: H[0]=Height; S.Before=Committed; S.OtherSide=Left.ImpactPoint.Z; S.OriginalWall=Face; break;
        case 1:
            H[1]=Height;
            S.Before=Committed-S.Before;
            S.CutChunks=LastChunks;
            S.Checks &= S.OtherSide-Left.ImpactPoint.Z>80 && LastChunks==4;
            break;
        case 3: H[2]=Height; S.Checks &= FMath::Abs(S.OtherSide-Left.ImpactPoint.Z)<1; break;
        case 4: H[3]=Height; break;
        case 5: S.Checks &= Height>H[1]+50; break;
        case 6: S.Checks &= FMath::Abs(Height-H[1])<1; break;
        case 7: S.Checks &= FMath::Abs(Height-H[0])<1; break;
        case 8: S.Mined=Height; S.Checks &= Height<H[0]-10; break;
        case 9: S.Checks &= Height<S.Mined-10; break;
        case 10: S.Checks &= Height>S.Mined-10; break;
        case 11: S.Checks &= Face<S.OriginalWall-50; break;
        case 12: case 14: S.Checks &= FMath::Abs(Face-S.OriginalWall)<1; break;
        case 15: case 16: case 18:
            S.Checks &= S.Forest.Sites.Contains({45,-314}) && S.Forest.Sites[{45,-314}].Damage!=0 &&
                S.Forest.DamagedCount()==S.InitialDamage+1;
            break;
        case 17: case 19: S.Checks &= S.Forest.DamagedCount()==S.InitialDamage; break;
        case 13: S.Checks &= Face<S.OriginalWall-50; break;
        }
        UE_LOG(LogTemp,Display,TEXT("Verify step %d height %.2f wall %.2f pass %d"),S.Step,Height,Face,int(S.Checks));
        if (S.Step==(S.Native->Prefabs?19:14))
        {
            const bool Ok=S.Checks && S.Landed && S.Before==2 && H[1]>0 && H[0]-H[1]>80 && FMath::Abs(H[0]-H[2])<1 && FMath::Abs(H[1]-H[3])<1;
            FFileHelper::SaveStringToFile(FString::Printf(TEXT(R"({"pass":%s,"landed":%s,"tiles":%d,"chunks":%d,"heightsCm":[%.2f,%.2f,%.2f,%.2f]})"),
                Ok?TEXT("true"):TEXT("false"),S.Landed?TEXT("true"):TEXT("false"),S.Before,S.CutChunks,H[0],H[1],H[2],H[3]),*(S.Test/TEXT("edit.json")));
            FFileHelper::SaveStringToFile(FString::Printf(TEXT(R"({"trees":%d,"batches":%d,"initialDamage":%d,"readyMs":%.2f})"),
                S.TreeCount,S.Forest.Batches.Num(),S.InitialDamage,S.Arrival),*(S.Test/TEXT("forest.json")));
            FFileHelper::SaveStringToFile(S.TraceRows,*(S.Test/TEXT("edits.csv")));
            if(!S.Replay)
            {
                FScreenshotRequest::OnScreenshotRequestProcessed().AddLambda([]{ FPlatformMisc::RequestExit(false); });
                FScreenshotRequest::RequestScreenshot(S.Test/TEXT("Workshop.png"),false,false);
            }
        }
        else
        {
            constexpr A Sequence[]={A::Cut,A::Save,A::Undo,A::Load,A::Add,A::Undo,A::Undo,A::Mine,A::Mine,A::Place,A::Cut,A::Undo,A::Redo,A::Undo,A::Mine,A::Save,A::Undo,A::Load,A::Undo};
            if (S.Step>=14) S.Commands.Add(SdfCommand{Sequence[S.Step],{45.5f,85,-313.5f},{0,-1,0},nullptr,0,{},{}});
            else if (S.Step>=10) S.Commands.Add(SdfCommand{Sequence[S.Step],{16,51.9f,-296},{0,0,-1},nullptr,0,{},{}});
            else S.Commands.Add(SdfCommand{Sequence[S.Step],{.05f,115,-306.5f},{0,-1,0},nullptr,0,{},{}});
        }
        ++S.Step;
    }
    // Only touch the native cache after the serialized producer has drained.
    if(S.DistanceControl && S.Native->Session && S.Native->SetWindow)
        S.Native->SetWindow(S.Native->Session,Center.X,Center.Y,S.Radius);
    if (S.Staged.IsEmpty() && !S.Commands.IsEmpty() && S.Tiles.Contains(Center) && S.Promotions.IsEmpty()
        && !S.Frontier.NearPending())
    {
        SdfCommand Cmd=S.Commands[0];
        S.Commands.RemoveAt(0);
        TArray<FIntPoint> Keys;
        S.Tiles.GetKeys(Keys);
        TSet<FIntPoint> Coarse;
        if(S.CoarseTiles) for(const auto& Pair:S.Tiles) if(Pair.Value.Coarse) Coarse.Add(Pair.Key);
        Cmd.Hour=S.Lighting.Hour;
        Cmd.Paused=S.Lighting.Paused;
        S.PreviewPending=Cmd.Action==A::PreviewCut ? 1 : Cmd.Action==A::PreviewAdd ? 2 : 0;
        if (!S.PreviewPending) PreviewTool=0;
        S.Action=Cmd.Action;
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_EditDispatch);
        S.EditStart=S.PreviewPending ? 0 : FPlatformTime::Seconds();
        S.Editing=Async(EAsyncExecution::ThreadPool,[Native=S.Native,Cmd,File=S.Save,Eye,Pipeline=S.Pipeline,Keys=MoveTemp(Keys),Coarse=MoveTemp(Coarse)]
        {
            return RunEdit(Native,Cmd,File,Eye,Pipeline,Keys,Coarse);
        });
        if(S.Audit)
        {
            ++S.Audit->Dispatched;
            S.Audit->Event(TEXT("edit"),Center,S);
            if(S.Audit->Test==FStreamAudit::Finish)
            {
                S.Audit->Draining=true;
                FPlatformMisc::RequestExit(false);
            }
        }
        return;
    }
    if (Ready() || (S.DistanceControl && S.Tiles.Contains(Center) && S.Staged.Num()>=3)) return;
    // Prioritize only missing work. Never cull a requested tile or move the
    // collision-critical center behind a visible neighbor. Use the rendered
    // view, including its aspect constraint, instead of assuming a fixed FOV.
    FConvexVolume Frustum;
    FSceneViewProjectionData Projection;
    auto* Player=PC->GetLocalPlayer();
    const bool ViewOrder=S.Native->Play && Player && Player->ViewportClient &&
        Player->ViewportClient->Viewport && !FParse::Param(FCommandLine::Get(),TEXT("SdfDistanceOrder")) &&
        Player->GetProjectionData(Player->ViewportClient->Viewport,Projection);
    if(ViewOrder) GetViewFrustumBounds(Frustum,Projection.ComputeViewProjectionMatrix(),true);
    auto InView=[&](FIntPoint Key,uint16 Mask)
    {
        for(int N=0;N<16;++N) if(Mask & (1u<<N))
        {
            const FVector Origin((Key.X*4+N%4+.5)*1600.,(Key.Y*4+N/4+.5)*1600.,6400.);
            if(Frustum.IntersectBox(Origin,FVector(800.,800.,6400.))) return true;
        }
        return false;
    };
    double Best=DBL_MAX,Second=DBL_MAX;
    FIntPoint Next=Center,Other=Center;
    auto Consider=[&](FIntPoint Key)
    {
        const uint16 Mask=S.Mask(Key);
        if (!Mask || (!S.DistanceControl && S.Tiles.Contains(Key)) || S.Staged.Contains(Key)) return;
        // At an exact corner four centers tie. Prioritize the tile
        // containing the pawn, which gates collision and queued edits.
        double Distance = Key==Center ? 0. :
            FVector::DistSquared2D(Eye, FVector((Key.X+.5)*6400.,(Key.Y+.5)*6400.,0));
        const double WindowScore=FMath::Square((2.*S.Radius+2.)*6400.);
        if(ViewOrder && Key!=Center && !InView(Key,Mask)) Distance+=WindowScore;
        // Complete inner squares first so a memory reduction keeps a
        // playable area and doesn't require another burst of generation.
        if(S.DistanceControl && S.Radius>1)
            Distance+=2.*WindowScore*FHorizonQueue::Range(Key-Center);
        if(Distance<Best)
        {
            Second=Best; Other=Next;
            Best=Distance; Next=Key;
        }
        else if(Distance<Second) { Second=Distance; Other=Key; }
    };
    if(S.DistanceControl)
    {
        for(int Ring=0;Ring<=S.Radius && Second==DBL_MAX;++Ring)
            for(auto Key:S.Frontier.Rings[Ring]) Consider(Key);
    }
    else for(int Y=-S.Radius;Y<=S.Radius;++Y) for(int X=-S.Radius;X<=S.Radius;++X)
        Consider(Center+FIntPoint(X,Y));
    if (Best==DBL_MAX) return;
    const auto StreamTile=[Native=S.Native,Center,Local=S.LocalPhysics(),Detail=S.DistanceControl ? S.Detail : SdfMaxGenerationRadius]
        (FIntPoint Key,uint16 Mask,uint32 Held=0)
    {
        return MakeTile(Native,Key,Mask,true,nullptr,Held,Local,InLightWindow(Key,Center),
            !Local || InSimulationWindow(Key,Center),FHorizonQueue::Range(Key-Center)>Detail);
    };
    if(S.Audit) S.Audit->Dispatch(Next,Center,S);
    State->Dispatched = FPlatformTime::Seconds();
    // Keep the center (which gates input) on its own, and dispatch only
    // independent streaming work here. Edits still drain the entire queue.
    if(S.ReadAhead && S.Native->Play && Next!=Center && Second<DBL_MAX && S.Commands.IsEmpty() &&
       (!S.Native->Transfer || S.Native->TransferEdit))
    {
        if(S.Audit) S.Audit->Dispatch(Other,Center,S);
        auto First=MakeShared<TPromise<TSharedPtr<FTile>>>();
        S.Pending=First->GetFuture();
        S.Neighbor=Async(EAsyncExecution::ThreadPool,
            [StreamTile,Next,Other,First,NextMask=S.Mask(Next),OtherMask=S.Mask(Other)]
            {
                // Serialized access to the native session. Each tile owns
                // its converted mesh, tree descriptors and transfer slot.
                auto Tile=StreamTile(Next,NextMask);
                // The game thread can change the first slot's submitted
                // flag once the promise fires. Never probe that slot from
                // this worker, even if CUDA has signalled completion.
                const uint32 Held=Tile->Upload.Mask ? (1u<<Tile->Upload.Slot) : 0u;
                const bool Failed=!Tile->Error.IsEmpty();
                First->SetValue(Tile);
                if(Failed) return Tile;
                return StreamTile(Other,OtherMask,Held);
            });
    }
    else S.Pending=Async(EAsyncExecution::ThreadPool, [StreamTile,Next,Mask=S.Mask(Next)]
    {
        return StreamTile(Next,Mask);
    });
}

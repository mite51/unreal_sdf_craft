#include "SdfTerrain.h"
#include "DynamicRHI.h"
#include "PSOPrecache.h"
#include "LocalVertexFactory.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CoreDelegates.h"
#include "UObject/StrongObjectPtr.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Async/Async.h"
#include "Interfaces/IPluginManager.h"
#include "Modules/ModuleManager.h"

// One loader reference for the entire module. Device probes borrow it.
class FSdfTerrainModule : public IModuleInterface
{
public:
    void* Library = nullptr;
    TSharedFuture<int32> Device;
    double PrepareMs = 0;
    // The world takes over the material references on the first game tick.
    TStrongObjectPtr<UMaterialInterface> Ground, Trees;
    FGraphEventArray Requests;
    double RequestedAt=0, LoadMs=0, SubmitMs=0;
    int32 Factories=0;

    void PreparePipelines()
    {
        if (!IsComponentPSOPrecachingEnabled()) return;
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_PreparePipelines);
        const double Start=FPlatformTime::Seconds();
        Ground.Reset(LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Terrain/M_SolidTerrain.M_SolidTerrain")));
        Trees.Reset(LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Terrain/M_TreePrefab.M_TreePrefab")));
        if(!Ground || !Trees) return;
        RequestedAt=FPlatformTime::Seconds();
        LoadMs=(RequestedAt-Start)*1000.;

        // Mirror the movable components in Forest.cpp. On full GPU Scene
        // platforms an ISM can use the same local VF as a damaged tree.
        FPSOPrecacheParams Params;
        Params.SetMobility(EComponentMobility::Movable);
        Params.bStaticLighting=false;
        Params.bUsesIndirectLightingCache=false;
        auto Queue=[&](UMaterialInterface* Material,const FVertexFactoryType* VF)
        {
            if(!VF) return;
            TArray<FMaterialPSOPrecacheRequestID> Ids;
            Requests.Append(Material->PrecachePSOs(MakeArrayView(&VF,1),Params,EPSOPrecachePriority::High,Ids));
            ++Factories;
        };
        Queue(Ground.Get(),&FLocalVertexFactory::StaticType);
        Params.bCastShadow=!FParse::Param(FCommandLine::Get(),TEXT("SdfNoTreeShadows"));
        Queue(Trees.Get(),&FLocalVertexFactory::StaticType);
        if(DoesPlatformUseInstancedStaticMeshVertexFactory(GMaxRHIShaderPlatform))
            Queue(Trees.Get(),FVertexFactoryType::GetVFByName(FHashedName(TEXT("FInstancedStaticMeshVertexFactory"))));
        SubmitMs=(FPlatformTime::Seconds()-RequestedAt)*1000.;
    }

    virtual void StartupModule() override
    {
        const FString Path = IPluginManager::Get().FindPlugin(TEXT("SdfTerrain"))->GetBaseDir()
            / TEXT("Binaries/Win64/SdfCuda.dll");
        Library = FPlatformProcess::GetDllHandle(*Path);
        if (!Library || !GDynamicRHI || RHIGetInterfaceType() != ERHIInterfaceType::D3D12 ||
            !FApp::IsGame() || FParse::Param(FCommandLine::Get(), TEXT("SdfEmpty"))) return;
        FString Bench;
        if (!GIsEditor && !IsRunningCommandlet() &&
            !FParse::Value(FCommandLine::Get(),TEXT("SdfBench="),Bench) &&
            !FParse::Param(FCommandLine::Get(),TEXT("SdfProcedural")) &&
            !FParse::Param(FCommandLine::Get(),TEXT("SdfSharedMaterial")) &&
            !FParse::Param(FCommandLine::Get(),TEXT("SdfNoEarlyPSO")))
            FCoreDelegates::GetOnPostEngineInit().AddRaw(this,&FSdfTerrainModule::PreparePipelines);
        auto Prepare = reinterpret_cast<int (*)(void*)>(FPlatformProcess::GetDllExport(Library, TEXT("SdfPrepare")));
        void* NativeDevice = GDynamicRHI->RHIGetNativeDevice();
        if (Prepare && NativeDevice)
        {
            Device = Async(EAsyncExecution::Thread, [this, Prepare, NativeDevice]
            {
                const double Start = FPlatformTime::Seconds();
                const int32 Index = Prepare(NativeDevice);
                PrepareMs = (FPlatformTime::Seconds()-Start)*1000.;
                return Index;
            }).Share();
            SdfTerrain::StartLaunchTile(Library,Device);
        }
    }
    virtual void ShutdownModule() override
    {
        FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
        SdfTerrain::DrainLaunchTile();
        if (Device.IsValid()) Device.Wait();
        if (Library) FPlatformProcess::FreeDllHandle(Library);
        Library = nullptr;
    }
};

IMPLEMENT_MODULE(FSdfTerrainModule, SdfTerrain)

FString SdfTerrain::TakePipelineStats(double StreamStart,FGraphEventArray& OutRequests)
{
    auto& M=FModuleManager::GetModuleChecked<FSdfTerrainModule>(TEXT("SdfTerrain"));
    int32 Pending=0;
    for(const auto& Task:M.Requests) if(Task && !Task->IsComplete()) ++Pending;
    const double Lead=M.RequestedAt ? (StreamStart-M.RequestedAt)*1000. : 0.;
    FString Result=FString::Printf(TEXT(R"({"loadMs":%.3f,"submitMs":%.3f,"leadMs":%.3f,"factories":%d,"events":%d,"pending":%d})"),
        M.LoadMs,M.SubmitMs,Lead,M.Factories,M.Requests.Num(),Pending);
    OutRequests=MoveTemp(M.Requests);
    M.Ground.Reset();
    M.Trees.Reset();
    M.RequestedAt=M.LoadMs=M.SubmitMs=0;
    M.Factories=0;
    return Result;
}

void* SdfTerrain::LibraryHandle()
{
    return FModuleManager::GetModuleChecked<FSdfTerrainModule>(TEXT("SdfTerrain")).Library;
}

static int32 CallDeviceFunction(const TCHAR* Name)
{
    if (!GDynamicRHI || RHIGetInterfaceType() != ERHIInterfaceType::D3D12) return INDEX_NONE;
    void* Library = SdfTerrain::LibraryHandle();
    if (!Library) return INDEX_NONE;
    using FFindDevice = int (*)(void*);
    auto Find = reinterpret_cast<FFindDevice>(FPlatformProcess::GetDllExport(Library, Name));
    const int32 Index = Find ? Find(GDynamicRHI->RHIGetNativeDevice()) : INDEX_NONE;
    return Index;
}

int32 SdfTerrain::FindCudaDevice()
{
    return CallDeviceFunction(TEXT("SdfCudaDevice"));
}

int32 SdfTerrain::ProbeSharing()
{
    return CallDeviceFunction(TEXT("SdfProbe"));
}



TSharedFuture<int32> SdfTerrain::PreparedDevice()
{
    return FModuleManager::GetModuleChecked<FSdfTerrainModule>(TEXT("SdfTerrain")).Device;
}

double SdfTerrain::PreparationMs()
{
    auto& Module = FModuleManager::GetModuleChecked<FSdfTerrainModule>(TEXT("SdfTerrain"));
    return Module.Device.IsValid() && Module.Device.IsReady() ? Module.PrepareMs : 0;
}

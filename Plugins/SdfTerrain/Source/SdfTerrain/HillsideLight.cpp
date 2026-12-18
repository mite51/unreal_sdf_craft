#include "HillsideLight.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

namespace
{
template<class T> T* AttachLightPart(AActor* Root)
{
    auto* C=NewObject<T>(Root);
    Root->AddInstanceComponent(C);
    C->SetMobility(EComponentMobility::Movable);
    return C;
}
FVector Mount(const SdfLamp& L) { return FVector(L.X,L.Z,L.Y)*100; }
FVector Tip(const SdfLamp& L) { return Mount(L)+FVector(L.Nx,L.Nz,L.Ny)*40+FVector(0,0,35); }
Cave::Seed Source(const SdfLamp& L)
{
    auto P=Tip(L)/100;
    return {FMath::FloorToInt32(P.X),FMath::FloorToInt32(P.Y),FMath::FloorToInt32(P.Z)};
}
}

void FHillsideLight::Start(AActor* Root,UMaterialInstanceDynamic* Mat,UDirectionalLightComponent* Day,USkyLightComponent* Ambient)
{
    Terrain=Mat;
    Sun=Day;
    Sky=Ambient;
    Moon=AttachLightPart<UDirectionalLightComponent>(Root);
    Moon->SetAtmosphereSunLightIndex(1);
    Moon->SetAtmosphereSunLight(true);
    Moon->SetLightColor(FLinearColor(.38f,.55f,1.f));
    Moon->RegisterComponent();
    Fog=AttachLightPart<UExponentialHeightFogComponent>(Root);
    Fog->SetFogDensity(.012f);
    Fog->SetStartDistance(1800);
    Fog->SetWorldLocation(FVector(0,0,4000));
    Fog->RegisterComponent();
    Exposure=AttachLightPart<UPostProcessComponent>(Root);
    Exposure->bUnbound=true;
    auto& P=Exposure->Settings;
    P.bOverride_AutoExposureMethod=true;
    P.AutoExposureMethod=AEM_Manual;
    P.bOverride_AutoExposureApplyPhysicalCameraExposure=true;
    P.AutoExposureApplyPhysicalCameraExposure=false;
    P.bOverride_AutoExposureBias=true;
    P.AutoExposureBias=1.35f;
    P.bOverride_AmbientOcclusionIntensity=true;
    P.AmbientOcclusionIntensity=.48f;
    P.bOverride_BloomIntensity=true;
    P.BloomIntensity=.2f;
    P.bOverride_DepthOfFieldFocalDistance=true;
    P.DepthOfFieldFocalDistance=0;
    P.bOverride_DepthOfFieldFstop=true;
    P.DepthOfFieldFstop=1.4f;
    P.bOverride_ColorGain=true;
    Exposure->RegisterComponent();
    auto* Volume=AttachLightPart<UVolumetricCloudComponent>(Root);
    Clouds=UMaterialInstanceDynamic::Create(LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Terrain/M_CloudClock.M_CloudClock")),Root);
    Volume->SetMaterial(Clouds);
    Volume->SetViewSampleCountScale(.5f);
    Volume->SetShadowViewSampleCountScale(.4f);
    Volume->RegisterComponent();
    Sun->bCastCloudShadows=!FParse::Param(FCommandLine::Get(),TEXT("SdfNoCloudShadows"));
    Sun->CloudShadowStrength=.39f;
    // Screen-space contact rays flicker where the water crosses the bank.
    // Keep the continuous celestial clock and use the directional shadow maps.
    Sun->ContactShadowLength=0.f;
    Sun->MarkRenderStateDirty();
    Atlas=UTexture2D::CreateTransient(3072,1536,PF_R8G8);
    Atlas->SRGB=false;
    Atlas->Filter=TF_Nearest;
    Atlas->UpdateResource();
    Mat->SetTextureParameterValue(TEXT("LightMap"),Atlas);
    Mat->SetScalarParameterValue(TEXT("FieldEnabled"),1);
    for(int I=0;I<3;I++)
    {
        auto* Point=AttachLightPart<UPointLightComponent>(Root);
        Point->SetAttenuationRadius(530);
        Point->SetLightColor(FLinearColor(1,.34f,.08f));
        Point->SetCastShadows(true);
        Point->ContactShadowLength=.04f;
        Point->SetVisibility(false);
        Point->RegisterComponent();
        Highlights.Add(Point);
    }
}

void FHillsideLight::Update(const SdfResult& Result)
{
    if(!Result.Valid || (Lamps.Num()==Result.LampCount &&
        (!Result.LampCount || !FMemory::Memcmp(Lamps.GetData(),Result.Lamps,sizeof(SdfLamp)*Result.LampCount)))) return;
    auto Dirty=[&](){
        for(auto& L:Lamps)
        {
            auto P=Source(L);
            Cave::Key K{P.x>>4,P.y>>4};
            auto It=Field.live.find(K);
            if(It!=Field.live.end()) Field.change(K,It->second);
        }
    };
    Dirty();
    Lamps.Reset();
    Lamps.Append(Result.Lamps,Result.LampCount);
    Dirty();
    Refresh=true;
}

void FHillsideLight::Flush(AActor* Root)
{
    if(!Atlas || (Field.dirty.empty() && !Refresh && !AtlasMoved)) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_LightFlush);
    if(Refresh)
    {
        TArray<SdfLamp> Visible;
        Field.sources.clear();
        for(auto& L:Lamps)
        {
            auto P=Source(L);
            Field.sources.push_back(P);
            if(LoadedChunks.Contains({P.x>>4,P.y>>4})) Visible.Add(L);
        }
        const bool RebuildProps=Visible.Num()!=VisibleLamps.Num() || (!Visible.IsEmpty() &&
           FMemory::Memcmp(Visible.GetData(),VisibleLamps.GetData(),Visible.Num()*sizeof(SdfLamp)));
        if(RebuildProps)
        {
            for(auto* C:Props) C->DestroyComponent();
            Props.Reset();
            Flames.Reset();
            VisibleLamps=MoveTemp(Visible);
        }
        if(RebuildProps) for(auto& L:VisibleLamps)
        {
            const auto A=Mount(L),B=Tip(L);
            Flames.Add(B);
            for(int I=0;I<2;I++)
            {
                auto* Mesh=AttachLightPart<UStaticMeshComponent>(Root);
                Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,I?TEXT("/Engine/BasicShapes/Sphere.Sphere"):TEXT("/Engine/BasicShapes/Cylinder.Cylinder")));
                Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Mesh->SetCastShadow(false);
                Mesh->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,I?TEXT("/Game/Terrain/M_Ember.M_Ember"):TEXT("/Game/Terrain/M_Handle.M_Handle")));
                Mesh->SetWorldLocation(I?B:(A+B)*.5);
                if(!I) Mesh->SetWorldRotation(FRotationMatrix::MakeFromZ(B-A).Rotator());
                Mesh->SetWorldScale3D(I?FVector(.13,.13,.22):FVector(.075,.075,(B-A).Size()*.01));
                Mesh->RegisterComponent();
                Props.Add(Mesh);
            }
            auto* Embers=AttachLightPart<UNiagaraComponent>(Root);
            Embers->SetAsset(LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/Terrain/NS_Embers.NS_Embers")));
            Embers->SetWorldLocation(B);
            Embers->SetWorldScale3D(FVector(.12));
            Embers->RegisterComponent();
            Props.Add(Embers);
        }
        Refresh=false;
    }
    // The same world chunk always maps to the same toroidal slot. Only
    // upload dirty or newly exposed pages, even when a whole row retires.
    auto InWindow=[](Cave::Key K,FIntPoint Center)
    {
        return K.first>=(Center.X-1)*4 && K.first<(Center.X+2)*4 &&
               K.second>=(Center.Y-1)*4 && K.second<(Center.Y+2)*4;
    };
    TArray<Cave::Key> Pages;
    for(auto K:Field.dirty) if(InWindow(K,AtlasTile)) Pages.Add(K);
    if(AtlasMoved)
        for(int Y=(AtlasTile.Y-1)*4;Y<(AtlasTile.Y+2)*4;++Y)
            for(int X=(AtlasTile.X-1)*4;X<(AtlasTile.X+2)*4;++X)
                if(!InWindow({X,Y},UploadedTile) && !Field.dirty.count({X,Y})) Pages.Emplace(X,Y);
    Field.solve();
    for(auto K:Pages)
    {
        auto Found=Field.live.find(K);
        if(Found==Field.live.end()) continue;
        auto* Brick=Found->second;
        auto* Bytes=new uint8[sizeof(Brick->cells)];
        const uint8 U=(K.first&15)<<4,V=(K.second&15)<<4;
        for(int I=0;I<Cave::Brick::Count;I++)
        {
            Bytes[I*2]=U|Brick->cells[I].sky;
            Bytes[I*2+1]=V|Brick->cells[I].torch;
        }
        auto* Region=new FUpdateTextureRegion2D(((K.first%12+12)%12)*256,((K.second%12+12)%12)*128,0,0,256,128);
        Atlas->UpdateTextureRegions(0,1,Region,512,2,Bytes,[](uint8* Data,const FUpdateTextureRegion2D* R){delete[] Data; delete R;});
    }
    UploadedTile=AtlasTile;
    AtlasMoved=false;
}

void FHillsideLight::SetPhoto(bool On)
{
    if(Photo==On) return;
    if(On) WasPaused=Paused;
    Paused=On || WasPaused;
    Photo=On;
    IConsoleManager::Get().FindConsoleVariable(TEXT("r.DepthOfFieldQuality"))->Set(On?2:0,ECVF_SetByCode);
}

void FHillsideLight::Camera(bool Submerged,float Dt)
{
    if(!Exposure) return;
    auto& P=Exposure->Settings;
    if(Underwater!=Submerged)
    {
        Underwater=Submerged;
        Fog->SetFogDensity(Submerged?2.8f:.012f);
        Fog->SetStartDistance(Submerged?0:1800);
        Fog->SetFogHeightFalloff(Submerged?.01f:.2f);
        Fog->SetFogInscatteringColor(Submerged?FLinearColor(.005f,.15f,.17f):FLinearColor::Black);
        P.ColorGain=Submerged?FVector4(.50,1.04,1.08,1.):FVector4(1,1,1,1);
    }
    Focus=FMath::FInterpTo(Focus,Goal,Dt,8.f);
    P.DepthOfFieldFocalDistance=Photo?Focus:0.f;
}

void FHillsideLight::Tick(AActor* Root,FVector Eye,float Dt)
{
    if(!Atlas) return;
    if(!Paused)
    {
        Hour=FMath::Fmod(Hour+Dt/60.f,24.f);
        Wind+=Dt;
    }
    Clouds->SetScalarParameterValue(TEXT("WindSeconds"),Wind);
    const double Phase=(Hour-12)*UE_PI/12;
    const double Solar=FMath::Cos(Phase);
    const float Day=FMath::Clamp(float(Solar*3),0.f,1.f);
    const float Moonlight=FMath::Clamp(float(-Solar*3),0.f,1.f);
    const FVector Ray=FRotator(0,-55,0).RotateVector(FVector(.743*Solar,FMath::Sin(Phase),-.669*Solar));
    Sun->SetWorldRotation(Ray.Rotation());
    Moon->SetWorldRotation((-Ray).Rotation());
    Sun->SetLightColor(FMath::Lerp(FLinearColor(1,.34f,.15f),FLinearColor::White,Day*Day));
    Sun->SetIntensity(4.2f*Day);
    Moon->SetIntensity(.52f*Moonlight);
    Sky->SetIntensity(.36f+1.2f*Day);
    // End the warm surface glow at the horizon. Fading it after sunset
    // used to remove more light than the rising moon added.
    const float Twilight=FMath::SmoothStep(0.f,.16f,float(Solar))*(1.f-FMath::SmoothStep(.16f,.42f,float(Solar)));
    // Keep some sky fill at the horizon so the ground remains readable.
    // The moon lifts this floor even where its direct light is blocked.
    const float SkyFill=FMath::Lerp(.15f,1.f,Day)+.15f*Moonlight;
    for(auto* Surface:{Terrain,Foliage,Distant,Grass}) if(Surface)
    {
        Surface->SetScalarParameterValue(TEXT("Daylight"),SkyFill);
        Surface->SetScalarParameterValue(TEXT("Twilight"),Twilight);
    }
    Flames.Sort([Eye](auto A,auto B){return FVector::DistSquared(A,Eye)<FVector::DistSquared(B,Eye);});
    for(int I=0;I<Highlights.Num();I++)
    {
        auto* Light=Highlights[I];
        bool Active=Flames.IsValidIndex(I) && FVector::DistSquared(Flames[I],Eye)<1800*1800;
        Light->SetVisibility(Active);
        if(Active)
        {
            Light->SetWorldLocation(Flames[I]);
            Light->SetIntensity(520.f+24.f*FMath::Sin(13*Wind+I));
        }
    }
}

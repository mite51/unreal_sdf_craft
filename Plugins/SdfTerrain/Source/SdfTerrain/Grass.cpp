#include "Grass.h"
#include "SdfRenderData.h"
#include "SdfBasin.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace {
TAutoConsoleVariable<int32> Enabled(TEXT("sdf.Grass"),1,TEXT("Instanced ground grass: 0 off, 1 on."));
TAutoConsoleVariable<int32> Style(TEXT("sdf.GrassStyle"),-1,TEXT("-1 natural patches, 0 short, 1 medium, 2 long."));
TAutoConsoleVariable<float> Distance(TEXT("sdf.GrassDistance"),80,TEXT("Grass visibility in metres (10-160)."));
TAutoConsoleVariable<float> Density(TEXT("sdf.GrassDensity"),1,TEXT("Grass density multiplier (0-1)."));
TAutoConsoleVariable<float> LODScale(TEXT("sdf.GrassLODScale"),5,TEXT("Grass detail distance multiplier (1-32). 1 restores the original transition. Visibility is controlled separately by sdf.GrassDistance (metres)."));

UStaticMesh* MakeGrass(UObject* Outer,UMaterialInterface* Material,int StyleIndex) {
    const float Height[]={18,42,85};
    auto* Mesh=NewObject<UStaticMesh>(Outer,NAME_None,RF_Transient);
    auto Render=MakeUnique<FStaticMeshRenderData>();
    Render->AllocateLODResources(2);
    FBox Bounds(ForceInit);
    for(int L=0;L<2;++L) {
        auto& R=Render->LODResources[L];
        auto& V=R.VertexBuffers;
        TArray<FVector3f> Points,Normals;
        TArray<FVector2f> UV,Blade;
        TArray<FColor> Colors;
        TArray<uint32> Indices;
        const int Blades=L ? 5 : 28;
        for(int I=0;I<Blades;++I) {
            FRandomStream Random(173+I*7919+StyleIndex*101);
            const float Angle=I*2.39996323f+Random.FRandRange(-.45f,.45f);
            FVector3f Out(FMath::Cos(Angle),FMath::Sin(Angle),0),Across(-Out.Y,Out.X,0);
            FVector3f Root=Out*Random.FRandRange(1,22);
            const float H=Height[StyleIndex]*Random.FRandRange(.65f,1.12f);
            const float Bend=H*Random.FRandRange(.18f,.55f);
            const float Width=(StyleIndex==0 ? .8f : StyleIndex==1 ? .95f : 1.3f)*Random.FRandRange(.7f,1.3f);
            const uint32 Start=Points.Num();
            auto Vertex=[&](float T,float Side,float W) {
                Points.Add(Root+Out*(Bend*T*T)+FVector3f(0,0,H*T)+Across*(Side*W));
                Normals.Add((Out*.25f+FVector3f(0,0,1)).GetSafeNormal());
                UV.Add({Side*.5f+.5f,T}); Blade.Add({H,Random.GetInitialSeed()*.0001f});
                float Tone=Random.FRandRange(.85f,1.15f);
                FLinearColor Base=FMath::Lerp(FLinearColor(.045f,.105f,.018f),FLinearColor(.30f,.43f,.095f),T);
                Colors.Add((Base*Tone).ToFColor(false));
            };
            Vertex(0,-1,Width); Vertex(0,1,Width);
            Vertex(.55f,-1,Width*.7f); Vertex(.55f,1,Width*.7f); Vertex(1,0,0);
            Indices.Append({Start,Start+2,Start+1,Start+1,Start+2,Start+3,Start+2,Start+4,Start+3});
        }
        V.PositionVertexBuffer.Init(Points.Num());
        V.StaticMeshVertexBuffer.Init(Points.Num(),2);
        V.ColorVertexBuffer.Init(Points.Num());
        for(int I=0;I<Points.Num();++I) {
            V.PositionVertexBuffer.VertexPosition(I)=Points[I];
            FVector N(Normals[I]),T,B; N.FindBestAxisVectors(T,B);
            V.StaticMeshVertexBuffer.SetVertexTangents(I,FVector3f(T),FVector3f(N^T),FVector3f(N));
            V.StaticMeshVertexBuffer.SetVertexUV(I,0,UV[I]);
            V.StaticMeshVertexBuffer.SetVertexUV(I,1,Blade[I]);
            V.ColorVertexBuffer.VertexColor(I)=Colors[I];
            if(!L) Bounds+=FVector(Points[I]);
        }
        R.IndexBuffer.SetIndices(Indices,EIndexBufferStride::AutoDetect);
        R.bHasColorVertexData=true; R.bBuffersInlined=true;
        auto& Section=R.Sections.AddDefaulted_GetRef();
        Section.MaterialIndex=0; Section.NumTriangles=Indices.Num()/3;
        Section.FirstIndex=Section.MinVertexIndex=0; Section.MaxVertexIndex=Points.Num()-1;
        Section.bEnableCollision=false; Section.bCastShadow=false;
    }
    Render->Bounds=FBoxSphereBounds(Bounds.ExpandBy(18));
    Render->ScreenSize[0].Default=1;
    Render->ScreenSize[1].Default=.015f;
    Mesh->bSupportRayTracing=false;
    Mesh->GetStaticMaterials().Add(FStaticMaterial(Material));
    Mesh->GetStaticMaterials()[0].UVChannelData=FMeshUVChannelInfo(100.f);
    Mesh->SetRenderData(MoveTemp(Render)); Mesh->CalculateExtendedBounds();
    Mesh->CreateBodySetup(); Mesh->InitResources();
    return Mesh;
}

int PatchStyle(FVector P) {
    // Several broad waves form connected meadows, rather than a salt-and-pepper
    // mix of heights. A little fine variation softens their borders.
    float X=P.X*.01f,Y=P.Y*.01f;
    float Meadow=.5f+.22f*FMath::Sin(X*.13f+Y*.09f)+.18f*FMath::Sin(Y*.21f-X*.08f);
    return Meadow<.37f ? 0 : Meadow>.64f ? 2 : 1;
}
}

void FGrassScene::FPatch::Clear() {
    for(auto*& Batch:Batches) if(Batch) { Batch->DestroyComponent(); Batch=nullptr; }
}
void FGrassScene::Remove(FIntPoint Key) {
    if(auto* Patch=Patches.Find(Key)) Patch->Clear();
    Patches.Remove(Key);
}
void FGrassScene::Clear() {
    for(auto& Pair:Patches) Pair.Value.Clear();
    Patches.Reset();
}
int FGrassScene::Instances() const {
    int Count=0;
    for(const auto& Pair:Patches) for(auto* C:Pair.Value.Batches) if(C) Count+=C->GetInstanceCount();
    return Count;
}
bool FGrassScene::NearestClump(FVector Point,FVector& Location) const {
    double Best=TNumericLimits<double>::Max();
    for(const auto& Pair:Patches) for(auto* C:Pair.Value.Batches) if(C)
        for(int I=0;I<C->GetInstanceCount();++I) {
            FTransform T; C->GetInstanceTransform(I,T,true);
            double D=FVector::DistSquared2D(T.GetLocation(),Point);
            if(D<Best) { Best=D; Location=T.GetLocation(); }
        }
    return Best<TNumericLimits<double>::Max();
}

void FGrassScene::Update(AActor* Owner,FVector Eye,const TArray<FGrassChunk>& Chunks) {
    TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_Grass);
    const int CurrentStyle=FMath::Clamp(Style.GetValueOnGameThread(),-1,2);
    const float CurrentDensity=FMath::Clamp(Density.GetValueOnGameThread(),0.f,1.f);
    const float CurrentLODScale=FMath::Clamp(LODScale.GetValueOnGameThread(),1.f,32.f);
    const float Range=FMath::Clamp(Distance.GetValueOnGameThread(),10.f,160.f)*100;
    const int Signature=CurrentStyle+int(CurrentDensity*100)*4+int(Range)*404;
    if(Signature!=LastStyle) { Clear(); LastStyle=Signature; }
    if(!Enabled.GetValueOnGameThread() || FParse::Param(FCommandLine::Get(),TEXT("SdfNoGrass"))) { Clear(); return; }
    if(CurrentLODScale!=LastLODScale) {
        for(auto& Pair:Patches) for(auto* Batch:Pair.Value.Batches)
            if(Batch) Batch->SetLODDistanceScale(CurrentLODScale);
        LastLODScale=CurrentLODScale;
        UE_LOG(LogTemp,Display,TEXT("Grass detail scale %.2fx; visibility %.0f m (sdf.GrassDistance)"),CurrentLODScale,Range*.01f);
    }
    if(!Meshes[0].IsValid()) {
        auto* Base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Terrain/M_Grass.M_Grass"));
        if(!Base) return;
        Material.Reset(UMaterialInstanceDynamic::Create(Base,Owner));
        for(int I=0;I<3;++I) Meshes[I].Reset(MakeGrass(Owner,Material.Get(),I));
    }
    TSet<FIntPoint> Wanted;
    TArray<const FGrassChunk*> Nearby;
    for(const auto& Chunk:Chunks) {
        const FVector Center(Chunk.Key.X*1600.+800,Chunk.Key.Y*1600.+800,Eye.Z);
        if(FVector::DistSquared2D(Center,Eye)>FMath::Square(Range+1200)) continue;
        Wanted.Add(Chunk.Key); Nearby.Add(&Chunk);
    }
    for(auto It=Patches.CreateIterator();It;++It) if(!Wanted.Contains(It.Key())) { It.Value().Clear(); It.RemoveCurrent(); }
    Nearby.Sort([&](const FGrassChunk& A,const FGrassChunk& B) {
        return FVector::DistSquared2D(FVector(A.Key.X,A.Key.Y,0)*1600,Eye)<
               FVector::DistSquared2D(FVector(B.Key.X,B.Key.Y,0)*1600,Eye);
    });
    int Built=0;
    for(const FGrassChunk* Chunk:Nearby) {
        auto* Existing=Patches.Find(Chunk->Key);
        if(Existing && Existing->Revision.Pin()==Chunk->Data) continue;
        // A changed patch is removed immediately so a cut can never leave
        // stale grass suspended while replacement batches wait their turn.
        if(Existing) Remove(Chunk->Key);
        if(Built>=3) continue;
        ++Built;
        auto& Patch=Patches.Add(Chunk->Key); Patch.Revision=Chunk->Data;
        TArray<FTransform> Instances[3];
        for(const auto& Seed:Chunk->Data->Grass) {
            if(SdfGrass::unit(SdfGrass::hash(int(Seed.Hash),0,151))>CurrentDensity) continue;
            FVector P=Chunk->Origin+FVector(Seed.X,Seed.Y,Seed.Z)*100;
            bool Wet=false;
            for(int Page=0;Page<2;++Page) {
                const auto Pool=FSdfBasin::ForPage(Page);
                Wet|=P.Z<Pool.Origin.Z+8 && P.X>=Pool.Origin.X && P.Y>=Pool.Origin.Y &&
                    P.X<Pool.Origin.X+Pool.Width*20 && P.Y<Pool.Origin.Y+Pool.Height*20;
            }
            if(Wet) continue;
            FHitResult Hit;
            FCollisionQueryParams Query(SCENE_QUERY_STAT(GrassSupport),false);
            if(Owner->GetWorld()->LineTraceSingleByChannel(Hit,P+FVector(0,0,110),P+FVector(0,0,3),ECC_Visibility,Query)) continue;
            FRandomStream Random(int(Seed.Hash));
            FVector Normal(-Seed.SlopeX,-Seed.SlopeY,1);
            FQuat Tilt=FQuat::FindBetweenNormals(FVector::UpVector,Normal.GetSafeNormal());
            FQuat Turn(FVector::UpVector,Random.FRandRange(0,2*PI));
            int Type=CurrentStyle>=0 ? CurrentStyle : Seed.Coverage<.65f ? 0 : PatchStyle(P);
            float Scale=Random.FRandRange(.80f,1.20f);
            Instances[Type].Emplace(Tilt*Turn,P-FVector(0,0,4),FVector(Scale));
        }
        for(int I=0;I<3;++I) if(!Instances[I].IsEmpty()) {
            auto* C=NewObject<UHierarchicalInstancedStaticMeshComponent>(Owner,NAME_None,RF_Transient);
            Owner->AddInstanceComponent(C); C->SetMobility(EComponentMobility::Movable);
            C->SetCollisionEnabled(ECollisionEnabled::NoCollision); C->SetCanEverAffectNavigation(false);
            C->SetCastShadow(false); C->SetVisibleInRayTracing(false);
            C->SetAffectDistanceFieldLighting(false); C->SetAffectDynamicIndirectLighting(false);
            C->SetStaticMesh(Meshes[I].Get()); C->SetCullDistances(int(Range*.72f),int(Range));
            C->SetLODDistanceScale(CurrentLODScale);
            C->bAutoRebuildTreeOnInstanceChanges=false;
            C->AddInstances(Instances[I],false,true,false);
            C->RegisterComponent(); C->BuildTreeIfOutdated(true,true);
            Patch.Batches[I]=C;
        }
    }
}

#include "Forest.h"
#include "SdfTracing.h"
#include "SdfLumen.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "Async/ParallelFor.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "SdfCoordinates.h"

FTreeGeometry::FTreeGeometry(const SdfTree& Tree,bool BuildLumen)
{
    Render=MakeUnique<FStaticMeshRenderData>();
    // Bushes and small saplings have very few cards. Retain their full
    // silhouette instead of dropping two in three cards at a single switch.
    const int Levels=Tree.Damage || Tree.Height<=3.f ? 1 :
        (FParse::Param(FCommandLine::Get(),TEXT("SdfFullBranches")) ? 2 : 3);
    Render->AllocateLODResources(Levels);
    FBox Bounds(ForceInit);
    for (int L=0;L<Levels;++L)
    {
        const auto& View=L ? Tree.Far : Tree.Near;
        auto& Resource=Render->LODResources[L];
        auto& V=Resource.VertexBuffers;
        TArray<int32> Map;
        Map.Init(-1,View.VertexCount);
        TArray<uint32> Source,Indices;
        // Preserve complete leaf cards and the original species silhouette.
        // At long range merge wood vertices within a subpixel grid cell.
        TMap<FIntVector,int32> Clusters;
        Indices.Reserve(View.IndexCount);
        for (int I=0;I<View.IndexCount;++I)
        {
            const auto Index=View.Indices[I];
            if (Map[Index]<0)
            {
                const auto& Point=View.Vertices[Index];
                int32 Remapped=Source.Num();
                if(L==2 && Point.Layers[0]<6)
                {
                    const auto* P=Point.Position;
                    const FIntVector Cell(FMath::RoundToInt(P[0]*6),FMath::RoundToInt(P[1]*6),FMath::RoundToInt(P[2]*6));
                    Remapped=Clusters.FindOrAdd(Cell,Remapped);
                }
                if(Remapped==Source.Num()) Source.Add(Index);
                Map[Index]=Remapped;
            }
            Indices.Add(Map[Index]);
            if(L==2 && I%3==2 && (Indices.Last()==Indices.Last(1) || Indices.Last()==Indices.Last(2) ||
                Indices.Last(1)==Indices.Last(2))) Indices.SetNum(Indices.Num()-3,EAllowShrinking::No);
        }
        V.PositionVertexBuffer.Init(Source.Num());
        V.StaticMeshVertexBuffer.Init(Source.Num(),4);
        V.ColorVertexBuffer.Init(Source.Num());
        for (int I=0;I<Source.Num();++I)
        {
            const auto& P=View.Vertices[Source[I]];
            FVector3f Position(P.Position[0],P.Position[2],P.Position[1]);
            Position*=100.f;
            V.PositionVertexBuffer.VertexPosition(I)=Position;
            if (!L) Bounds+=FVector(Position);
            FVector N=FVector(P.Normal[0],P.Normal[2],P.Normal[1]).GetSafeNormal(),T,B;
            N.FindBestAxisVectors(T,B);
            V.StaticMeshVertexBuffer.SetVertexTangents(I,FVector3f(T),FVector3f(N^T),FVector3f(N));
            V.StaticMeshVertexBuffer.SetVertexUV(I,0,FVector2f(P.UV[0],P.UV[1]));
            V.StaticMeshVertexBuffer.SetVertexUV(I,1,FVector2f(P.Layers[0],8));
            V.StaticMeshVertexBuffer.SetVertexUV(I,2,FVector2f(P.Layers[2],P.Layers[3]));
            V.StaticMeshVertexBuffer.SetVertexUV(I,3,FVector2f::ZeroVector);
            // Species tint only. Sun direction is supplied by Unreal.
            auto Tint=[&](int C){return uint8(FMath::Clamp(Tree.Tint[C]*128.f,0.f,255.f));};
            V.ColorVertexBuffer.VertexColor(I)=P.Layers[0]>=6 ? FColor(Tint(0),Tint(1),Tint(2),255) :
                FColor(P.Blend[0],P.Blend[1],P.Blend[2],255);
        }
        for (int I=0;I<Indices.Num();I+=3)
        {
            auto& Pos=V.PositionVertexBuffer;
            const auto A=Indices[I],B=Indices[I+1],C=Indices[I+2];
            const auto Cross=(Pos.VertexPosition(B)-Pos.VertexPosition(A))^(Pos.VertexPosition(C)-Pos.VertexPosition(A));
            const auto& N=View.Vertices[Source[A]].Normal;
            if ((Cross|FVector3f(N[0],N[2],N[1]))>0) Swap(Indices[I+1],Indices[I+2]);
        }
        if (!L && BuildLumen && !Indices.IsEmpty()) FSdfLumen::BuildTree(Resource,Indices,Bounds);
        Resource.IndexBuffer.SetIndices(Indices,EIndexBufferStride::AutoDetect);
        Resource.bHasColorVertexData=true;
        Resource.bBuffersInlined=true;
        FStaticMeshSection& Section=Resource.Sections.AddDefaulted_GetRef();
        Section.MaterialIndex=0;
        Section.FirstIndex=Section.MinVertexIndex=0;
        Section.MaxVertexIndex=Source.Num()-1;
        Section.NumTriangles=Indices.Num()/3;
        Section.bEnableCollision=false;
        Section.bCastShadow=true;
    }
    Render->Bounds=FBoxSphereBounds(Bounds);
    Render->ScreenSize[0].Default=1.f;
    if (Levels>=2)
    {
        const float RangeCm=FMath::Max(6500.f,Tree.Height*400.f);
        Render->ScreenSize[1].Default=FMath::Clamp(float(Render->Bounds.SphereRadius)/RangeCm,.005f,.16f);
        if(Levels==3) Render->ScreenSize[2].Default=FMath::Min(.5f*Render->ScreenSize[1].Default,
            float(Render->Bounds.SphereRadius)/50000.f);
    }
}

UStaticMesh* FTreeGeometry::Install(UObject* Outer,UMaterialInterface* Material)
{
    auto* Mesh=NewObject<UStaticMesh>(Outer,NAME_None,RF_Transient);
    Mesh->GetStaticMaterials().Add(FStaticMaterial(Material));
    Mesh->GetStaticMaterials()[0].UVChannelData=FMeshUVChannelInfo(100.f);
    Mesh->bSupportRayTracing=SdfHardwareLumen();
#if RHI_RAYTRACING
    if(Mesh->bSupportRayTracing) Render->InitializeRayTracingRepresentationFromRenderingLODs();
#endif
    Mesh->SetRenderData(MoveTemp(Render));
    Mesh->CalculateExtendedBounds();
    Mesh->CreateBodySetup();
    Mesh->InitResources();
    return Mesh;
}

void FForestWorker::Convert(const SdfTree* Trees,int Count,TArray<FTreeSite>& Out,bool BuildLumen)
{
    TArray<int> Pending;
    Out.SetNum(Count);
    for (int I=0;I<Count;++I)
    {
        const auto& T=Trees[I];
        auto& Site=Out[I];
        Site.Key={T.X,T.Z};
        Site.Damage=T.Damage;
        Site.Slot=T.Slot;
        Site.Root=FVector(T.X,T.Z,T.Y)*100.;
        const FQuat Rotation(FVector::UpVector,T.Turns*UE_HALF_PI);
        const FVector Pivot(50,50,0);
        Site.Transform=FTransform(Rotation,Site.Root+Pivot-Rotation.RotateVector(Pivot));
        if (!T.Near.IndexCount) continue;
        if (T.Damage) Pending.Add(I);
        else if (!Variants.Contains(T.Slot))
        {
            Variants.Add(T.Slot);
            Pending.Add(I);
        }
    }
    ParallelFor(Pending.Num(),[&](int J)
    {
        const int I=Pending[J];
        Out[I].Geometry=MakeShared<FTreeGeometry>(Trees[I],BuildLumen);
    });
    for (int I:Pending) if (!Trees[I].Damage) Variants[Trees[I].Slot]=Out[I].Geometry;
    for (auto& Site:Out) if (!Site.Damage) Site.Geometry=Variants[Site.Slot];
}

void FForestScene::Erase(FIntPoint Key)
{
    FPlaced P{};
    if (!Sites.RemoveAndCopyValue(Key,P)) return;
    if (P.Batch) P.Batch->RemoveInstanceById(P.Id);
    if (P.Damaged) P.Damaged->DestroyComponent();
}

void FForestScene::Remove(FIntPoint Tile)
{
    TSet<FIntPoint> Old;
    if (!Tiles.RemoveAndCopyValue(Tile,Old)) return;
    for (auto Key:Old)
    {
        if (--Sites.FindChecked(Key).TileCount==0) Erase(Key);
    }
}

int FForestScene::DamagedCount() const
{
    int Count=0;
    for (const auto& P:Sites) Count+=P.Value.Damage!=0;
    return Count;
}

namespace
{
const FDistanceFieldVolumeData* TreeField(const UStaticMeshComponent* C)
{
    if(!C || !C->GetStaticMesh()) return nullptr;
    const auto& LOD=C->GetStaticMesh()->GetRenderData()->LODResources[0];
    if(!LOD.CardRepresentationData || LOD.CardRepresentationData->MeshCardsBuildData.CardBuildData.IsEmpty()) return nullptr;
    return LOD.DistanceFieldData;
}
}

uint64 FForestScene::LightFieldId(FIntPoint Key) const
{
    const auto* P=Sites.Find(Key);
    if(!P) return 0;
    const auto* Field=TreeField(P->Damaged?P->Damaged:P->Batch);
    return Field?Field->GetId():0;
}

bool FForestScene::CheckLightFields(bool Enabled,FString& Report) const
{
    TSet<uint64> Ids;
    TSet<const UStaticMesh*> Checked;
    int Instances=0,PrivateMeshes=0,TraceMeshes=0;
    int64 Bytes=0;
    auto CheckMesh=[&](UStaticMeshComponent* C)
    {
        // Near and distant batches intentionally share one asset per species.
        const UStaticMesh* Mesh=C->GetStaticMesh();
        if(Checked.Contains(Mesh)) return true;
        Checked.Add(Mesh);
#if RHI_RAYTRACING
        const auto* Render=C->GetStaticMesh()->GetRenderData();
        if(Render->RayTracingProxy)
        {
            const auto& LODs=Render->RayTracingProxy->LODs;
            if(LODs.Num()!=Render->LODResources.Num()) return false;
            for(const auto& LOD:LODs) if(!LOD.RayTracingGeometry) return false;
            ++TraceMeshes;
        }
        if((Render->RayTracingProxy!=nullptr)!=SdfHardwareLumen()) return false;
#endif
        const auto* Field=TreeField(C);
        if(!Enabled) return Field==nullptr;
        if(!Field || !Field->IsValid() || Field->AlwaysLoadedMip.IsEmpty() || Ids.Contains(Field->GetId())) return false;
        Ids.Add(Field->GetId());
        Bytes+=Field->AlwaysLoadedMip.Num();
        return true;
    };
    bool Valid=true;
    for(const auto& Pair:Batches)
    {
        Valid &= CheckMesh(Pair.Value);
        Instances+=Pair.Value->GetInstanceCount();
    }
    for(const auto& Pair:Sites) if(Pair.Value.Damaged)
    {
        Valid &= CheckMesh(Pair.Value.Damaged);
        ++PrivateMeshes;
    }
    Report=FString::Printf(TEXT("%d instances, %d variants, %d private meshes, %d fields, %lld resident mip bytes, %d ray tracing meshes"),
        Instances,Batches.Num(),PrivateMeshes,Ids.Num(),Bytes,TraceMeshes);
    return Valid && Instances>Batches.Num();
}

void FForestScene::Update(AActor* Root,UMaterialInterface* Material,FIntPoint Tile,const TArray<FTreeSite>& Trees,bool Distant)
{
    // Planting sites are immutable for the lifetime of a world. Neighboring
    // tiles share an instance when the same crown crosses their boundary.
    auto& Keys=Tiles.FindOrAdd(Tile);
    auto Setup=[&](UStaticMeshComponent* C,const FTreeSite& Tree,bool Far)
    {
        Root->AddInstanceComponent(C);
        C->SetMobility(EComponentMobility::Movable);
        C->SetCanEverAffectNavigation(false);
        C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        // Both batches share the same asset. Distant trees keep the original
        // far canopy and shadows without rebuilding the near ray tracing set.
        const auto* Other=Tree.Damage ? nullptr : Batches.FindRef(Far?Tree.Slot:~Tree.Slot);
        if(Other) C->SetStaticMesh(Other->GetStaticMesh());
        else C->SetStaticMesh(Tree.Geometry->Install(C,Material));
        if(Far)
        {
            C->bOverrideMinLOD=true;
            C->MinLOD=C->GetStaticMesh()->GetRenderData()->LODResources.Num()-1;
            C->SetVisibleInRayTracing(false);
            C->SetAffectDistanceFieldLighting(false);
            C->SetAffectDynamicIndirectLighting(false);
        }
        C->SetCastShadow(!FParse::Param(FCommandLine::Get(),TEXT("SdfNoTreeShadows")));
        C->RegisterComponent();
    };
    for (const auto& Tree:Trees)
    {
        bool AlreadyPresent=false;
        Keys.Add(Tree.Key,&AlreadyPresent);
        int32 TileCount=1;
        const bool Far=Distant && !Tree.Damage;
        if (auto* Old=Sites.Find(Tree.Key))
        {
            if(!AlreadyPresent) ++Old->TileCount;
            // A crown may cross a tile edge. Its root owns detail changes.
            const bool OwnsRoot=Tile==FIntPoint(Tree.Key.X>>6,Tree.Key.Y>>6);
            if (Old->Damage==Tree.Damage && (!OwnsRoot || Old->Distant==Far)) continue;
            TileCount=Old->TileCount;
            Erase(Tree.Key);
        }
        auto& P=Sites.Add(Tree.Key);
        P.TileCount=TileCount;
        P.Damage=Tree.Damage;
        P.Distant=Far;
        if (!Tree.Geometry) continue;
        if (Tree.Damage)
        {
            P.Damaged=NewObject<UStaticMeshComponent>(Root);
            P.Damaged->SetWorldTransform(Tree.Transform);
            Setup(P.Damaged,Tree,false);
        }
        else
        {
            auto& Batch=Batches.FindOrAdd(Far ? ~Tree.Slot : Tree.Slot);
            if (!Batch)
            {
                Batch=NewObject<UInstancedStaticMeshComponent>(Root);
                Setup(Batch,Tree,Far);
            }
            P.Batch=Batch;
            P.Id=Batch->AddInstanceById(Tree.Transform,true);
        }
    }
}

#if WITH_EDITOR
#include "SdfTerrain.h"
#include "Components/LineBatchComponent.h"
#include "Misc/ScopeExit.h"

bool SdfTerrain::PreviewTree(AActor* Actor,int Slot,uint32 Seed,const FVector& Anchor,
    bool Guides,bool Bake,FString& Report)
{
    void* Library=LibraryHandle();
    if (!Library) { Report=TEXT("Build the native library first"); return false; }
    const auto Create=reinterpret_cast<decltype(&SdfCreate)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfCreate")));
    const auto Destroy=reinterpret_cast<decltype(&SdfDestroy)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfDestroy")));
    const auto Recipe=reinterpret_cast<decltype(&SdfRecipe)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfRecipe")));
    const auto Probe=reinterpret_cast<decltype(&SdfGuides)>(FPlatformProcess::GetDllExport(Library,TEXT("SdfGuides")));
    if (!Create || !Destroy || !Recipe || !Probe) { Report=TEXT("Rebuild SdfCuda"); return false; }
    auto* Session=Create(-1);
    ON_SCOPE_EXIT { Destroy(Session); };
    SdfTree Tree{};
    const auto Dir=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("TreeLab"));
    if (Bake) IFileManager::Get().MakeDirectory(*Dir,true);
    const auto File=Dir/FString::Printf(TEXT("%d-%u.treebake"),Slot,Seed);
    if (const char* Error=Recipe(Session,Slot,Seed,Bake?*File:nullptr,&Tree))
    {
        Report=UTF8_TO_TCHAR(Error);
        return false;
    }
    auto* Material=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Terrain/M_Landscape.M_Landscape"));
    if (!Material) { Report=TEXT("Missing landscape material"); return false; }
    auto* C=NewObject<UStaticMeshComponent>(Actor,NAME_None,RF_Transient);
    Actor->AddInstanceComponent(C);
    C->SetWorldLocation(Anchor);
    C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    C->SetStaticMesh(FTreeGeometry(Tree,!FParse::Param(FCommandLine::Get(),TEXT("SdfRaster"))).Install(C,Material));
    C->RegisterComponent();
    const SdfGuide* Lines=nullptr;
    float Biome[4]{};
    const int Count=Probe(Session,&Lines,FMath::FloorToInt(Anchor.X/100.),FMath::FloorToInt(Anchor.Y/100.),Biome);
    if (Guides)
    {
        auto* Batch=NewObject<ULineBatchComponent>(Actor,NAME_None,RF_Transient);
        Actor->AddInstanceComponent(Batch);
        Batch->RegisterComponent();
        const FLinearColor Palette[]={FLinearColor::Yellow,FLinearColor::Red,FLinearColor::White,FLinearColor::Green};
        for (int I=0;I<Count;++I)
        {
            const auto& G=Lines[I];
            const FVector A=Anchor+FVector(G.A[0],G.A[2],G.A[1])*100.;
            const FVector B=FVector(G.B[0],G.B[2],G.B[1])*100.;
            const auto Color=Palette[G.Kind];
            if (G.Kind!=3) Batch->DrawLine(A,Anchor+B,Color,SDPG_Foreground,1.f,-1.f);
            FVector U=FVector::ForwardVector,V=FVector::RightVector;
            if (G.Kind!=3) (Anchor+B-A).GetSafeNormal().FindBestAxisVectors(U,V);
            for (int Axis=0;Axis<(G.Kind==3?3:1);++Axis)
            {
                auto Point=[&](int J)
                {
                    const float Angle=J*UE_PI/8;
                    if (G.Kind!=3) return A+G.Radius*100.*(U*FMath::Cos(Angle)+V*FMath::Sin(Angle));
                    auto P=A;
                    P[Axis]+=B[Axis]*FMath::Cos(Angle);
                    P[(Axis+1)%3]+=B[(Axis+1)%3]*FMath::Sin(Angle);
                    return P;
                };
                for (int J=0;J<16;++J) Batch->DrawLine(Point(J),Point(J+1),Color,SDPG_Foreground,.5f,-1.f);
            }
        }
    }
    Report=FString::Printf(TEXT("Slot %d seed %u   %d cells   %d / %d triangles   temperature %.2f moisture %.2f forest %.2f suitability %.2f   %s"),
        Slot,Seed,Tree.Cells,Tree.Near.IndexCount/3,Tree.Far.IndexCount/3,Biome[0],Biome[1],Biome[2],Biome[3],Bake?*File:TEXT(""));
    return true;
}
#endif

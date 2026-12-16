#pragma once
#include "CoreMinimal.h"
#include "StaticMeshResources.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "SdfNative.h"

struct FTreeGeometry
{
    TUniquePtr<FStaticMeshRenderData> Render;
    explicit FTreeGeometry(const SdfTree& Tree,bool BuildLumen);
    UStaticMesh* Install(UObject* Outer,UMaterialInterface* Material);
};

struct FTreeSite
{
    FIntPoint Key;
    int Slot;
    uint64 Damage;
    FVector Root;
    FTransform Transform;
    TSharedPtr<FTreeGeometry> Geometry;
};

struct FForestWorker
{
    TMap<int,TSharedPtr<FTreeGeometry>> Variants;
    void Convert(const SdfTree* Trees,int Count,TArray<FTreeSite>& Out,bool BuildLumen);
};

struct FForestScene
{
    struct FPlaced
    {
        int32 TileCount=0;
        bool Distant=false;
        uint64 Damage;
        UInstancedStaticMeshComponent* Batch=nullptr;
        FPrimitiveInstanceId Id;
        UStaticMeshComponent* Damaged=nullptr;
    };
    TMap<int,UInstancedStaticMeshComponent*> Batches;
    TMap<FIntPoint,FPlaced> Sites;
    TMap<FIntPoint,TSet<FIntPoint>> Tiles;
    void Update(AActor* Root,UMaterialInterface* Material,FIntPoint Tile,const TArray<FTreeSite>& Trees,bool Distant=false);
    void Remove(FIntPoint Tile);
    int DamagedCount() const;
    uint64 LightFieldId(FIntPoint Key) const;
    bool CheckLightFields(bool Enabled,FString& Report) const;
private:
    void Erase(FIntPoint Key);
};

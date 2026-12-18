#pragma once
#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "GrassScatter.h"

class UHierarchicalInstancedStaticMeshComponent;
class UStaticMesh;
class UMaterialInstanceDynamic;
struct FSdfRenderData;
struct FGrassChunk {
    FIntPoint Key;
    FVector Origin;
    TSharedPtr<FSdfRenderData> Data;
};

struct FGrassScene {
    struct FPatch {
        TWeakPtr<FSdfRenderData> Revision;
        UHierarchicalInstancedStaticMeshComponent* Batches[3]{};
        void Clear();
    };
    TMap<FIntPoint,FPatch> Patches;
    TStrongObjectPtr<UStaticMesh> Meshes[3];
    TStrongObjectPtr<UMaterialInstanceDynamic> Material;
    int LastStyle=-2;
    float LastLODScale=-1;
    void Update(AActor* Owner,FVector Eye,const TArray<FGrassChunk>& Chunks);
    void Remove(FIntPoint Chunk);
    void Clear();
    int Instances() const;
    bool NearestClump(FVector Point,FVector& Location) const;
};

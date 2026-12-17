#pragma once
#include "CoreMinimal.h"
#include "SdfNative.h"

// The native scene owns both the geometry and primitive-to-block mapping.
struct FWatermill
{
    decltype(&SdfGetBlocks) GetBlocks=nullptr;
    decltype(&SdfTracePart) Trace=nullptr;
    decltype(&SdfPartOutline) Outline=nullptr;
    decltype(&SdfPrimitiveOutline) PrimitiveOutline=nullptr;
    int Section=0;
    bool ShapesDirty=true;
    void Inspect(SdfSession* Session,class UTerrainStream& Stream);
    TArray<SdfBlock> Blocks;
    struct FChunk
    {
        TWeakObjectPtr<class UProceduralMeshComponent> Mesh;
        TArray<SdfBlock> Cells;
    };
    TMap<FIntVector,FChunk> Panels;
    void RefreshPanels(AActor* Root,const TArray<SdfBlock>& Plan);
    static void PreviewPanel(const SdfBlock& Cell,TArray<FVector>& Lines);
    bool TracePanel(FVector Eye,FVector Dir,double Reach,SdfPartHit& Hit) const;
    SdfBlock Selected{},Target{};
    TOptional<SdfBlock> Aimed;
    bool CanPlace=false;
    int Lift=0;

    TArray<SdfBlock> Create(AActor* Root);
    void Aim(APlayerController* PC, SdfSession* Session, bool Building, FString& Hint, TArray<FVector>& Lines);
    void Select(int Delta);
    bool Intercept(SdfCommand& Command, bool Building, FString& Status);
};

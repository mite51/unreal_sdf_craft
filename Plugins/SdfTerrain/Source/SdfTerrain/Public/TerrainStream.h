#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "TerrainStream.generated.h"

struct FStreamState;

UCLASS()
class SDFTERRAIN_API UTerrainStream : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;
    virtual void Deinitialize() override;
    double LastEditMs=0;
    int32 LastChunks=0;
    bool HideHud=false;
    bool ShowInspector=false;
    FString Inspector() const;
    FString ClockText;
    FString DistanceText;
    FString Status = TEXT("Loading hillside");
    FVector Preview = FVector::ZeroVector;
    int32 PreviewTool = 0;
    int32 Tool = 0;
    bool HasBuildingKit=false;
    FString PartHint;
    TArray<FVector> PartLines;
    bool ShowShapes=false;
    FString ShapeSection;
    TArray<FVector> SolidLines,CutLines;
    int32 SolidCount=0,CutCount=0,ShapeFilter=0;
    bool Interactive = false;
    bool Ready() const;
    bool GroundReady(FVector Location) const;
    float EditTickRate(float ExistingRate) const;
    int32 Committed = 0;
    double FirstTileMs = 0;
    double MaxSubmitMs = 0;
    FString TileTrace = TEXT("tile_x,tile_z,generated,resident,vertices,tree_vertices,indices,dispatch_ms,queue_ms,source_ms,mesh_ms,assemble_ms,convert_ms,submit_ms,committed_ms\n");

private:
    TSharedPtr<FStreamState> State;
    UPROPERTY() TObjectPtr<UMaterialInterface> Material;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> DistantMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> PrefabMaterial;
    UPROPERTY() TObjectPtr<AActor> Root;
};

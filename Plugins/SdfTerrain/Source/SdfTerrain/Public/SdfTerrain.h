#pragma once
#include "CoreMinimal.h"
#include "Async/Future.h"

namespace SdfTerrain
{
    void* LibraryHandle();
    void StartLaunchTile(void* Handle,TSharedFuture<int32> Prepared);
    void DrainLaunchTile();
    FString TakePipelineStats(double StreamStart,FGraphEventArray& OutRequests);
#if WITH_EDITOR
    SDFTERRAIN_API bool PreviewTree(AActor* Actor,int Slot,uint32 Seed,const FVector& Anchor,
        bool Guides,bool Bake,FString& Report);
#endif
    TSharedFuture<int32> PreparedDevice();
    SDFTERRAIN_API double PreparationMs();
    SDFTERRAIN_API int32 FindCudaDevice();
    SDFTERRAIN_API int32 ProbeSharing();
}

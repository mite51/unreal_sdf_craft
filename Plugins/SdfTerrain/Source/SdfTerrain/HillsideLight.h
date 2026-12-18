#pragma once
#include "CoreMinimal.h"
#include "SdfNative.h"
#include "LightBricks.h"

struct FHillsideLight
{
    Cave::Field Field;
    // Lamp props remain visible beyond the dense cave lighting window.
    TSet<FIntPoint> LoadedChunks;
    class UExponentialHeightFogComponent* Fog=nullptr;
    class UPostProcessComponent* Exposure=nullptr;
    bool Underwater=false,Photo=false,WasPaused=false;
    float Focus=800,Goal=800;
    void Camera(bool Submerged,float Dt);
    void SetPhoto(bool On);
    UTexture2D* Atlas=nullptr;
    FIntPoint AtlasTile=FIntPoint::ZeroValue;
    FIntPoint UploadedTile=FIntPoint::ZeroValue;
    bool AtlasMoved=true;
    class UDirectionalLightComponent *Sun=nullptr,*Moon=nullptr;
    class USkyLightComponent* Sky=nullptr;
    UMaterialInstanceDynamic* Terrain=nullptr;
    UMaterialInstanceDynamic* Distant=nullptr;
    UMaterialInstanceDynamic* Foliage=nullptr;
    UMaterialInstanceDynamic* Grass=nullptr;
    UMaterialInstanceDynamic* Clouds=nullptr;
    TArray<SdfLamp> Lamps;
    TArray<SdfLamp> VisibleLamps;
    TArray<USceneComponent*> Props;
    TArray<class UPointLightComponent*> Highlights;
    TArray<FVector> Flames;
    float Hour=12,Wind=0;
    bool Paused=false,Refresh=true;
    void Start(AActor* Root,UMaterialInstanceDynamic* Mat,UDirectionalLightComponent* Day,USkyLightComponent* Ambient);
    void Tick(AActor* Root,FVector Eye,float Dt);
    void Flush(AActor* Root);
    void Update(const SdfResult& Result);
};

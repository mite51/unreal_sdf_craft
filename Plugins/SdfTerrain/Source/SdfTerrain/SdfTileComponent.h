#pragma once

#include "CoreMinimal.h"
#include "Components/MeshComponent.h"
#include "Interfaces/Interface_CollisionDataProvider.h"
#include "PhysicsEngine/BodySetup.h"
#include "SdfTileComponent.generated.h"

struct FSdfRenderData;

// Immutable tile data is shared with the proxy across render state recreation.
UCLASS()
class USdfTileComponent final : public UMeshComponent, public IInterface_CollisionDataProvider
{
    GENERATED_BODY()

public:
    UPROPERTY() TObjectPtr<UBodySetup> Body;
    bool Cooked = false, Failed = false;
    double CookStarted=0, CookFinished=0;
    double WorkerMs=0;
    TSharedPtr<struct FSdfCook> PendingCook;
    static TSharedPtr<FSdfCook> PrepareCook(const TSharedPtr<FSdfRenderData>& Mesh);
    void BeginCook(TSharedPtr<FSdfCook> Job);
    bool PollCook();
    bool PromoteCollision();
    void ReleaseCollision();
    void CookStandard();
    void CookDone(bool Success) { CookFinished=FPlatformTime::Seconds(); Cooked = Success; Failed = !Success; }
    UBodySetup* GetBodySetup() override { return Body; }
    bool GetPhysicsTriMeshData(FTriMeshCollisionData* Out, bool) override;
    bool ContainsPhysicsTriMeshData(bool) const override;
    bool WantsNegXTriMesh() override { return false; }
    TSharedPtr<FSdfRenderData> Data;
    virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
    virtual int32 GetNumMaterials() const override { return 1; }
    static bool UseOcclusionQueries();
    virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
};

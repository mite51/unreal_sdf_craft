#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Character.h"
#include "GameFramework/HUD.h"
#include "SdfGameMode.generated.h"

UCLASS()
class ASdfGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ASdfGameMode();
};

UCLASS()
class ASdfExplorer : public ACharacter
{
    GENERATED_BODY()
public:
    void BeginPlay() override;
    void Tick(float Dt) override;
    void Fly(bool Enable);

private:
    float NormalAcceleration = 0.f;
    int CastleWaypoint=-1;
    float WalkTime=0;
    void CheckCastleWalk(float Dt,class UTerrainStream& Stream);
};

UCLASS()
class ASdfHUD : public AHUD
{
    GENERATED_BODY()
public:
    void DrawHUD() override;
};

#pragma once

#include "Engine/GameEngine.h"
#include "SdfGameEngine.generated.h"

UCLASS()
class USdfGameEngine : public UGameEngine
{
    GENERATED_BODY()
public:
    float GetMaxTickRate(float DeltaTime, bool bAllowFrameRateSmoothing = true) const override;
};

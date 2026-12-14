#include "SdfGameEngine.h"
#include "Engine/World.h"
#include "TerrainStream.h"

float USdfGameEngine::GetMaxTickRate(float DeltaTime, bool bAllowFrameRateSmoothing) const
{
    const float Rate=Super::GetMaxTickRate(DeltaTime,bAllowFrameRateSmoothing);
    // Let the engine do its normal frame pacing. Never change t.MaxFPS.
    if (IsInGameThread() && !IsRunningDedicatedServer())
        for (const FWorldContext& Context : GetWorldContexts())
            if (Context.WorldType==EWorldType::Game && Context.World())
                if (const auto* Terrain=Context.World()->GetSubsystem<UTerrainStream>())
                    return Terrain->EditTickRate(Rate);
    return Rate;
}

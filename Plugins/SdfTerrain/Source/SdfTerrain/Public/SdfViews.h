#pragma once
#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"

namespace SdfViews
{
struct FView { const TCHAR* Name; FVector Eye,Target; };
inline const FView Views[]={
    {TEXT("Workshop"),{22.2,-288,57.4},{16,-300,53.3}},
    {TEXT("Bridge"),{2,-311,55},{-6,-324.8,51.5}},
    {TEXT("Tunnel"),{11,-303.4,51.4},{11.5,-297,51.5}},
    {TEXT("Cove"),{-40,-214,51},{-43,-227,45}},
    {TEXT("Watchtower"),{4.5,-311.5,59.5},{-10,-331,55.5}}
};
inline void Apply(APlayerController* PC,const FView& V)
{
    PC->GetPawn()->SetActorLocation(V.Eye*100.-FVector(0,0,PC->GetPawn()->BaseEyeHeight));
    PC->SetControlRotation((V.Target-V.Eye).Rotation());
    PC->FOV(72.f);
}
inline void Apply(APlayerController* PC,int Index) { Apply(PC,Views[Index]); }
}

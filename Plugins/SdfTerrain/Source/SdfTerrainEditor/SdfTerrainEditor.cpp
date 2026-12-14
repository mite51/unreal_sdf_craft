#include "Modules/ModuleManager.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "LevelEditorViewport.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "SdfTerrain.h"

namespace
{
TWeakObjectPtr<AActor> Preview;

void TreeLab(const TArray<FString>& Args)
{
    if (!GEditor) return;
    if (Preview.IsValid()) Preview->Destroy();
    if (Args.IsEmpty() || Args[0]==TEXT("clear")) return;
    auto* World=GEditor->GetEditorWorldContext().World();
    if (!World) return;
    const int Species=FCString::Atoi(*Args[0]);
    const int Age=Args.Num()>1?FCString::Atoi(*Args[1]):2;
    const int Seed=Args.Num()>2?FCString::Atoi(*Args[2]):137;
    if (Species<0 || Species>6 || Age<0 || Age>3 || Seed<0) return;
    const FString Mode=Args.Num()>3?Args[3]:TEXT("single");
    auto* View=GCurrentLevelEditingViewportClient;
    const FVector Center=View?View->GetViewLocation()+View->GetViewRotation().Vector()*1800.-FVector(0,0,430):FVector::ZeroVector;
    const FVector Right=View?FRotationMatrix(View->GetViewRotation()).GetUnitAxis(EAxis::Y):FVector::RightVector;
    FActorSpawnParameters Params;
    Params.ObjectFlags=RF_Transient;
    Params.bHideFromSceneOutliner=true;
    Preview=World->SpawnActor<AActor>(Params);
    if (!Preview.IsValid()) return;
    int Count=Mode==TEXT("species")?7:Mode==TEXT("ages")?4:Mode==TEXT("seeds")?5:1;
    for (int I=0;I<Count;++I)
    {
        const int Slot=(Mode==TEXT("species")?I:Species)*20+(Mode==TEXT("ages")?I:Age)*5;
        FString Report;
        const bool Ok=SdfTerrain::PreviewTree(Preview.Get(),Slot,Seed+(Mode==TEXT("seeds")?101u*I:0u),
            Center+Right*((I-(Count-1)*.5)*1350.),Args.Contains(TEXT("guides")),Args.Contains(TEXT("bake")),Report);
        UE_LOG(LogTemp,Display,TEXT("Tree Lab %s %s"),Ok?TEXT(""):TEXT("skipped"),*Report);
    }
    GEditor->RedrawAllViewports();
}
FAutoConsoleCommand Lab(TEXT("Sdf.TreeLab"),TEXT("species age seed single|species|ages|seeds [guides] [bake], or clear"),
    FConsoleCommandWithArgsDelegate::CreateStatic(&TreeLab));
}
IMPLEMENT_MODULE(FDefaultModuleImpl, SdfTerrainEditor)

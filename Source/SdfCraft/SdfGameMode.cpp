#include "SdfGameMode.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "TerrainStream.h"
#include "SdfViews.h"

ASdfGameMode::ASdfGameMode()
{
    FString Path;
    if (!FParse::Value(FCommandLine::Get(),TEXT("SdfBench="),Path) && !FParse::Param(FCommandLine::Get(),TEXT("SdfEmpty")))
    {
        DefaultPawnClass = ASdfExplorer::StaticClass();
        HUDClass = ASdfHUD::StaticClass();
    }
}

void ASdfExplorer::Fly(bool Enable)
{
    SetActorEnableCollision(!Enable);
    auto* Move=GetCharacterMovement();
    Move->StopMovementImmediately();
    Move->SetMovementMode(Enable ? MOVE_Flying : MOVE_Falling);
}

void ASdfExplorer::BeginPlay()
{
    Super::BeginPlay();
    NormalAcceleration=GetCharacterMovement()->MaxAcceleration;
    Fly(true);
}

void ASdfExplorer::Tick(float Dt)
{
    Super::Tick(Dt);
    auto* PC=Cast<APlayerController>(Controller);
    if (!PC) return;
    auto* Stream=GetWorld()->GetSubsystem<UTerrainStream>();
    if (!Stream || !Stream->Interactive) return;
    float X,Y;
    PC->GetInputMouseDelta(X,Y);
    PC->AddYawInput(X*.32f);
    PC->AddPitchInput(-Y*.32f);
    const FKey Keys[]={EKeys::H,EKeys::B,EKeys::N,EKeys::C,EKeys::T};
    for (int I=0;I<UE_ARRAY_COUNT(Keys);++I)
        if (PC->WasInputKeyJustPressed(Keys[I]))
        {
            Fly(true);
            SdfViews::Apply(PC,I);
            Stream->Status=SdfViews::Views[I].Name;
        }
    if (PC->WasInputKeyJustPressed(EKeys::F))
    {
        if (!GetCharacterMovement()->IsFlying()) Fly(true);
        else if (Stream->GroundReady(GetActorLocation()) && GetWorld()->LineTraceTestByChannel(GetActorLocation(),
                 GetActorLocation()-FVector(0,0,15000),ECC_Visibility)) Fly(false);
        else Stream->Status=TEXT("Wait for ground below");
    }
    auto* Move=GetCharacterMovement();
    if (!Move->IsFlying() && !Stream->GroundReady(GetActorLocation()))
    {
        Fly(true);
        Stream->Status=TEXT("Wait for ground below");
    }
    const bool Flying=Move->IsFlying();
    const bool Boost=Flying && (PC->IsInputKeyDown(EKeys::LeftShift) || PC->IsInputKeyDown(EKeys::RightShift));
    const float Scale=Boost ? 3.f : 1.f;
    // Keep the same acceleration and stopping times at either flight speed.
    const float Speed=1500.f*Scale;
    if (Flying && Move->MaxFlySpeed>Speed)
        Move->Velocity=Move->Velocity.GetClampedToMaxSize(Speed);
    Move->MaxFlySpeed=Speed;
    Move->MaxAcceleration=NormalAcceleration*Scale;
    Move->BrakingDecelerationFlying=5000.f*Scale;
    auto Axis=[PC](FKey Plus,FKey Minus){return float(PC->IsInputKeyDown(Plus))-float(PC->IsInputKeyDown(Minus));};
    auto R=PC->GetControlRotation();
    if (!Flying) R.Pitch=0;
    AddMovementInput(R.Vector(),Axis(EKeys::W,EKeys::S));
    AddMovementInput(FRotationMatrix(R).GetUnitAxis(EAxis::Y),Axis(EKeys::D,EKeys::A));
    if (Flying) AddMovementInput(FVector::UpVector,Axis(EKeys::E,EKeys::Q));
    else if (PC->WasInputKeyJustPressed(EKeys::SpaceBar)) Jump();
    if (PC->WasInputKeyJustReleased(EKeys::SpaceBar)) StopJumping();
}

void ASdfHUD::DrawHUD()
{
    Super::DrawHUD();
    auto* S=GetWorld()->GetSubsystem<UTerrainStream>();
    if (!Canvas || !S || !S->Interactive || S->HideHud) return;
    const float X=Canvas->SizeX*.5f, Y=Canvas->SizeY*.5f;
    const FLinearColor Amber(1,.68f,.22f);
    DrawRect(FLinearColor(.008f,.014f,.018f,.83f),16,16,535,58);
    const TCHAR* Names[]={TEXT("Mine"),TEXT("Cut"),TEXT("Add"),TEXT("Paint"),TEXT("Torch")};
    DrawText(S->ClockText,Amber,474,23);
    for (int I=0; I<5; ++I)
        DrawText(FString::Printf(TEXT("%d  %s"),I+1,Names[I]),S->Tool==I?Amber:FLinearColor::White,28+I*92,23);
    DrawText(S->Status+(S->Ready()?TEXT(""):TEXT("   /   Updating")),FLinearColor::White,28,47);
    if (!S->DistanceText.IsEmpty())
    {
        DrawRect(FLinearColor(.008f,.014f,.018f,.83f),16,75,535,25);
        DrawText(S->DistanceText,Amber,28,78);
    }
    if (S->ShowInspector)
    {
        const float Top=S->DistanceText.IsEmpty()?80.f:104.f;
        DrawRect(FLinearColor(.008f,.014f,.018f,.83f),16,Top,535,110);
        DrawText(S->Inspector(),FLinearColor::White,28,Top+9);
    }
    if (S->PreviewTool && S->PreviewTool==S->Tool)
    {
        const bool Cut=S->Tool==1;
        const FLinearColor Color=Cut ? FLinearColor(1,.24f,.09f) : FLinearColor(.29f,1,.55f);
        auto Segment=[&](FVector A,FVector B)
        {
            const FVector Start=Project(S->Preview+A), End=Project(S->Preview+B);
            if (Start.Z>0 && End.Z>0) DrawLine(Start.X,Start.Y,End.X,End.Y,Color,1.5f);
        };
        for (int Axis=0; Axis<3; ++Axis)
        {
            if (Cut)
            {
                auto Circle=[Axis](int I)
                {
                    FVector V=FVector::ZeroVector;
                    V[Axis]=125*FMath::Cos(I*UE_PI/16);
                    V[(Axis+1)%3]=125*FMath::Sin(I*UE_PI/16);
                    return V;
                };
                for (int I=0; I<32; ++I) Segment(Circle(I),Circle(I+1));
            }
            else for (int I=0; I<4; ++I)
            {
                FVector A(-100,-100,-100);
                if (I&1) A[(Axis+1)%3]=100;
                if (I&2) A[(Axis+2)%3]=100;
                FVector B=A;
                B[Axis]=100;
                Segment(A,B);
            }
        }
    }
    DrawRect(FLinearColor::Black,X-7,Y-1,14,3);
    DrawRect(FLinearColor::Black,X-1,Y-7,3,14);
    DrawRect(Amber,X-6,Y,12,1);
    DrawRect(Amber,X,Y-6,1,12);
}

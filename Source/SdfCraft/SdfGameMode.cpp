#include "SdfGameMode.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "Components/CapsuleComponent.h"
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

// One initial spawn, then normal character movement and collision throughout.
void ASdfExplorer::CheckCastleWalk(float Dt,UTerrainStream& Stream)
{
    static const FVector Route[]={
        {9.5,10,0},{9.5,5,0},{6.5,5,0},{6.5,3,0},{11.7,3,4},
        {11.7,5.5,4},{3,5.5,4},{3,11.6,6},{3,12.5,6},{7.5,12.5,6},
        {7.5,11.5,6},{3.4,11.5,8},{2,12.5,8},{3.4,11.5,8},{7.5,11.5,6},
        {7.5,12.5,6},{11.5,12.5,6},{11.5,11.5,6},{15.6,11.5,8},{17,12.5,8},
        {15.6,11.5,8},{11.5,11.5,6},{11.5,12.5,6},{16,12.5,6},{16,5.5,4},
        {15.5,5.5,4},{15.5,2.5,4},{15.5,5.5,4},{6.5,5.5,4},{6.5,3,4},
        {11.7,3,8},{11.7,5.5,8},{15.5,5.5,8},{15.5,2.5,8},{15.5,5.5,8},
        {3.5,5.5,8},{3.5,2.5,8},{3.5,5.5,8},{6.5,5.5,8},{6.5,3,8},
        {11.7,3,12},{11.7,5.5,12},{9.5,6,12}
    };
    const FVector Origin(-12,-365,57);
    auto* Move=GetCharacterMovement();
    const double Half=GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    if(CastleWaypoint<0)
    {
        const FVector Start=(Origin+Route[0])*100+FVector(0,0,Half+8);
        if(!Stream.Ready() || !Stream.GroundReady(Start)) return;
        SetActorLocation(Start);
        Fly(false);
        Move->MaxWalkSpeed=360;
        CastleWaypoint=0;
    }
    if(CastleWaypoint>=UE_ARRAY_COUNT(Route)) return;
    const FVector Feet=(GetActorLocation()-FVector(0,0,Half))/100.-Origin;
    const FVector Delta=Route[CastleWaypoint]-Feet;
    WalkTime+=Dt;
    if(WalkTime>6)
    {
        UE_LOG(LogTemp,Error,TEXT("Castle walk blocked at %d, feet %s"),CastleWaypoint,*Feet.ToString());
        FPlatformMisc::RequestExitWithStatus(false,1);
        return;
    }
    if(Delta.Size2D()<.09)
    {
        if(!Move->IsMovingOnGround()) return;
        Move->StopMovementImmediately();
        if(FMath::Abs(Delta.Z)>.12) return;
        WalkTime=0;
        if(++CastleWaypoint==UE_ARRAY_COUNT(Route))
        {
            UE_LOG(LogTemp,Display,TEXT("Castle walk passed: %d waypoints"),CastleWaypoint);
            FPlatformMisc::RequestExit(false);
        }
        return;
    }
    Move->MaxWalkSpeed=FMath::Clamp(float(Delta.Size2D()*700),60.f,360.f);
    AddMovementInput(Delta.GetSafeNormal2D());
}

void ASdfExplorer::Tick(float Dt)
{
    Super::Tick(Dt);
    auto* PC=Cast<APlayerController>(Controller);
    if (!PC) return;
    auto* Stream=GetWorld()->GetSubsystem<UTerrainStream>();
    if (!Stream || !Stream->Interactive) return;
    static const bool CastleWalk=FParse::Param(FCommandLine::Get(),TEXT("SdfCastleWalk"));
    if(CastleWalk && Stream->HasBuildingKit)
    {
        CheckCastleWalk(Dt,*Stream);
        return;
    }
    float X,Y;
    PC->GetInputMouseDelta(X,Y);
    PC->AddYawInput(X*.32f);
    PC->AddPitchInput(-Y*.32f);
    const FKey Keys[]={EKeys::H,EKeys::B,EKeys::N,EKeys::C,EKeys::T};
    for (int I=0;I<UE_ARRAY_COUNT(Keys);++I)
        if (PC->WasInputKeyJustPressed(Keys[I]))
        {
            Fly(true);
            const auto& View=Stream->HasBuildingKit ? SdfViews::HillViews[I] : SdfViews::Views[I];
            SdfViews::Apply(PC,View);
            Stream->Status=View.Name;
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
    const TCHAR* Names[]={TEXT("Mine"),TEXT("Cut"),TEXT("Add"),TEXT("Paint"),TEXT("Torch"),TEXT("Build")};
    DrawText(S->ClockText,Amber,474,23);
    for (int I=0; I<5; ++I)
        DrawText(FString::Printf(TEXT("%d  %s"),I+1,Names[I]),S->Tool==I?Amber:FLinearColor::White,28+I*92,23);
    if (S->HasBuildingKit)
    {
        if (S->ShowShapes)
        {
            const FLinearColor Solid(.03f,.84f,1.f), Cut(1.f,.065f,.24f);
            auto DrawShapes=[&](const TArray<FVector>& Lines,FLinearColor Color)
            {
                Color.A=.76f;
                for (int I=0;I+1<Lines.Num();I+=2)
                {
                    const FVector A=Project(Lines[I]),B=Project(Lines[I+1]);
                    if (A.Z>0 && B.Z>0) DrawLine(A.X,A.Y,B.X,B.Y,Color,1.25f);
                }
            };
            if (S->ShapeFilter!=2) DrawShapes(S->SolidLines,Solid);
            if (S->ShapeFilter!=1) DrawShapes(S->CutLines,Cut);
            const float Left=FMath::Max(16.f,Canvas->SizeX-344.f);
            DrawRect(FLinearColor(.005f,.012f,.022f,.94f),Left,16,328,90);
            DrawText(TEXT("SDF   /   ")+S->ShapeSection,FLinearColor::White,Left+12,25);
            DrawText(FString::Printf(TEXT("%d additions"),S->SolidCount),S->ShapeFilter==2?FLinearColor::Gray:Solid,Left+12,51);
            DrawText(FString::Printf(TEXT("%d cuts"),S->CutCount),S->ShapeFilter==1?FLinearColor::Gray:Cut,Left+170,51);
            DrawText(TEXT(", / .   Section      U   Filter      J   Hide"),FLinearColor::White,Left+12,78);
        }
        else
        for (int I=0; I+1<S->PartLines.Num(); I+=2)
        {
            const FVector A=Project(S->PartLines[I]), B=Project(S->PartLines[I+1]);
            if (A.Z>0 && B.Z>0) DrawLine(A.X,A.Y,B.X,B.Y,FLinearColor(.04f,.94f,1.f,.72f),1.3f);
        }
        DrawRect(FLinearColor(.008f,.014f,.018f,.83f),16,Canvas->SizeY-50,600,34);
        DrawText(S->PartHint.IsEmpty() ? TEXT("6  Build    MMB pick a part    J  SDF shapes") : S->PartHint,
            S->Tool==5 ? Amber : FLinearColor::White,28,Canvas->SizeY-42);
    }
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

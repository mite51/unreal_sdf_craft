// Isolate camera motion from topology changes. Never measure frame time
// during these screenshot runs. World-space positions in metres, Unreal axes.
struct FMotionAudit : FWorkshopJourney
{
    bool PassOnly=false, Match=false;
    int Scene=0, Pose=0;
    uint64 TreeField=0;
    double Wall=0, Opening=0;
    FString Frames=TEXT("image,x,y,z,underwater,focus_cm,photo,lamps,trees,damaged\n");

    void Finish(FStreamState& S)
    {
        if(Failed) return;
        const bool HW=SdfHardwareLumen();
        auto& Console=IConsoleManager::Get();
        const auto Mode=HW?TEXT("Hardware"):S.Native->Lumen?TEXT("Software"):TEXT("Raster");
        const auto Settings=FString::Printf(TEXT(R"({"mode":"%s","queries":%d,"tileQueries":%d,"traceMeshes":%llu})"),
            Mode,Console.FindConsoleVariable(TEXT("r.AllowOcclusionQueries"))->GetInt(),
            int(USdfTileComponent::UseOcclusionQueries()),SdfSubmittedMeshes.load());
        if(!FFileHelper::SaveStringToFile(Frames,*(Dir/TEXT("frames.csv"))) ||
           !FFileHelper::SaveStringToFile(Settings,*(Dir/TEXT("renderer.json"))) ||
           !FFileHelper::SaveStringToFile(S.TraceRows,*(Dir/TEXT("edits.csv"))) ||
           !FFileHelper::SaveStringToFile(Log+TEXT("PASS\n"),*(Dir/TEXT("result.txt"))))
            Fail(TEXT("writable motion results"));
        else FPlatformMisc::RequestExit(false);
    }

    void TickViews(FStreamState& S,APlayerController* PC,UMaterialInstanceDynamic* Material)
    {
        if(Failed || FScreenshotRequest::IsScreenshotRequested()) return;
        auto* Player=CastChecked<ACharacter>(PC->GetPawn());
        auto& L=S.Lighting;
        auto Camera=[&](FVector Eye,FVector Look)
        {
            Player->SetActorLocation(Eye*100-FVector(0,0,Player->BaseEyeHeight));
            PC->SetControlRotation((Look-Eye).Rotation());
        };
        auto Capture=[&](const FString& Name)
        {
            if(Failed) return;
            FVector P=(Player->GetActorLocation()+FVector(0,0,Player->BaseEyeHeight))*.01;
            Frames+=FString::Printf(TEXT("%s,%.4f,%.4f,%.4f,%d,%.3f,%d,%d,%d,%d\n"),
                *Name,P.X,P.Y,P.Z,int(L.Underwater),L.Focus,int(L.Photo),
                L.Lamps.Num(),S.Forest.Sites.Num(),S.Forest.DamagedCount());
            FScreenshotRequest::RequestScreenshot(Dir/(Name+TEXT(".png")),false,false);
        };
        auto Command=[&](A Kind,FVector P,FVector D=FVector::DownVector)
        {
            if(!Failed) S.Commands.Add(Ray(Kind,P,D));
        };
        if(Match)
        {
            if(!Scene)
            {
                Begin(TEXT("Load isolated workshop journey"),Terrace);
                Command(A::Load,Terrace);
                Scene=1;
                return;
            }
            const TCHAR* Names[]={TEXT("Workshop"),TEXT("Bridge"),TEXT("Tunnel"),TEXT("Cove"),TEXT("Watchtower"),
                TEXT("DryTunnel"),TEXT("Procedural"),TEXT("Classic"),TEXT("Generated")};
            if(Pose==UE_ARRAY_COUNT(Names)) { Finish(S); return; }
            if(Frame++==0)
            {
                const auto& Viewpoint=SdfViews::Views[Pose<5?Pose:0];
                if(Pose==5) Camera({-39.5,-215,42.1},{-35.65,-215,42.15});
                else Camera(Viewpoint.Eye,Viewpoint.Target);
                PC->GetLocalPlayer()->AspectRatioAxisConstraint=AspectRatio_MaintainXFOV;
                PC->FOV(2*FMath::RadiansToDegrees(FMath::Atan(FMath::Tan(FMath::DegreesToRadians(35.f))*16.f/9.f)));
                const int Packs[]={0,1,3};
                S.ApplyPack(Material,Pose<6?2:Packs[Pose-6]);
                if(L.Lamps.Num()!=2 || !L.Paused || L.Hour!=17.75f || !S.Forest.DamagedCount())
                    Fail(TEXT("journey tree damage and two torches at dusk"));
            }
            if(Frame>=90)
            {
                FVector Eye; FRotator Look; FVector2D Top;
                PC->GetPlayerViewPoint(Eye,Look);
                const FVector Edge=Eye+Look.RotateVector(FVector(1000,0,1000*FMath::Tan(FMath::DegreesToRadians(35.))));
                if(!PC->ProjectWorldLocationToScreen(Edge,Top) || FMath::Abs(Top.Y)>1)
                    Fail(TEXT("70 degree vertical field mapped to the viewport"));
                Capture(Names[Pose++]);
                Frame=0;
            }
            return;
        }
        const FVector WallEye{16, -296,51.9}, Crown{45.5,-313.5,85};
        if(Scene<2)
        {
            // The cameras remain stationary during each edit series. Record
            // the first ready frame and the same pose after cache convergence.
            const bool IsTree=Scene==1;
            const FString Prefix=IsTree?TEXT("Tree"):TEXT("Wall");
            const TCHAR* States[]={TEXT("Base"),TEXT("Cut"),TEXT("Undo"),TEXT("Reload")};
            if(Frame==0)
            {
                if(IsTree)
                {
                    Player->SetActorLocation(FVector(4550,-31350,6300));
                    PC->SetControlRotation(FRotator(-90,0,0));
                }
                else SdfViews::Apply(PC,0);
                Begin(*(Prefix+States[Pose]),IsTree?Crown:WallEye);
                const bool Edited=Pose==1 || Pose==3;
                if(IsTree)
                {
                    FIntPoint SiteKey{45,-314};
                    const auto* Site=S.Forest.Sites.Find(SiteKey);
                    const auto Field=S.Forest.LightFieldId(SiteKey);
                    if(!Pose) TreeField=Field;
                    FString Report;
                    if(!Site || (Edited?!Site->Damaged:!Site->Batch) ||
                        (S.Native->Lumen && (!Field || (Field==TreeField)==Edited)) ||
                        !S.Forest.CheckLightFields(S.Native->Lumen,Report))
                        Fail(TEXT("current tree instance or mined replacement and its light fields"));
                    Note(Report);
                }
                else
                {
                    const double Depth=Probe(S,Player,TEXT("Pier"),WallEye,In);
                    if(Pose==0) Wall=Depth;
                    if(Pose==1) Opening=Depth;
                    if((Edited && Opening<Wall+.5) || FMath::Abs(Depth-(Edited?Opening:Wall))>.03)
                        Fail(TEXT("pier depth matches current topology"));
                }
                if(Pose) Capture(Prefix+States[Pose]+TEXT("First"));
            }
            if(++Frame<100) return;
            Capture(Prefix+States[Pose]);
            if(Pose==0) Command(IsTree?A::Mine:A::Cut,IsTree?Crown:WallEye,IsTree?FVector::DownVector:In);
            if(Pose==1) { Command(A::Save,Terrace); Command(A::Undo,Terrace); }
            if(Pose==2) Command(A::Load,Terrace);
            if(++Pose==4)
            {
                // Undo the load so the next series starts on intact geometry.
                Command(A::Undo,Terrace);
                ++Scene;
                Pose=0;
            }
            Frame=0;
            return;
        }
        if(Scene==2)
        {
            // Continuous dolly with fixed orientation, no edits.
            const auto& V=SdfViews::Views[0];
            const double T=FMath::Clamp((Frame-90)/32.,0.,1.);
            const FVector Offset=FVector(-13,-5,1)*T;
            Camera(V.Eye+Offset,V.Target+Offset);
            if(Frame>=90 && (Frame-90)%4==0) Capture(FString::Printf(TEXT("Move%02d"),Frame-90));
            if(++Frame>122) { ++Scene; Frame=0; }
            return;
        }
        if(PassOnly) { Finish(S); return; }
        if(Scene==3)
        {
            // Approach, submerge and emerge along a connected cove column.
            const int Step=FMath::Clamp(Frame-60,0,80);
            const double H=41.9+FMath::Abs(Step-40)*.035;
            Camera({-43,-223,H},{-44,-227,H+.3});
            if(!Frame) { L.SetPhoto(true); L.Goal=240; }
            if(Frame==100) L.Goal=1400;
            if(Frame>=60 && Step%10==0)
            {
                if((H<42.3 && !L.Underwater) || (H>42.5 && L.Underwater))
                    Fail(TEXT("camera fog follows connected water"));
                Capture(FString::Printf(TEXT("Water%02d"),Step));
            }
            if(++Frame>140) { L.SetPhoto(false); ++Scene; Frame=0; }
            return;
        }
        if(Scene==4)
        {
            if(!Frame) { SdfViews::Apply(PC,2); L.Hour=17.75f; }
            if(++Frame<90) return;
            const TCHAR* Names[]={TEXT("Dusk"),TEXT("Lit"),TEXT("SupportGone"),TEXT("Restored"),TEXT("Dark")};
            const bool Lit=Pose==1 || Pose==3;
            if(L.Underwater || L.Photo || L.Flames.Num()!=int(Lit) || bool(LightAt(S,{12.5,-300.5,51.5}).torch)!=Lit)
                Fail(TEXT("dry dusk view, light and support agree"));
            Capture(Names[Pose]);
            if(Pose<4) Command(Pose==0?A::Torch:Pose==1?A::Cut:A::Undo,Mount,FVector::ForwardVector);
            if(++Pose==5) ++Scene;
            Frame=0;
            return;
        }
        Finish(S);
    }
};

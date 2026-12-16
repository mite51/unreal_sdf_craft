// Exercise the ordinary distance-controlled streamer while the pawn is moving.
// Timed runs advance by wall time. Visual runs use a fixed camera step so
// each capture has the same pose even when GPU load varies.
struct FFlightBench
{
    const bool Views=FParse::Param(FCommandLine::Get(),TEXT("SdfFlightViews"));
    const bool Overlooks=FParse::Param(FCommandLine::Get(),TEXT("SdfHorizonViews"));
    const bool Resize=FParse::Param(FCommandLine::Get(),TEXT("SdfResizeDetail"));
    int OriginalDetail=0;
    const bool Probe=FParse::Param(FCommandLine::Get(),TEXT("SdfSimulationProbe"));
    int TestStep=0,MissedGround=0,PeakQueue=0;
    float Surface=0,CutSurface=0,Remote=0;
    FString Samples=TEXT("stage,radius,tiles,simulated,bodies,shapes,points_bytes,faces_bytes,df_bytes,rt_geometry,trees,source_columns,promoted,released,max_promotion_ms,peak_queue,missed_ground,private_mib,free_commit_mib\n");
    FString Checks=TEXT("step,height_cm,ground_ready,simulated_seam\n");
    FString Horizon=TEXT("stage,radius,detail,coarse,protected,components,triangles,upgrades,downgrades,invalid\n");
    bool InvalidHorizon=false;

    void Sample(FStreamState& S,const TCHAR* Label)
    {
        int Simulated=0,Bodies=0,Shapes=0;
        int Coarse=0,Protected=0,Components=0,Triangles=0,Invalid=0;
        uint64 Points=0,Faces=0,Fields=0;
        for(const auto& Pair:S.Tiles)
        {
            Simulated+=Pair.Value.Simulated;
            Coarse+=Pair.Value.Coarse;
            Protected+=Pair.Value.Pinned;
            int Parts=0;
            for(auto* Mesh:Pair.Value.Mesh) if(Mesh)
            {
                ++Parts;
                Triangles+=Mesh->Data->IndexCount/3;
                if(!Mesh->IsRegistered() || !Mesh->Data->IndexCount) ++Invalid;
                if(Mesh->Body) { ++Bodies; Shapes+=Mesh->Body->TriMeshGeometries.Num(); }
                const auto& M=*Mesh->Data;
                Points+=M.Points.GetAllocatedSize();
                Faces+=M.Faces.GetAllocatedSize();
                if(M.Lumen) Fields+=M.Lumen->Volume.AlwaysLoadedMip.GetAllocatedSize();
            }
            Components+=Parts;
            if(Parts!=(Pair.Value.Coarse?1:16) || (Pair.Value.Coarse && !S.Frontier.Distant(Pair.Key))) ++Invalid;
        }
        if(Coarse!=S.CoarseTiles || S.Frontier.Count) ++Invalid;
        InvalidHorizon|=Invalid!=0;
        Horizon+=FString::Printf(TEXT("%s,%d,%d,%d,%d,%d,%d,%d,%d,%d\n"),Label,S.Radius,S.Detail,
            Coarse,Protected,Components,Triangles,S.Upgrades,S.Downgrades,Invalid);
        const auto Memory=FPlatformMemory::GetStats();
        Samples+=FString::Printf(TEXT("%s,%d,%d,%d,%d,%d,%llu,%llu,%llu,%d,%d,%d,%d,%d,%.3f,%d,%d,%.1f,%.1f\n"),
            Label,S.Radius,S.Tiles.Num(),Simulated,Bodies,Shapes,Points,Faces,Fields,SdfLiveTraceGeometry.load(),
            S.Forest.Sites.Num(),S.SourceColumns,S.Promoted,S.Released,S.MaxPromotionMs,PeakQueue,MissedGround,
            Memory.UsedVirtual/1048576.,Memory.AvailableVirtual/1048576.);
    }
    int Cards=0, Step=0, Stable=0;
    double Previous=0, Departure=0, Landing=0;
    const TCHAR* Phase=TEXT("fill");
    FString Rows=TEXT("elapsed_ms,frame_ms,gpu_ms,phase,step,x,y,z,radius,resident,committed,staged,ready,cards,submit_ms,publish_ms,water_ms\n");

    FFlightBench()
    {
        auto* Limit=IConsoleManager::Get().FindConsoleVariable(TEXT("r.LumenScene.SurfaceCache.CardCapturesPerFrame"));
        if(!Limit) return;
        int32 Override=0;
        if(FParse::Value(FCommandLine::Get(),TEXT("SdfFlightCards="),Override) && Override>0)
            Limit->Set(Override,ECVF_SetByCode);
        Cards=Limit->GetInt();
    }

    bool Tick(FStreamState& S,APlayerController* PC,double Now,bool Ready,int Committed)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_FlightSample);
        auto* Player=CastChecked<ACharacter>(PC->GetPawn());
        auto* World=Player->GetWorld();
        auto* Stream=World->GetSubsystem<UTerrainStream>();
        PeakQueue=FMath::Max(PeakQueue,S.Promotions.Num());
        if(Departure && !TestStep && !Stream->GroundReady(Player->GetActorLocation())) ++MissedGround;
        const FVector P=Player->GetActorLocation()/100.;
        if(Previous)
            Rows+=FString::Printf(TEXT("%.3f,%.3f,%.3f,%s,%d,%.3f,%.3f,%.3f,%d,%d,%d,%d,%d,%d,%.3f,%.3f,%.3f\n"),
                (Now-S.Start)*1000.,(Now-Previous)*1000.,FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()),
                Phase,Step,P.X,P.Y,P.Z,S.Radius,S.Tiles.Num(),Committed-S.Upgrades-S.Downgrades,S.Staged.Num(),int(Ready),Cards,
                S.FrameCookSubmit,S.FrameSwap,S.FrameWater);
        Previous=Now;
        S.FrameCookSubmit=S.FrameSwap=S.FrameWater=0;
        auto Finish=[&](bool Success)
        {
            Sample(S,Success ? TEXT("finish") : TEXT("failed"));
            if(!FFileHelper::SaveStringToFile(Horizon,*(S.DistanceCapture/TEXT("horizon.csv"))) || InvalidHorizon) Success=false;
            if(!FFileHelper::SaveStringToFile(Samples,*(S.DistanceCapture/TEXT("simulation.csv")))) Success=false;
            if(Probe && !FFileHelper::SaveStringToFile(Checks,*(S.DistanceCapture/TEXT("probe.csv")))) Success=false;
            if(!FFileHelper::SaveStringToFile(Rows,*(S.DistanceCapture/TEXT("flight.csv")))) Success=false;
            FPlatformMisc::RequestExitWithStatus(false,Success && !MissedGround?0:1);
            return true;
        };
        if(Now-S.Start>120 || !Cards) return Finish(false);
        if(!Departure)
        {
            if(!Ready) return false;
            Phase=TEXT("idle");
            if(!Stable) Sample(S,TEXT("filled"));
            // Aim through the detail boundary. The ordinary flight mostly
            // looks down, so its captures alone cannot validate the horizon.
            if(Overlooks)
            {
                if(FScreenshotRequest::IsScreenshotRequested()) return false;
                const int Pose=Stable/100;
                if(Pose>=4)
                {
                    if(!Resize) return Finish(true);
                    if(Stable==400)
                    {
                        if(!S.CoarseTiles) return Finish(false);
                        OriginalDetail=S.Detail;
                        DetailRadius.AsVariable()->Set(S.Radius,ECVF_SetByConsole);
                    }
                    if(Stable==420)
                    {
                        Sample(S,TEXT("expanded"));
                        if(S.Detail!=S.Radius || S.CoarseTiles) return Finish(false);
                        DetailRadius.AsVariable()->Set(OriginalDetail,ECVF_SetByConsole);
                    }
                    if(++Stable==440) return Finish(S.Detail==OriginalDetail && S.CoarseTiles>0);
                    return false;
                }
                const FVector Directions[]={{-1,0,-.14},{0,-1,-.24},{1,0,-.34},{0,1,-.15}};
                const FVector Eye(22,-288,Pose==2?285.:160.);
                SdfViews::Apply(PC,{TEXT("Overlook"),Eye,Eye+Directions[Pose]});
                if(++Stable%100==0)
                    FScreenshotRequest::RequestScreenshot(S.DistanceCapture/FString::Printf(TEXT("Overlook%d.png"),Pose),false,false);
                return false;
            }
            if(++Stable<120) return false;
            Departure=Now;
            Stable=0;
        }
        if(TestStep)
        {
            if(!Ready || ++Stable<8) return false;
            Stable=0;
            const FVector Seam(5,-30650,11500),Far(32125,-30650,11500);
            const FVector ReturnSite=S.Radius>=S.Detail+4 ?
                FVector((S.Detail+3)*6400.+125,-30650,15000) : Far;
            auto Height=[&](FVector Top)
            {
                FHitResult Hit;
                return World->LineTraceSingleByChannel(Hit,Top,Top-FVector(0,0,15000),ECC_Visibility)
                    ? float(Hit.ImpactPoint.Z) : -FLT_MAX;
            };
            auto Jump=[&](FVector Top)
            {
                Player->SetActorLocation(Top);
                return !Stream->GroundReady(Top) && Height(Top)==-FLT_MAX;
            };
            auto Edit=[&](SdfAction Action){
                S.Commands.Add(SdfCommand{Action,{.05f,115,-306.5f},{0,-1,0},nullptr,0,{},{}});
            };
            const bool Ground=Stream->GroundReady(Player->GetActorLocation());
            const float H=Height(Seam);
            Checks+=FString::Printf(TEXT("%d,%.2f,%d,%d\n"),TestStep,H==-FLT_MAX ? -1.f:H,int(Ground),int(Stream->GroundReady(Seam)));
            if(!Ground) return Finish(false);
            using A=SdfAction;
            switch(TestStep++)
            {
            case 1:
                Sample(S,TEXT("landed"));
                S.Save=S.DistanceCapture/TEXT("probe.sdf");
                Player->SetActorEnableCollision(false);
                Player->GetCharacterMovement()->SetMovementMode(MOVE_Flying);
                Surface=H;
                Remote=11500-S.FocusDistance(Far,-FVector::UpVector,50000.f);
                if(H==-FLT_MAX || Remote<0 || !Jump(Far)) return Finish(false);
                break;
            case 2:
                if(FMath::Abs(Height(Far)-Remote)>1 || !Jump(Seam)) return Finish(false);
                break;
            case 3:
                if(FMath::Abs(H-Surface)>1) return Finish(false);
                Edit(A::Cut); break;
            case 4:
                CutSurface=H;
                if(H==-FLT_MAX || H>Surface-30 || Stream->LastChunks!=4) return Finish(false);
                Edit(A::Save); break;
            case 5:
                if(!FPaths::FileExists(S.Save) || !Jump(ReturnSite)) return Finish(false);
                break;
            case 6:
                if(Height(ReturnSite)==-FLT_MAX) return Finish(false);
                Sample(S,TEXT("teleported"));
                Edit(A::Undo); break;
            case 7:
                if(Stream->LastChunks!=4 || !Jump(Seam)) return Finish(false);
                break;
            case 8:
                if(FMath::Abs(H-Surface)>1) return Finish(false);
                Edit(A::Redo); break;
            case 9:
                if(FMath::Abs(H-CutSurface)>1) return Finish(false);
                Edit(A::Undo); break;
            case 10:
                if(FMath::Abs(H-Surface)>1) return Finish(false);
                Edit(A::Load); break;
            case 11:
                if(FMath::Abs(H-CutSurface)>1) return Finish(false);
                Edit(A::Undo); break;
            case 12:
                if(FMath::Abs(H-Surface)>1) return Finish(false);
                Sample(S,TEXT("before_gc"));
                GEngine->ForceGarbageCollection(true);
                break;
            default: return Finish(FMath::Abs(H-Surface)<=1);
            }
            return false;
        }
        if(Landing)
        {
            auto* Move=Player->GetCharacterMovement();
            if(Now-Landing>8 || P.Z<48.) return Finish(false);
            if(!Move->IsMovingOnGround()) return false;
            if(P.X>-1.)
            {
                Phase=TEXT("walk");
                Player->AddMovementInput(-FVector::ForwardVector,1,true);
                return false;
            }
            Move->StopMovementImmediately();
            Phase=TEXT("landed");
            if(!Ready || ++Stable<60) return false;
            if(!Probe) return Finish(true);
            Phase=TEXT("probe");
            Stable=0;
            TestStep=1;
            return false;
        }

        // Leave the workshop going west at 15 m/s, boost to 45 m/s,
        // swing northeast through negative tiles, then return over the cove.
        const double Time=Views ? Step/60. : Now-Departure;
        ++Step;
        Phase=TEXT("flight");
        FVector Eye,Direction;
        if(Time<5.6)
        {
            Eye={-8.-15.*FMath::Min(2.,Time)-45.*FMath::Max(0.,Time-2.),-306.,75.};
            Direction={-1,0,-.55};
        }
        else if(Time<10.1)
        {
            Eye=FMath::Lerp(FVector(-200,-306,75),FVector(-57,-163,75),(Time-5.6)/4.5);
            Direction={1,1,-.85};
        }
        else
        {
            Eye=FMath::Lerp(FVector(-57,-163,75),FVector(1,-306.5,57),FMath::Min(1.,(Time-10.1)/3.5));
            Direction={.4,-1,-.56};
        }
        SdfViews::Apply(PC,{TEXT("Flight"),Eye,Eye+Direction});
        if(Views && !FScreenshotRequest::IsScreenshotRequested() &&
           (Step%30==0 || Step==338 || Step==608 || Step==819 || Step==827))
            FScreenshotRequest::RequestScreenshot(S.DistanceCapture/FString::Printf(TEXT("Flight%04d.png"),Step),false,false);
        if(Time<13.6) return false;
        Phase=TEXT("recovery");
        if(!Ready || ++Stable<120 || FScreenshotRequest::IsScreenshotRequested()) return false;
        Stable=0;
        Landing=Now;
        Phase=TEXT("landing");
        Player->SetActorLocation(FVector(100,-30650,5300));
        Player->SetActorEnableCollision(true);
        Player->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        return false;
    }
};

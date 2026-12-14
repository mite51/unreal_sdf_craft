// A synchronous control for benchmarks/runtime_terrain_bench.cpp.
// Single frame in flight. Never stall the interactive streaming path.
struct FWindowBench
{
    decltype(&SdfBenchmarkWindow) Prepare=nullptr;
    int X=0,Z=-5,Phase=-1,Iteration=0,Repetitions=40;
    double Started=0,Build=0,Source=0,Mesh=0,Adaptive=0,Kernel=0,Convert=0,Transfer=0;
    int Batches=0,Parts=0,Misses=0;
    int64 CopyBytes=0,HostBytes=0;
    FString Table=TEXT("operation,index,wall_ms,build_ms,source_ms,mesh_ms,adaptive_ms,kernel_ms,convert_ms,transfer_ms,gpu_ms,batches,parts,fallback,copy_bytes,host_mesh_bytes\n");
    void Stop(FStreamState& S,const FString& Reason)
    {
        FFileHelper::SaveStringToFile(Reason,*(S.Test/TEXT("failure.txt")));
        FPlatformMisc::RequestExitWithStatus(false,1);
    }

    void Tick(FStreamState& S,AActor* Root,APlayerController* PC,UMaterialInterface* Material)
    {
        if(Phase==5) return;
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_Window);
        static const TCHAR* Names[]={TEXT("initial_load"),TEXT("full_remesh"),TEXT("cross_64_border_edit"),TEXT("stream_64_blocks"),TEXT("steady_frame")};
        // Tick N+1 follows the scene submission for sample N. Include all
        // work through completion, including render-thread and RHI waits.
        ENQUEUE_RENDER_COMMAND(SdfFinishWindow)([](FRHICommandListImmediate& Cmd){Cmd.SubmitAndBlockUntilGPUIdle();});
        FlushRenderingCommands();
        const double Now=FPlatformTime::Seconds();
        if(Phase==-1)
        {
            FString Scene;
            FParse::Value(FCommandLine::Get(),TEXT("SdfWindow="),Scene);
            FParse::Value(FCommandLine::Get(),TEXT("SdfReps="),Repetitions);
            if(Scene==TEXT("mountain")) { X=-1; Z=-6; }
            else if(Scene!=TEXT("hillside") && Scene!=TEXT("showcase")) return Stop(S,TEXT("Invalid window scene"));
            auto& Native=*S.Native;
            Prepare=reinterpret_cast<decltype(Prepare)>(FPlatformProcess::GetDllExport(Native.Library,TEXT("SdfBenchmarkWindow")));
            if(!Prepare || Native.Prefabs || S.Pending.IsValid() || Repetitions<1 || Repetitions>1000 ||
               GEngine->GameViewport->Viewport->GetSizeXY()!=FIntPoint(960,540))
                return Stop(S,TEXT("Expected procedural 960x540 window and current CUDA DLL"));
            if(!Native.Session) Native.Session=Native.Create(Native.Device.Get());
            Native.Baseline=true; // render-only partitions, no gameplay collision
            Native.Initialized=true;
            if(Scene==TEXT("showcase"))
            {
                SdfCommand Cmd{};
                Cmd.Action=SdfAction::Workshop;
                SdfResult R{};
                if(!Native.Edit(Native.Session,&Cmd,&R)) return Stop(S,UTF8_TO_TCHAR(R.Message));
            }
            PC->GetLocalPlayer()->AspectRatioAxisConstraint=AspectRatio_MaintainXFOV;
            PC->FOV(2*FMath::RadiansToDegrees(FMath::Atan(FMath::Tan(.6f)*16.f/9.f)));
            Phase=0;
            return;
        }
        if(Started)
        {
            if(Iteration>=0)
                Table+=FString::Printf(TEXT("%s,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%d,%d,%lld,%lld\n"),
                    Names[Phase],Iteration,(Now-Started)*1000.,Build,Source,Mesh,Adaptive,Kernel,Convert,Transfer,
                    double(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles())),Batches,Parts,Misses,CopyBytes,HostBytes);
            if(++Iteration>=(Phase==0?1:Phase==3?6:Repetitions))
            {
                ++Phase;
                Iteration=Phase==3?0:-3;
                FFileHelper::SaveStringToFile(Table,*(S.Test/TEXT("window.csv")));
                if(Phase==5)
                {
                    FScreenshotRequest::OnScreenshotRequestProcessed().AddLambda([]{FPlatformMisc::RequestExit(false);});
                    FScreenshotRequest::RequestScreenshot(S.Test/TEXT("Steady.png"),false,false);
                    return;
                }
            }
        }
        CopyBytes=HostBytes=Batches=Parts=Misses=0;
        Source=Mesh=Adaptive=Kernel=Convert=Transfer=0;
        if(Phase==3) ++X;
        Started=FPlatformTime::Seconds();
        if(Phase!=4)
        {
            SdfWindow Data{};
            if(const char* Error=Prepare(S.Native->Session,X,Z,Phase==2,Iteration&1,&Data))
                return Stop(S,UTF8_TO_TCHAR(Error));
            if(Data.Sources!=100) return Stop(S,TEXT("Expected 8x8 and halo"));
            Source=1000.*(FPlatformTime::Seconds()-Started);
            const FVector Eye(X*64+64,Z*64+198,Data.Height+65);
            PC->GetPawn()->SetActorLocation(Eye*100.-FVector(0,0,PC->GetPawn()->BaseEyeHeight));
            PC->SetControlRotation(FVector(0,-134,-65).Rotation());
            auto Drop=[](USdfTileComponent* C){if(C){ C->DestroyComponent(); C->Data.Reset(); }};
            for(auto It=S.Tiles.CreateIterator();It;++It)
                if(It.Key().X<X)
                {
                    for(auto* Old:It.Value().Mesh) Drop(Old);
                    It.RemoveCurrent();
                }
            for(int I=0;I<4;++I)
            {
                const FIntPoint Key(X+I%2,Z+I/2);
                uint16 Mask=Phase==1 || !S.Tiles.Contains(Key)?0xffff:Data.Masks[I];
                if(!Mask) continue;
                auto Tile=MakeTile(S.Native,Key,Mask);
                if(!Tile->Error.IsEmpty()) return Stop(S,Tile->Error);
                ++Batches;
                Source+=Tile->Metrics.SourceMs;
                Mesh+=Tile->Metrics.MeshMs;
                Adaptive+=Tile->Metrics.AdaptiveMs;
                Kernel+=Tile->Metrics.KernelMs;
                Convert+=Tile->Converted;
                Transfer+=Tile->TransferMs;
                CopyBytes+=Tile->Upload.Bytes;
                HostBytes+=Tile->Upload.HostMeshBytes;
                if(Tile->Upload.Mask)
                {
                    SdfQueueTransfer(Tile->Upload,Tile->Mesh);
                    S.SubmittedTransfers=true;
                }
                else ++Misses;
                auto& Group=S.Tiles.FindOrAdd(Key);
                for(int N=0;N<16;++N) if(Tile->Mesh[N])
                {
                    ++Parts;
                    Drop(Group.Mesh[N]);
                    auto* C=Group.Mesh[N]=NewObject<USdfTileComponent>(Root);
                    Root->AddInstanceComponent(C);
                    C->Data=MoveTemp(Tile->Mesh[N]);
                    C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                    C->SetWorldLocation(FVector(Key.X*6400.,Key.Y*6400.,0));
                    C->SetMaterial(0,Material);
                    C->RegisterComponent();
                }
            }
            if(S.Tiles.Num()!=4 || (Phase==2 && Batches!=2)) return Stop(S,TEXT("Unexpected window coverage"));
        }
        Build=1000.*(FPlatformTime::Seconds()-Started);
    }
};

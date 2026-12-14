// Packaged streaming checks use the same targeting and collision oracle as
// the workshop journey. This driver also ticks while a worker owns the world.
struct FStreamAudit : FWorkshopJourney
{
    enum ETest { Initial, West, Burst, Revert, RestoreSave, Leave, Bounce, Return, Grow, Finish };
    ETest Test=Initial;
    int Pass=0, Evicted=0, Stale=0, Priority=0, Dispatched=0;
    bool Draining=false;
    TArray<TWeakPtr<FSdfRenderData>> Retired;
    double SeamY=0;
    double Original[2]{}, CutDepth[2]{};
    FString Events=TEXT("event,x,y,live,staged,commands,working_mib\n");

    void Event(const TCHAR* Name, FIntPoint Key, const FStreamState& S)
    {
        Events+=FString::Printf(TEXT("%s,%d,%d,%d,%d,%d,%llu\n"),Name,Key.X,Key.Y,
            S.Tiles.Num(),S.Staged.Num(),S.Commands.Num(),uint64(FPlatformMemory::GetStats().UsedPhysical>>20));
    }

    void Dispatch(FIntPoint Key,FIntPoint Center,const FStreamState& S)
    {
        if(!S.Tiles.Contains(Center) && !S.Staged.Contains(Center))
        {
            if(Key!=Center) Fail(TEXT("center tile first even at a negative tile corner"));
            ++Priority;
        }
        Event(TEXT("dispatch"),Key,S);
    }

    void TickStress(FStreamState& S,APlayerController* PC,bool Ready)
    {
        if(Failed || Draining) return;
        auto* Player=CastChecked<ACharacter>(PC->GetPawn());
        auto Move=[&](double X,double Y=-306.5) { Player->SetActorLocation(FVector(X,Y,85)*100); };
        auto Radius=[&](int R) { S.Radius=R; S.Target=(2*R+1)*(2*R+1); };
        auto Resize=[](int W,int H) { FSystemResolution::RequestResolutionChange(W,H,EWindowMode::Windowed); };
        auto Size=[](){ return GEngine->GameViewport->Viewport->GetSizeXY(); };
        if(Test==Leave && S.Editing.IsValid())
        {
            // Move before pickup, even if a very fast producer is already done.
            Begin(TEXT("Evict while undo is outstanding"),{-256,-320,85});
            Move(-256,-320);
            Resize(960,540);
            Test=Bounce;
            return;
        }
        if(Test==Bounce && S.Pending.IsValid())
        {
            if(!S.Tiles.IsEmpty() || !S.Staged.IsEmpty()) Fail(TEXT("empty neighborhood after teleport"));
            Begin(TEXT("Reject outstanding center build and shrink radius"),{-63.9,-306.5,85});
            Move(-63.9);
            Radius(0);
            Test=Return;
            return;
        }
        if(!Ready) return;
        for(const auto& Pair:S.Tiles)
            for(const auto* M:Pair.Value.Mesh)
                if(!M || !M->IsRegistered() || !M->Cooked || M->Failed)
                { Fail(TEXT("complete tile with 16 registered cooked partitions")); return; }
        auto Queue=[&](A Kind){ S.Commands.Add(Ray(Kind,{-63.95,SeamY,90},FVector::DownVector)); };
        auto Depth=[&](int N){return Probe(S,Player,N?TEXT("east"):TEXT("west"),{N?-63.95:-64.05,SeamY,90});};
        auto Verify=[&](const double* Expected)
        {
            for(int N=0;N<2;++N)
                if(FMath::Abs(Depth(N)-Expected[N])>.03)
                    Fail(FString::Printf(TEXT("restored depth %.4fm within 3cm"),Expected[N]));
        };
        switch(Test)
        {
        case Initial:
            Begin(TEXT("Negative tile seam"),{-63.9,-306.5,85});
            Move(-63.9);
            Test=West;
            break;
        case West:
            if(Pass==0)
            {
                // Tree voxels are selectable but leaves do not block a pawn.
                // Find a pair of unobstructed terrain rays for the cut.
                for(int Row=0;Row<24 && !SeamY;++Row)
                {
                    const double Y=-306.5+Row;
                    bool Clear=true;
                    for(double X:{-64.05,-63.95})
                    {
                        auto Cmd=Ray(A::Pick,{X,Y,90},FVector::DownVector);
                        SdfResult Hit{};
                        if(!S.Native->Edit(S.Native->Session,&Cmd,&Hit) || !Hit.HasHit || Hit.Material>=14)
                            Clear=false;
                    }
                    if(Clear) SeamY=Y;
                }
                if(!SeamY) { Fail(TEXT("clear terrain seam")); return; }
                for(int N=0;N<2;++N) Original[N]=Depth(N);
            }
            else Verify(Original);
            Begin(TEXT("Queue cut, undo, redo and save across X=-64"),{-63.95,SeamY,90});
            Queue(A::Cut); Queue(A::Undo); Queue(A::Redo); Queue(A::Save);
            Test=Burst;
            break;
        case Burst:
            for(int N=0;N<2;++N)
            {
                CutDepth[N]=Depth(N);
                if(CutDepth[N]<Original[N]+.5) Fail(TEXT("cut lowers both sides at least 50cm"));
            }
            Queue(A::Undo);
            Test=Revert;
            break;
        case Revert:
            Verify(Original);
            Queue(A::Load);
            Test=RestoreSave;
            break;
        case RestoreSave:
            Verify(CutDepth);
            Queue(A::Undo);
            Test=Leave;
            break;
        case Return:
            if(Size()!=FIntPoint(960,540)) return;
            if(!S.Tiles.Contains({-1,-5}) || S.Tiles.Num()!=1)
                Fail(TEXT("only the returned center tile at radius zero"));
            Note(TEXT("Resized 960x540, radius 0"));
            Resize(1280,720);
            Radius(1);
            Test=Grow;
            break;
        case Grow:
        {
            if(Size()!=FIntPoint(1280,720)) return;
            Note(TEXT("Restored 1280x720, radius 1"));
            Verify(Original);
            // Only the test flushes. A retired mesh may still be held by
            // its scene proxy until render commands have been consumed.
            FlushRenderingCommands();
            int Held=0;
            for(const auto& Data:Retired) Held+=Data.IsValid();
            Note(FString::Printf(TEXT("retired %d meshes, still referenced %d"),Retired.Num(),Held));
            if(Held) Fail(TEXT("retired mesh data released without garbage collection"));
            Retired.Reset();
            Event(TEXT("returned"),{-1,-5},S);
            if(++Pass<3) Test=West;
            else
            {
                if(Stale<Pass*2 || Priority<Pass*2 || Evicted<Pass*9)
                    Fail(TEXT("rejected jobs, priority dispatches and full evictions every pass"));
                Begin(TEXT("Teardown during fresh edit with undo queued"),{-63.95,SeamY,90});
                Queue(A::Cut); Queue(A::Undo);
                Test=Finish;
            }
            break;
        }
        default: break;
        }
    }
};

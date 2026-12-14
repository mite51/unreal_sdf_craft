// Included after FStreamState. Only the opt-in, isolated workshop replay uses
// this driver. Positions below use Unreal axes in metres, Z up.
struct FWorkshopJourney
{
    enum EStage
    {
        Start, WalkTile, WalkChunk, CheckTile, UndoTile, RedoTile, ConfirmTile,
        Mine, Paint, Carve, WalkArch, Torch, BreakSupport, Restore, Shaft,
        CloseShaft, Damage, DigDown, DigAcross, Connect, LightBore, Save, Saved, Loaded,
        Fly, Away, Returned, Views, Done
    };
    using A=SdfAction;
    EStage Stage=Start;
    bool Reload=false, Failed=false;
    FString Dir, Action=TEXT("Start workshop"), Log;
    FVector At=FVector::ZeroVector;
    int Frame=0, Count=0, View=0, Wet=0, Sky=0;
    double BeginWalk=0, NextMine=0, MineHeight=0, Left=0, Right=0, CutLeft=0, CutRight=0;
    FIntPoint Neighbor=FIntPoint::ZeroValue;
    const FIntPoint Tree{45,-314};
    const FVector Seam{.05,-306.5,70}, Pit{2.5,-306.5,65}, Terrace{16,-296,51.5};
    const FVector Mount{11,-301,51.5}, Roof{16.5,-301.5,52};
    const FVector Bore{-40,-215,42}, Dry{-37,-215,42}, Bank{-43,-223,42.4};
    const FVector Bridge{-5.5,-324.8,55};
    const FVector In{0,-1,0};

    void Note(const FString& Line)
    {
        Log+=Line+TEXT("\n");
        // Keep the full record in memory. The final result is written once,
        // independently of readers monitoring the progress log.
        FFileHelper::SaveStringToFile(Log,*(Dir/TEXT("journey.log")));
    }

    void Fail(const FString& Expected)
    {
        if(Failed) return;
        Failed=true;
        Note(FString::Printf(TEXT("FAIL %s at %s, expected %s"),*Action,*At.ToString(),*Expected));
        FFileHelper::SaveStringToFile(Log,*(Dir/TEXT("result.txt")));
        FPlatformMisc::RequestExitWithStatus(false,1);
    }

    void Begin(const TCHAR* Name,FVector Where)
    {
        if(Failed) return;
        At=Where;
        Action=Name;
        Note(FString::Printf(TEXT("%s at %s"),Name,*Where.ToString()));
    }

    static SdfCommand Ray(A Kind,FVector P,FVector D)
    {
        return {Kind,{float(P.X),float(P.Z),float(P.Y)},{float(D.X),float(D.Z),float(D.Y)},nullptr,0,{},{}};
    }

    void Send(FStreamState& S,EStage Next,const TCHAR* Name,A Kind,FVector P,FVector D=FVector::DownVector)
    {
        if(Failed) return;
        Begin(Name,P);
        S.Commands.Add(Ray(Kind,P,D));
        Stage=Next;
    }

    // Query only after Ready(), when no worker owns the native session.
    // Compare native targeting and independently cooked Chaos geometry.
    double Probe(FStreamState& S,ACharacter* Player,const TCHAR* Name,FVector P,
                 FVector D=FVector::DownVector,SdfResult* Surface=nullptr,FString* Rows=nullptr)
    {
        if(Failed) return 0;
        Begin(Name,P);
        SdfResult Hit{};
        auto Cmd=Ray(A::Pick,P,D);
        if(!S.Native->Edit(S.Native->Session,&Cmd,&Hit) || !Hit.HasHit)
        {
            Fail(TEXT("native surface in reach"));
            return 0;
        }
        const double Pick=(FVector(Hit.Hit[0],Hit.Hit[2],Hit.Hit[1])-P).Dot(D);
        FHitResult Contact;
        FCollisionQueryParams Query;
        Query.AddIgnoredActor(Player);
        if(!Player->GetWorld()->LineTraceSingleByChannel(Contact,P*100,(P+D*96)*100,ECC_Visibility,Query))
        {
            Fail(TEXT("blocking terrain collision"));
            return 0;
        }
        const double Distance=Contact.Distance/100.;
        if(FMath::Abs(Pick-Distance)>.20)
            Fail(FString::Printf(TEXT("pick %.3fm and collision %.3fm within 20cm"),Pick,Distance));
        Note(FString::Printf(TEXT("Ray %s pick %.5fm collision %.5fm material %u finish %u"),
            *D.ToString(),Pick,Distance,unsigned(Hit.Material),unsigned(Hit.Finish)));
        if(Surface) *Surface=Hit;
        if(Rows)
            *Rows+=FString::Printf(TEXT("%s.pick_m,%.5f,0.02\n%s.collision_m,%.5f,0.03\n%s.material,%u,0\n%s.finish,%u,0\n"),
                Name,Pick,Name,Distance,Name,unsigned(Hit.Material),Name,unsigned(Hit.Finish));
        return Distance;
    }

    Cave::Light LightAt(FStreamState& S,FVector P)
    {
        const int X=FMath::FloorToInt(P.X),Y=FMath::FloorToInt(P.Y),Z=FMath::FloorToInt(P.Z);
        auto& Live=S.Lighting.Field.live;
        auto Found=Live.find({X>>4,Y>>4});
        if(Found==Live.end() || Z<0 || Z>=128) { Fail(TEXT("resident light brick")); return {}; }
        return Found->second->cells[(X&15)+16*(Y&15)+256*Z];
    }

    void CheckLamp(FStreamState& S,bool Present,bool Underground=false)
    {
        const auto& L=S.Lighting;
        const int Expected=int(Present)+int(Underground);
        if(L.Lamps.Num()!=Expected || L.Flames.Num()!=Expected || int(L.Field.sources.size())!=Expected)
        {
            Fail(FString::Printf(TEXT("%d supported torches, flames and sources, got %d, %d, %d"),
                Expected,L.Lamps.Num(),L.Flames.Num(),int(L.Field.sources.size())));
            return;
        }
        const auto Power=LightAt(S,{12.5,-300.5,51.5}).torch;
        Note(FString::Printf(TEXT("Torch power %d, mounted %d"),int(Power),L.Lamps.Num()));
        if(Present ? Power==0 : Power!=0)
            Fail(FString::Printf(TEXT("torch channel %s, got %d"),Present?TEXT("lit"):TEXT("dark"),int(Power)));
    }

    void Walk(ACharacter* Player,FVector From,FVector Direction,double Length,EStage Next,const TCHAR* Name)
    {
        auto* Move=Player->GetCharacterMovement();
        const double Now=Player->GetWorld()->GetTimeSeconds();
        if(!BeginWalk)
        {
            Begin(Name,From);
            BeginWalk=Now;
            Move->StopMovementImmediately();
            Player->SetActorLocation(From*100);
            Player->SetActorEnableCollision(true);
            Move->SetMovementMode(MOVE_Falling);
            return;
        }
        const FVector P=Player->GetActorLocation()/100.;
        if(Now-BeginWalk>6 || P.Z<48)
        {
            Fail(FString::Printf(TEXT("grounded crossing of %.2fm, reached %s mode %d"),Length,*P.ToString(),int(Move->MovementMode)));
            return;
        }
        if(!Move->IsMovingOnGround()) return;
        if((P-From).Dot(Direction)<Length)
        {
            Player->AddMovementInput(Direction,1,true);
            return;
        }
        Note(TEXT("Grounded at ")+P.ToString());
        Move->StopMovementImmediately();
        Player->SetActorEnableCollision(false);
        Move->SetMovementMode(MOVE_Flying);
        BeginWalk=0;
        Stage=Next;
    }

    bool DryTunnel(FStreamState& S,ACharacter* Player,FString* Rows=nullptr)
    {
        const double Top=Probe(S,Player,TEXT("dry_tunnel_roof"),Dry,FVector::UpVector,nullptr,Rows);
        const double Bottom=Probe(S,Player,TEXT("dry_tunnel_floor"),Dry,FVector::DownVector,nullptr,Rows);
        if(Top<.7 || Top>2 || Bottom<.7 || Bottom>2 || S.Pools[0].Submerged(Dry*100))
            Fail(TEXT("dry air between solid floor and roof below the cove waterline"));
        return !Failed;
    }

    void Snapshot(FStreamState& S,ACharacter* Player,const TCHAR* Name)
    {
        FString Rows=TEXT("probe,value,tolerance\n");
        auto Down=[&](const TCHAR* Key,FVector P)
        {
            return Probe(S,Player,Key,P,FVector::DownVector,nullptr,&Rows);
        };
        Down(TEXT("west"),{-.05,Seam.Y,Seam.Z});
        Down(TEXT("east"),Seam);
        Down(TEXT("mine"),Pit);
        Down(TEXT("terrace_west"),{15.5,-296,52});
        Down(TEXT("terrace_east"),{16.5,-296,52});
        SdfResult Surface{};
        Probe(S,Player,TEXT("terrace"),Terrace,FVector::DownVector,&Surface,&Rows);
        if(Surface.Finish!=1) Fail(TEXT("painted grass finish"));
        if(Probe(S,Player,TEXT("arch"),Terrace,In,nullptr,&Rows)<5) Fail(TEXT("open arch to workshop interior"));
        Probe(S,Player,TEXT("shaft"),Roof,FVector::UpVector,nullptr,&Rows);
        Down(TEXT("bridge"),Bridge);
        Down(TEXT("tunnel"),Mount);
        const double Support=Probe(S,Player,TEXT("torch_support"),Mount,FVector::ForwardVector,nullptr,&Rows);
        CheckLamp(S,true,true);
        if(Failed) return;
        const auto& L=S.Lighting.Lamps[0];
        if(FMath::Abs(L.X-Mount.X-Support)>.2 || FMath::Abs(L.Y-Mount.Z)>.05 || FMath::Abs(L.Z-Mount.Y)>.05)
            Fail(TEXT("torch on the picked wall"));
        Rows+=FString::Printf(TEXT("torch.x,%.5f,0.001\ntorch.y,%.5f,0.001\ntorch.z,%.5f,0.001\ntorch.channel,%d,0\nshaft.sky,%d,0\n"),
            L.X,L.Z,L.Y,int(LightAt(S,{12.5,-300.5,51.5}).torch),int(LightAt(S,Roof).sky));
        if(!DryTunnel(S,Player,&Rows)) return;
        const double Wall=Probe(S,Player,TEXT("bore_support"),Dry,FVector::ForwardVector,nullptr,&Rows);
        const auto& Lamp=S.Lighting.Lamps[1];
        const auto Power=LightAt(S,Dry).torch;
        if(FMath::Abs(Lamp.X-Dry.X-Wall)>.2 || FMath::Abs(Lamp.Y-Dry.Z)>.05 || FMath::Abs(Lamp.Z-Dry.Y)>.05 || !Power)
            Fail(TEXT("lit torch on the dry tunnel end wall"));
        Rows+=FString::Printf(TEXT("bore.x,%.5f,0.001\nbore.y,%.5f,0.001\nbore.z,%.5f,0.001\nbore.channel,%d,0\n"),
            Lamp.X,Lamp.Z,Lamp.Y,int(Power));
        Begin(TEXT("Connected basins"),Bank);
        if(!S.Pools[0].Submerged({-4300,-22300,4200}) || !S.Pools[1].Submerged({-550,-32480,4800}))
            Fail(TEXT("wet cove and bridge springs"));
        Rows+=FString::Printf(TEXT("cove.cells,%d,4\nbridge.cells,%d,4\n"),S.Pools[0].Grid->surface,S.Pools[1].Grid->surface);
        Begin(TEXT("Dusk clock"),Terrace);
        if(!S.Lighting.Paused || FMath::Abs(S.Lighting.Hour-17.75f)>.001) Fail(TEXT("paused at 17.75 hours"));
        Rows+=FString::Printf(TEXT("hour,%.3f,0.001\npaused,%d,0\n"),S.Lighting.Hour,int(S.Lighting.Paused));
        Begin(TEXT("Damaged tree"),{45,-314,50});
        const auto* Site=S.Forest.Sites.Find(Tree);
        if(!Site || !Site->Damaged || !Site->Damage || Site->Batch) { Fail(TEXT("one damaged replacement")); return; }
        Rows+=FString::Printf(TEXT("tree.damage,%llu,0\nneighbor.x,%d,0\nneighbor.y,%d,0\n"),Site->Damage,Neighbor.X,Neighbor.Y);
        Begin(TEXT("Intact neighbor"),{double(Neighbor.X),double(Neighbor.Y),50});
        const auto* Other=S.Forest.Sites.Find(Neighbor);
        if(!Other || !Other->Batch || Other->Damaged || Other->Damage) Fail(TEXT("neighbor still instanced"));
        if(!FFileHelper::SaveStringToFile(Rows,*(Dir/(FString(Name)+TEXT(".csv"))))) Fail(TEXT("writable probe file"));
    }

    void Tick(FStreamState& S,APlayerController* PC)
    {
        if(Failed || FScreenshotRequest::IsScreenshotRequested()) return;
        auto* Player=CastChecked<ACharacter>(PC->GetPawn());
        const FVector West{-.05,Seam.Y,Seam.Z};
        const FVector Crown{45.5,-313.5,85};
        switch(Stage)
        {
        case Start:
        {
            Begin(TEXT("Fresh hillside"),Crown);
            const auto* Site=S.Forest.Sites.Find(Tree);
            if(!Site || !Site->Batch || Site->Damage) { Fail(TEXT("intact prefab at 45,-314")); break; }
            int Best=INT_MAX;
            for(const auto& Pair:S.Forest.Sites)
            {
                const auto K=Pair.Key;
                if(K==Tree || !Pair.Value.Batch || Pair.Value.Damage) continue;
                const int Dist=(K-Tree).SizeSquared();
                if(Dist<Best || (Dist==Best && (K.X<Neighbor.X || (K.X==Neighbor.X && K.Y<Neighbor.Y))))
                {
                    Neighbor=K;
                    Best=Dist;
                }
            }
            if(Best==INT_MAX) { Fail(TEXT("an intact neighboring instance")); break; }
            Wet=S.Pools[0].Grid->surface;
            SdfResult Surface{};
            Probe(S,Player,TEXT("Unpainted terrace"),Terrace,FVector::DownVector,&Surface);
            if(Surface.Finish || !S.Lighting.Lamps.IsEmpty() || S.Lighting.Hour!=12.f || Wet<100)
                Fail(TEXT("bare terrace, no torches, noon and connected cove"));
            if(Reload) Send(S,Loaded,TEXT("Load dusk save"),A::Load,Terrace);
            else Stage=WalkTile;
            break;
        }
        case WalkTile:
            Walk(Player,{1,-306.5,53},-FVector::ForwardVector,2,WalkChunk,TEXT("Walk across x=0 tile seam"));
            break;
        case WalkChunk:
            Walk(Player,{16.75,-296,53.5},-FVector::ForwardVector,1.5,CheckTile,TEXT("Walk across x=16 chunk seam"));
            break;
        case CheckTile:
            Left=Probe(S,Player,TEXT("Original west"),West);
            Right=Probe(S,Player,TEXT("Original east"),Seam);
            Send(S,UndoTile,TEXT("Cut across x=0"),A::Cut,Seam);
            break;
        case UndoTile:
            CutLeft=Probe(S,Player,TEXT("Cut west"),West);
            CutRight=Probe(S,Player,TEXT("Cut east"),Seam);
            if(CutLeft-Left<.8 || CutRight-Right<.8) Fail(TEXT("both collision heights lowered by at least 80cm"));
            Send(S,RedoTile,TEXT("Undo seam cut"),A::Undo,Seam);
            break;
        case RedoTile:
            if(FMath::Abs(Left-Probe(S,Player,TEXT("Undo west"),West))>.02 ||
               FMath::Abs(Right-Probe(S,Player,TEXT("Undo east"),Seam))>.02) Fail(TEXT("original seam heights"));
            Send(S,ConfirmTile,TEXT("Redo seam cut"),A::Redo,Seam);
            break;
        case ConfirmTile:
            if(FMath::Abs(CutLeft-Probe(S,Player,TEXT("Redo west"),West))>.02 ||
               FMath::Abs(CutRight-Probe(S,Player,TEXT("Redo east"),Seam))>.02) Fail(TEXT("carved seam heights"));
            Stage=Mine;
            break;
        case Mine:
        {
            const double Now=Player->GetWorld()->GetTimeSeconds();
            if(Now<NextMine) break;
            const double Depth=Probe(S,Player,TEXT("Continuous mining"),Pit);
            if(Count && Depth<MineHeight+.1) Fail(TEXT("collision recedes on every mine"));
            MineHeight=Depth;
            if(Count==3) { Stage=Paint; Count=0; break; }
            ++Count;
            NextMine=Now+.15;
            Send(S,Mine,TEXT("Mine"),A::Mine,Pit);
            break;
        }
        case Paint:
            Send(S,Carve,TEXT("Paint grass"),A::Paint,Terrace);
            break;
        case Carve:
        {
            SdfResult Surface{};
            Probe(S,Player,TEXT("Grass terrace"),Terrace,FVector::DownVector,&Surface);
            if(Surface.Finish!=1) Fail(TEXT("grass finish"));
            if(Probe(S,Player,TEXT("Original front wall"),Terrace,In)>2.5) Fail(TEXT("solid wall within 2.5m"));
            Send(S,WalkArch,TEXT("Carve front arch"),A::Cut,Terrace,In);
            break;
        }
        case WalkArch:
            if(!BeginWalk && Probe(S,Player,TEXT("Open arch"),Terrace,In)<5) Fail(TEXT("clear sight into room"));
            Walk(Player,{16,-296,52},In,3.6,Torch,TEXT("Walk through carved arch"));
            break;
        case Torch:
            Send(S,BreakSupport,TEXT("Mount tunnel torch"),A::Torch,Mount,FVector::ForwardVector);
            break;
        case BreakSupport:
            CheckLamp(S,true);
            Send(S,Restore,TEXT("Remove torch support"),A::Cut,Mount,FVector::ForwardVector);
            break;
        case Restore:
            CheckLamp(S,false);
            Send(S,Shaft,TEXT("Undo support removal"),A::Undo,Mount);
            break;
        case Shaft:
            CheckLamp(S,true);
            Sky=LightAt(S,Roof).sky;
            Note(FString::Printf(TEXT("Closed shaft sky %d"),Sky));
            Probe(S,Player,TEXT("Workshop roof"),Roof,FVector::UpVector);
            Send(S,CloseShaft,TEXT("Open roof shaft"),A::Cut,Roof,FVector::UpVector);
            break;
        case CloseShaft:
            Note(FString::Printf(TEXT("Open shaft sky %d"),int(LightAt(S,Roof).sky)));
            if(LightAt(S,Roof).sky!=15 || Sky>=15 ||
               Player->GetWorld()->LineTraceTestByChannel(Roof*100,Roof*100+FVector(0,0,1200),ECC_Visibility))
                Fail(FString::Printf(TEXT("clear shaft and increased skylight, got %d to %d"),Sky,int(LightAt(S,Roof).sky)));
            Send(S,Damage,TEXT("Close shaft"),A::Undo,Roof);
            break;
        case Damage:
            Probe(S,Player,TEXT("Restored workshop roof"),Roof,FVector::UpVector);
            if(LightAt(S,Roof).sky!=Sky) Fail(TEXT("original sky channel after closing"));
            Send(S,DigDown,TEXT("Mine prefab crown"),A::Mine,Crown);
            break;
        case DigDown:
            if(!S.Forest.Sites.Contains(Tree) || !S.Forest.Sites[Tree].Damaged) Fail(TEXT("damaged tree mesh"));
            Send(S,++Count==3?DigAcross:DigDown,TEXT("Dig dry entrance"),A::Cut,{-40,-215,49});
            if(Stage==DigAcross) Count=0;
            break;
        case DigAcross:
            Send(S,++Count==2?Connect:DigAcross,TEXT("Dig side tunnel"),A::Cut,Bore,FVector::ForwardVector);
            break;
        case Connect:
            if(!DryTunnel(S,Player)) break;
            if(FMath::Abs(S.Pools[0].Grid->surface-Wet)>4) Fail(TEXT("unchanged water coverage in isolated dig"));
            Send(S,LightBore,TEXT("Cut connected cove bank"),A::Cut,Bank,-In);
            break;
        case LightBore:
            Note(FString::Printf(TEXT("Cove surface cells before %d after %d"),Wet,S.Pools[0].Grid->surface));
            if(S.Pools[0].Grid->surface<=Wet+4) Fail(TEXT("larger connected water surface"));
            if(!DryTunnel(S,Player)) break;
            if(LightAt(S,Dry).torch) Fail(TEXT("dark torch channel before placing the underground torch"));
            Send(S,Save,TEXT("Mount underground torch"),A::Torch,Dry,FVector::ForwardVector);
            break;
        case Save:
            S.Lighting.Hour=17.75f;
            S.Lighting.Paused=true;
            Snapshot(S,Player,TEXT("saved"));
            Send(S,Saved,TEXT("Save dusk workshop"),A::Save,Terrace);
            break;
        case Saved:
            Stage=Views;
            break;
        case Loaded:
            Snapshot(S,Player,TEXT("loaded"));
            Begin(TEXT("Fly east until workshop evicted"),Terrace);
            Stage=Fly;
            break;
        case Fly:
            Player->SetActorLocation(FVector(2220+200*++Frame,-28800,8500));
            if(Frame>=100) { Stage=Away; Frame=0; }
            break;
        case Away:
            if(S.Tiles.Contains({0,-5}) || S.Tiles.Contains({-1,-6}) || S.Tiles.Contains({-1,-4}) ||
               S.Forest.Sites.Contains(Tree) ||
               !S.Lighting.Flames.IsEmpty() || S.Lighting.Field.live.count({0,-19}))
                Fail(TEXT("workshop, bridge, tree and torch unloaded"));
            Begin(TEXT("Return to workshop"),Terrace);
            SdfViews::Apply(PC,0);
            Stage=Returned;
            break;
        case Returned:
            Snapshot(S,Player,TEXT("returned"));
            Stage=Views;
            break;
        case Views:
        {
            static constexpr int Order[]={0,2,1,4,3};
            if(View>UE_ARRAY_COUNT(Order)) { Stage=Done; break; }
            const bool Underground=View==UE_ARRAY_COUNT(Order);
            const SdfViews::FView BoreView{TEXT("DryTunnel"),{-39.5,-215,42.1},{-35.65,-215,42.15}};
            const auto& Camera=Underground ? BoreView : SdfViews::Views[Order[View]];
            if(Frame==0)
            {
                Begin(Camera.Name,Camera.Eye);
                Player->SetActorLocation(Camera.Eye*100.-FVector(0,0,Player->BaseEyeHeight));
                PC->SetControlRotation((Camera.Target-Camera.Eye).Rotation());
                PC->FOV(72.f);
            }
            if(++Frame>=90)
            {
                FScreenshotRequest::RequestScreenshot(Dir/(FString(Camera.Name)+TEXT(".png")),false,false);
                ++View;
                Frame=0;
            }
            break;
        }
        case Done:
            if(!FFileHelper::SaveStringToFile(S.TraceRows,*(Dir/TEXT("edits.csv"))))
            {
                Fail(TEXT("writable edit report"));
                break;
            }
            if(!FFileHelper::SaveStringToFile(Log+TEXT("PASS\n"),*(Dir/TEXT("result.txt"))))
            {
                Fail(TEXT("writable result file"));
                break;
            }
            FPlatformMisc::RequestExit(false);
            break;
        }
    }
};

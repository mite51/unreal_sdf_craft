// The 96 m tool ray fits inside two rings. A third 64 m ring buys
// 1.42 s for promotion at maximum boost (45 m/s).
static bool InSimulationWindow(FIntPoint Key,FIntPoint Center)
{
    return FMath::Abs(Key.X-Center.X)<=3 && FMath::Abs(Key.Y-Center.Y)<=3;
}

void FStreamState::SchedulePhysics(FIntPoint Key,FChunkGroup& Group,FIntPoint Center)
{
    if(Group.Coarse)
    {
        Promotions.Remove(Key);
        Releases.Remove(Key);
        return;
    }
    if(!LocalPhysics() || InSimulationWindow(Key,Center))
    {
        Releases.Remove(Key);
        if(Group.Simulated) Promotions.Remove(Key);
        else Promotions.FindOrAdd(Key,FPlatformTime::Seconds());
        return;
    }
    // Include partially promoted tiles on a reversal and mixed groups after
    // a partial edit. Queues own keys only. Always use the current revision.
    if(Promotions.Remove(Key) || Group.Simulated) Releases.Add(Key);
    else for(auto* Mesh:Group.Mesh)
        if(Mesh && Mesh->Body) { Releases.Add(Key); break; }
}

bool FStreamState::PumpPhysics(FIntPoint Center)
{
    if(Promotions.IsEmpty() && Releases.IsEmpty()) return true;
    TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_Simulation);
    if(!Releases.IsEmpty() && !EditStart)
    {
        const FIntPoint Key=*Releases.CreateConstIterator();
        Releases.Remove(Key);
        if(auto* Group=Tiles.Find(Key))
        {
            for(auto* Mesh:Group->Mesh) if(Mesh) Mesh->ReleaseCollision();
            Group->Simulated=false;
            ++Released;
        }
    }
    // Start workers for one tile ahead of the one being installed. Never
    // wait for a worker on the game thread or install two rows in one frame.
    for(int Pass=0;Pass<2 && !Promotions.IsEmpty();++Pass)
    {
        FIntPoint Key=Promotions.CreateConstIterator().Key();
        for(const auto& Pair:Promotions)
            if((Pair.Key-Center).SizeSquared()<(Key-Center).SizeSquared()) Key=Pair.Key;
        auto& Group=Tiles.FindChecked(Key);
        if(Pass)
        {
            for(auto* Mesh:Group.Mesh) if(Mesh && !Mesh->Body && !Mesh->PendingCook)
                Mesh->PendingCook=USdfTileComponent::PrepareCook(Mesh->Data);
            break;
        }
        bool Complete=true;
        for(auto* Mesh:Group.Mesh) if(Mesh)
        {
            if(!Mesh->PromoteCollision()) Complete=false;
            if(Mesh->Failed) return false;
        }
        if(!Complete) break;
        Group.Simulated=true;
        ++Promoted;
        MaxPromotionMs=FMath::Max(MaxPromotionMs,(FPlatformTime::Seconds()-Promotions.FindChecked(Key))*1000.);
        Promotions.Remove(Key);
    }
    return true;
}

bool UTerrainStream::GroundReady(FVector Location) const
{
    if(!State || State->Failed) return false;
    // Check both sides of seams under the player capsule before landing.
    for(double X:{-65.,65.}) for(double Y:{-65.,65.})
    {
        const FIntPoint Key(FMath::FloorToInt((Location.X+X)/6400.),FMath::FloorToInt((Location.Y+Y)/6400.));
        const auto* Group=State->Tiles.Find(Key);
        if(!Group || !Group->Simulated) return false;
    }
    return true;
}

// Photo focus is the only long terrain query. Test retained local triangles
// on click beyond the Chaos window, respecting nearer world hits.
float FStreamState::FocusDistance(const FVector& Origin,const FVector& Direction,float MaxDistance) const
{
    if(!LocalPhysics()) return MaxDistance;
    for(const auto& Pair:Tiles)
    {
        if(Pair.Value.Simulated) continue;
        const FVector P=Origin-FVector(Pair.Key.X*6400.,Pair.Key.Y*6400.,0);
        if(FMath::Abs(P.X)>MaxDistance+6500. || FMath::Abs(P.Y)>MaxDistance+6500.) continue;
        for(const auto* Mesh:Pair.Value.Mesh) if(Mesh)
        {
            const auto& M=*Mesh->Data;
            const FVector Delta=Direction*MaxDistance;
            if(!FMath::LineBoxIntersection(M.Bounds,P,P+Delta,Delta)) continue;
            for(int I=0;I<M.Faces.Num();I+=3)
            {
                FVector Hit,Normal;
                if(FMath::SegmentTriangleIntersection(P,P+Delta,FVector(M.Points[M.Faces[I]]),
                    FVector(M.Points[M.Faces[I+1]]),FVector(M.Points[M.Faces[I+2]]),Hit,Normal))
                    MaxDistance=FMath::Min(MaxDistance,float((Hit-P).Size()));
            }
        }
    }
    return MaxDistance;
}

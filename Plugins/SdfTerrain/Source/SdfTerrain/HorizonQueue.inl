// Work stays queued until publication. A stale worker, a reversal or an
// interrupted refill cannot lose a tile. Ring order keeps nearby work first.
struct FHorizonQueue
{
    TSet<FIntPoint> Rings[SdfMaxGenerationRadius+1];
    FIntPoint Center{};
    int Radius=-1,Detail=-1,Count=0;

    static int Range(FIntPoint Delta) { return FMath::Max(FMath::Abs(Delta.X),FMath::Abs(Delta.Y)); }
    bool Distant(FIntPoint Key) const { return Range(Key-Center)>Detail; }

    void Add(FIntPoint Key)
    {
        const int Ring=Range(Key-Center);
        if(Ring>Radius) return;
        bool Present=false;
        Rings[Ring].Add(Key,&Present);
        if(!Present) ++Count;
    }

    bool Move(FIntPoint To,int View,int Inner)
    {
        if(Center==To && Radius==View && Detail==Inner) return false;
        const FIntPoint Old=Center;
        const bool Reset=Radius!=View || Detail!=Inner || Range(To-Old)>1;
        Center=To;
        Radius=View;
        Detail=Inner;
        TArray<FIntPoint> Remaining;
        for(auto& Ring:Rings)
        {
            if(!Reset) for(auto Key:Ring) Remaining.Add(Key);
            Ring.Reset();
        }
        Count=0;
        if(Reset)
        {
            for(int Y=-Radius;Y<=Radius;++Y) for(int X=-Radius;X<=Radius;++X)
                Add(Center+FIntPoint(X,Y));
        }
        else
        {
            for(auto Key:Remaining) Add(Key);
            for(int I=-Radius;I<=Radius;++I)
            {
                if(To.X!=Old.X) Add(To+FIntPoint(To.X>Old.X?Radius:-Radius,I));
                if(To.Y!=Old.Y) Add(To+FIntPoint(I,To.Y>Old.Y?Radius:-Radius));
            }
        }
        return true;
    }

    void Refresh(FIntPoint Key,const FChunkGroup& Group)
    {
        const int Ring=Range(Key-Center);
        if(Ring>Radius) return;
        // Two extra rings before downgrading prevent repeated swaps on turns.
        if(Group.Coarse ? Ring<=Detail : !Group.Pinned && Ring>Detail+2) Add(Key);
        else Count-=Rings[Ring].Remove(Key);
    }

    bool NearPending() const
    {
        for(int I=0;I<=FMath::Min(2,Radius);++I) if(!Rings[I].IsEmpty()) return true;
        return false;
    }
};

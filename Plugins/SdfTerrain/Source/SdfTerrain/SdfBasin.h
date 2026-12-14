#pragma once
#include "BasinGrid.h"
#include "SdfNative.h"
#include "SdfRenderData.h"
#include "SdfTileComponent.h"

// Coordinates here are Unreal centimetres. The top sampling plane is the
// waterline. Only intersecting chunk replacements invalidate a basin.
struct FSdfBasin
{
    static constexpr float Cell=20;
    FVector Origin;
    int Width,Height;
    bool Dirty=false;
    USdfTileComponent* Mesh=nullptr;
    TUniquePtr<BasinGrid> Grid;
    FSdfBasin(FVector Min,int W,int H):Origin(Min),Width(W),Height(H) {}

    static FSdfBasin ForPage(int Page)
    {
        return Page==0 ? FSdfBasin({-5500,-23400,4240},120,110)
                       : FSdfBasin({-1150,-33380,4825},60,100);
    }

    bool Intersects(FIntPoint Chunk) const
    {
        const int X=Chunk.X*1600,Y=Chunk.Y*1600;
        return X<Origin.X+Width*Cell && Y<Origin.Y+Height*Cell && X+1600>Origin.X && Y+1600>Origin.Y;
    }

    bool Submerged(FVector P) const
    {
        if(!Grid || P.Z>=Origin.Z) return false;
        P=(P-Origin)/Cell;
        return Grid->wet(FMath::FloorToInt(P.X),FMath::FloorToInt(P.Y),
            BasinGrid::Depth-1+FMath::RoundToInt(P.Z));
    }

    void Begin()
    {
        Dirty=false;
        Grid=MakeUnique<BasinGrid>(Width,Height);
    }

    void Add(const FSdfRenderData& Data,FVector Offset)
    {
        const FVector3f Base(Offset-Origin+FVector(0,0,(BasinGrid::Depth-.5f)*Cell));
        for(int I=0;I<Data.Faces.Num();I+=3)
        {
            float Q[3][3];
            for(int J=0;J<3;++J)
            {
                auto V=(Data.Points[Data.Faces[I+J]]+Base)/Cell;
                Q[J][0]=V.X; Q[J][1]=V.Y; Q[J][2]=V.Z;
            }
            Grid->triangle(Q[0],Q[1],Q[2]);
        }
    }

    void Finish(TArray<SdfVertex>& V,TArray<uint32>& Indices,uint8* Mask)
    {
        Grid->fill();
        for(int Y=0;Y<Height;Y++) for(int X=0;X<Width;X++)
        {
            if(!Grid->wet(X,Y)) continue;
            for(int J=-2;J<=2;++J) for(int I=-2;I<=2;++I)
            {
                if(X+I<0 || X+I>=Width || Y+J<0 || Y+J>=Height) continue;
                auto& W=Mask[X+I+128*(Y+J)];
                W=FMath::Max(W,uint8(255-30*(I*I+J*J)));
            }
        }
        auto Vertex=[&](FVector2f Q)
        {
            SdfVertex P{};
            P.Normal[1]=127;
            P.Layers[0]=80;
            P.Position[0]=(Q.X+.5f)*Cell*.01f;
            P.Position[2]=(Q.Y+.5f)*Cell*.01f;
            P.UV[0]=.5f+(P.Position[0]-Width*.1f)/19.f;
            P.UV[1]=.5f+(P.Position[2]-Height*.1f)/19.f;
            V.Add(P);
        };
        auto Fan=[&](uint32 First)
        {
            for(uint32 K=First+2;K<uint32(V.Num());K++)
                Indices.Append({First,K-1,K});
        };
        // March between sample centers. Merge full cells into strips and
        // interpolate the shoreline from actual terrain crossings.
        for(int Y=0;Y<Height-1;++Y) for(int X=0;X<Width-1;++X)
        {
            const bool Wet[]={Grid->wet(X,Y),Grid->wet(X+1,Y),Grid->wet(X+1,Y+1),Grid->wet(X,Y+1)};
            const int Count=Wet[0]+Wet[1]+Wet[2]+Wet[3];
            if(!Count) continue;
            const uint32 First=V.Num();
            if(Count==4)
            {
                const float Start=X;
                while(X+2<Width && Grid->wet(X+2,Y) && Grid->wet(X+2,Y+1)) ++X;
                Vertex({Start,float(Y)}); Vertex({float(X+1),float(Y)});
                Vertex({float(X+1),float(Y+1)}); Vertex({Start,float(Y+1)});
                Fan(First);
                continue;
            }
            const FVector2f Corners[]={{float(X),float(Y)},{float(X+1),float(Y)},
                {float(X+1),float(Y+1)},{float(X),float(Y+1)}};
            const int I=2*(X+Width*Y);
            const int Edge[]={I,I+3,I+2*Width,I+1};
            auto Crossing=[&](int K)
            {
                float T=Grid->rim[Edge[K]];
                if(K>=2) T=1-T;
                // Small overlap inside the bank hides numerical gaps.
                T=FMath::Clamp(T+(Wet[K]?.04f:-.04f),.001f,.999f);
                Vertex(FMath::Lerp(Corners[K],Corners[(K+1)%4],T));
            };
            if(Count==2 && Wet[0]==Wet[2])
            {
                // Keep opposite wet corners separate across a thin wall.
                for(int K=0;K<4;K++) if(Wet[K])
                {
                    Vertex(Corners[K]); Crossing(K); Crossing((K+3)%4);
                    Fan(V.Num()-3);
                }
                continue;
            }
            for(int K=0;K<4;K++)
            {
                if(Wet[K]) Vertex(Corners[K]);
                if(Wet[K]!=Wet[(K+1)%4]) Crossing(K);
            }
            Fan(First);
        }
    }
};

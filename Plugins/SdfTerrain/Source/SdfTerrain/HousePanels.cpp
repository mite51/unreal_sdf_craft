#include "Watermill.h"
#include "ProceduralMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

namespace
{
// Geometry lives in a 16 x 16 x 16 cell. X is along the facade, Y faces out.
const FColor Plaster(211,175,122),Oak(77,36,14),Honey(155,83,32),Iron(20,15,11);
struct FSurface
{
    TArray<FVector> Positions,Normals;
    TArray<int32> Triangles;
    TArray<FVector2D> UV;
    TArray<FColor> Colors;

    void Face(FVector A,FVector B,FVector C,FVector D,FVector Outside,FColor Color,bool Horizontal)
    {
        FVector N=FVector::CrossProduct(B-A,C-A).GetSafeNormal();
        if(N.IsNearlyZero()) return;
        const bool Reverse=FVector::DotProduct(N,Outside)<0;
        if(Reverse) N=-N;
        int Start=Positions.Num();
        for(FVector V:{A,B,C,D})
        {
            Positions.Add(V);
            Normals.Add(N);
            Colors.Add(Color);
            double U=(FMath::Abs(N.X)>.7 ? V.Y : V.X)/100.;
            double H=(FMath::Abs(N.Z)>.7 ? V.Y : V.Z)/100.;
            UV.Add(Horizontal ? FVector2D(H,U) : FVector2D(U,H));
        }
        auto Tri=[&](int P,int Q,int R){
            Triangles.Add(Start+P);
            Triangles.Add(Start+(Reverse ? Q : R));
            Triangles.Add(Start+(Reverse ? R : Q));
        };
        Tri(0,1,2);
        if(C!=D && A!=D) Tri(0,2,3);
    }
    void Commit(UProceduralMeshComponent* Mesh,int Slot)
    {
        if(!Positions.IsEmpty())
            Mesh->CreateMeshSection(Slot,Positions,Triangles,Normals,UV,Colors,TArray<FProcMeshTangent>(),true);
    }
};

struct FPanelBuilder
{
    FSurface Solid,Glass;
    void Add(const SdfBlock& B)
    {
        using P=MillPart;
        auto Point=[&](double X,double Y,double Z)
        {
            for(int I=0;I<B.Turn;++I) { double T=X; X=16-Y; Y=T; }
            return FVector(B.X*100.+6.25*X,B.Y*100.+6.25*Y,B.Z*100.+6.25*Z);
        };
        // Extrude a trapezoid, including triangular gable ends. Hard face
        // normals and UVs are independent of the adaptive terrain mesher.
        auto Prism=[&](FColor Tint,int X,int Y,int Z,int R,int T,int Left,int Right,int BottomRise=0)
        {
            const int First=Solid.Positions.Num();
            FVector A=Point(X,Y,Z),C=Point(R,Y,Z+BottomRise),D=Point(R,Y,Right),E=Point(X,Y,Left);
            FVector H=Point(X,T,Z)-A;
            bool Across=R-X>FMath::Max(Left,Right)-Z;
            auto Face=[&](FVector V,FVector W,FVector U,FVector Q,FVector Out)
            {
                if(V==W) return;
                if(W==U) U=Q;
                Solid.Face(V,W,U,Q,Out,Tint,Across);
            };
            Face(A,C,D,E,-H); Face(A+H,C+H,D+H,E+H,H);
            Face(A,C,C+H,A+H,-FVector::UpVector);
            Face(E,D,D+H,E+H,FVector::UpVector);
            Face(A,E,E+H,A+H,A-C); Face(C,D,D+H,C+H,C-A);
            if(B.Part==P::StairFlight && Tint==Oak)
            {
                // Use the same diagonal grain across notches and grid seams.
                const FVector Run=(Point(16,0,0)-Point(0,0,0))/100.;
                const FVector Along=(Run+FVector::UpVector).GetSafeNormal();
                const FVector AcrossBoard=(FVector::UpVector-Run).GetSafeNormal();
                const FVector Width=H.GetSafeNormal();
                for(int I=First;I<Solid.Positions.Num();++I)
                {
                    const FVector& P=Solid.Positions[I];
                    const bool Side=FMath::Abs(Solid.Normals[I].Dot(Width))>.9;
                    Solid.UV[I]=FVector2D(P.Dot(Side?AcrossBoard:Width),P.Dot(Along))/100.;
                }
            }
        };
        auto Box=[&](FColor Tint,int X,int Y,int Z,int R,int T,int Top)
        {
            Prism(Tint,X,Y,Z,R,T,Top,Top);
        };
        const FColor Stone(117,123,135),Light(167,164,151),Mortar(64,66,71);
        // Half-cell returns close the gap to the upper storey's inner walls.
        if(B.Detail&8) Box(Plaster,14,0,0,16,B.Part==P::Window?7:8,16);
        if(B.Detail&16) Box(Plaster,0,0,0,2,8,16);
        switch(B.Part)
        {
        case P::Deck:
            // Keep the walking surface continuous, including the thin slab
            // separating the gatehouse passage and its tower battlements.
            if(B.Detail==1) Box(Stone,0,0,14,16,16,16);
            else
            {
                Box(Oak,0,0,13,16,16,15);
                for(int I=0;I<4;++I)
                    Box(I%2 ? Honey : FColor(136,68,24),0,4*I,15,16,4*I+4,16);
            }
            break;
        case P::StairFlight:
            // Two notched boards support open treads. The underside follows
            // z=x-4. Its triangular return belongs to the cell underneath.
            if(B.Detail==1)
            {
                for(int Y:{1,13}) Prism(Oak,0,Y,12,4,Y+2,16,16,4);
                break;
            }
            for(int I=0;I<4;++I)
            {
                const int X=4*I;
                for(int Y:{1,13})
                    Prism(Oak,X,Y,FMath::Max(0,X-4),X+4,Y+2,X+3,X+3,I?4:0);
                Box(Honey,X,0,X+3,X+4,16,X+4);
            }
            break;
        case P::Rail:
            for(int X:{0,7,14}) Box(Oak,X,0,0,X+2,2,14);
            Box(Honey,0,0,14,16,3,16);
            break;
        case P::Partition:
            if(B.Detail==2)
            {
                for(int Y:{0,14})
                {
                    Box(Oak,0,Y,0,3,Y+2,14);
                    Box(Oak,13,Y,0,16,Y+2,14);
                    Box(Honey,0,Y,14,16,Y+2,16);
                }
                break;
            }
            Box(Plaster,0,14,B.Detail?2:0,16,16,16);
            if(B.Detail) Box(Oak,0,13,0,16,16,2);
            break;
        case P::Masonry: case P::Standard:
        {
            // Recessed mortar and staggered courses. Keep the banner relief
            // inside the front of its own block.
            const int Face=B.Part==P::Standard ? 14 : 16;
            const bool Trim=B.Part==P::Masonry && B.Detail==1;
            // Fill only the joints. A solid mortar core shared its two end
            // faces with the stone courses on exposed jambs and corners.
            for(int Z:{7,15}) Box(Mortar,0,1,Z,16,Face-1,Z+1);
            Box(Mortar,7,1,8,8,Face-1,15);
            for(int I=0;I<2;++I)
            {
                const int Tone=(B.X*7+B.Y*3+B.Z*5+I*11)&15;
                FColor Tint=Trim ? Light : FColor(105+Tone,111+Tone,123+Tone);
                int Z=8*I;
                if(I==0) Box(Tint,0,0,Z,16,Face,Z+7);
                else
                {
                    Box(Tint,0,0,Z,7,Face,Z+7);
                    Box(Trim ? Light : Stone,8,0,Z,16,Face,Z+7);
                }
            }
            if(B.Part==P::Standard)
            {
                const FColor Red(145,6,12),Gold(240,144,18);
                if(B.Detail==2)
                {
                    Box(Red,1,14,5,15,15,16);
                    Box(Red,3,14,2,13,15,5);
                    Box(Red,6,14,0,10,15,2);
                }
                else Box(Red,1,14,0,15,15,16);
                if(B.Detail==0) Box(Gold,0,15,14,16,16,16);
                if(B.Detail==1)
                {
                    Box(Gold,3,15,3,13,16,7);
                    for(int X:{3,7,11}) Box(Gold,X,15,7,X+2,16,12);
                }
            }
            break;
        }
        case P::ArrowLoop:
            for(int X:{0,10}) Box(Stone,X,0,0,X+6,16,16);
            for(int Z:{0,14}) Box(Light,6,0,Z,10,16,Z+2);
            break;
        case P::Arch:
            for(int I=0;I<4;++I)
                Box(I%2?Light:Stone,I*4,0,I*3,I*4+4,16,16);
            break;
        case P::Window:
        {
            // A window over a two-cell doorway straddles the grid seam.
            // Each half owns its plaster infill, jamb and half of the mullion.
            const bool Left=(B.Detail&3)==1,Right=(B.Detail&3)==2;
            const int Start=Left?8:0,End=Right?8:16;
            const int L=Right?0:Start+2,R=Left?16:End-2;
            if(Left) Box(Plaster,0,8,0,8,12,16);
            if(Right) Box(Plaster,8,8,0,16,12,16);
            if(!Right) Box(Oak,Start,7,0,L,13,16);
            if(!Left) Box(Oak,R,7,0,End,13,16);
            for(int Z:{0,14}) Box(Oak,L,7,Z,R,13,Z+2);
            Box(Honey,Start,13,0,End,15,1);
            const int Bar=Left?15:Right?0:7;
            Box(Oak,Bar,10,2,Bar+1,13,14);
            if(!Right) Box(Oak,L,10,7,Bar,13,8);
            if(!Left) Box(Oak,Bar+1,10,7,R,13,8);
            Glass.Face(Point(L,9,2),Point(R,9,2),Point(R,9,14),Point(L,9,14),
                       Point(0,1,0)-Point(0,0,0),FColor::White,false);
            break;
        }
        case P::Entry:
        {
            const bool Right=B.Detail&1,Upper=B.Detail&2;
            for(int X=0;X<16;X+=4)
                Box(X%8 ? Honey : FColor(139,69,24),X,8,0,X+4,11,16);
            const int Edge=Right?14:0;
            Box(Oak,Edge,11,0,Edge+2,13,16);
            Box(Oak,Right?0:2,11,Upper?14:0,Right?14:16,13,Upper?16:2);
            int X=Right ? 2 : 12;
            Box(Iron,X,11,Upper?0:14,X+2,14,Upper?3:16);
            break;
        }
        case P::Post:
            Box(Oak,8,8,0,16,16,16);
            Box(Plaster,0,8,0,8,12,16);
            Box(Plaster,8,0,0,12,8,16);
            if(B.Detail&4)
            {
                Box(Honey,0,12,12,8,14,16);
                Box(Honey,12,0,12,14,8,16);
            }
            break;
        case P::Gable:
        {
            const bool Left=B.Detail&1,Sloped=B.Detail&2;
            Prism(Plaster,0,8,0,16,12,Sloped && Left?0:16,Sloped && !Left?0:16);
            if(B.Detail&4)
            {
                int X=Left?14:0;
                Prism(Oak,X,12,0,X+2,13,Sloped && Left?14:16,Sloped && !Left?14:16);
            }
            break;
        }
        default:
            Box(Plaster,0,8,0,16,12,16);
            if(B.Part==P::Beam) Box(Honey,0,12,12,16,14,16);
            if(B.Detail&3)
            {
                int X=B.Detail&1?0:13;
                Box(Oak,X,12,0,X+3,13,B.Part==P::Beam?12:16);
            }
            break;
        }
    }
};
}

void FWatermill::PreviewPanel(const SdfBlock& Cell,TArray<FVector>& Lines)
{
    FPanelBuilder Builder;
    Builder.Add(Cell);
    // Each hard-edged face owns four consecutive vertices.
    const auto& Points=Builder.Solid.Positions;
    for(int I=0;I<Points.Num();I+=4)
        for(int Edge=0;Edge<4;++Edge)
        {
            Lines.Add(Points[I+Edge]);
            Lines.Add(Points[I+(Edge+1)%4]);
        }
}

void FWatermill::RefreshPanels(AActor* Root,const TArray<SdfBlock>& Plan)
{
    // Bound the collision cook even for dense, multi-storey buildings.
    TMap<FIntVector,TArray<SdfBlock>> Groups;
    for(const auto& B:Plan) if(B.Form==MillForm::Panel)
        Groups.FindOrAdd(FIntVector(B.X>>2,B.Y>>2,B.Z>>2)).Add(B);
    for(auto It=Panels.CreateIterator();It;++It)
        if(!Groups.Contains(It.Key()))
        {
            if(auto* Component=It.Value().Mesh.Get()) Component->DestroyComponent();
            It.RemoveCurrent();
        }
    for(auto& Pair:Groups)
    {
        auto& Chunk=Panels.FindOrAdd(Pair.Key);
        auto* Mesh=Chunk.Mesh.Get();
        if(Mesh && Chunk.Cells==Pair.Value) continue;
        if(!Mesh)
        {
            Mesh=NewObject<UProceduralMeshComponent>(Root);
            Root->AddInstanceComponent(Mesh);
            Mesh->SetCanEverAffectNavigation(false);
            Mesh->SetCollisionProfileName(TEXT("BlockAll"));
            Mesh->bUseComplexAsSimpleCollision=true;
            Mesh->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Terrain/M_HouseSolid.M_HouseSolid")));
            Mesh->SetMaterial(1,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Terrain/M_HouseGlass.M_HouseGlass")));
            Chunk.Mesh=Mesh;
        }
        Chunk.Cells=MoveTemp(Pair.Value);
        FPanelBuilder Builder;
        for(const auto& Cell:Chunk.Cells) Builder.Add(Cell);
        Mesh->ClearAllMeshSections();
        Builder.Solid.Commit(Mesh,0);
        Builder.Glass.Commit(Mesh,1);
        if(!Mesh->IsRegistered()) Mesh->RegisterComponent();
    }
}

bool FWatermill::TracePanel(FVector Eye,FVector Dir,double Reach,SdfPartHit& Hit) const
{
    FCollisionQueryParams Query;
    Query.bTraceComplex=true;
    bool Found=false;
    for(const auto& Pair:Panels)
    {
        auto* Mesh=Pair.Value.Mesh.Get();
        FHitResult Ray;
        if(!Mesh || !Mesh->LineTraceComponent(Ray,Eye,Eye+Dir*Reach,Query)) continue;
        const FVector P=Ray.ImpactPoint,N=Ray.ImpactNormal;
        const FVector Inner=(P-N*.5)/100.;
        int X=FMath::FloorToInt(Inner.X),Y=FMath::FloorToInt(Inner.Y),Z=FMath::FloorToInt(Inner.Z);
        int Index=Blocks.IndexOfByPredicate([&](const SdfBlock& B){
            return B.Form==MillForm::Panel && B.X==X && B.Y==Y && B.Z==Z;
        });
        if(Index==INDEX_NONE) continue;
        Reach=Ray.Distance;
        Found=true;
        Hit={{float(P.X/100),float(P.Y/100),float(P.Z/100)},
            {float(N.X),float(N.Y),float(N.Z)},Index,{X,Y,Z}};
    }
    return Found;
}

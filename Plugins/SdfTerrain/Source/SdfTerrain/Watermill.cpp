#include "Watermill.h"
#include "TerrainStream.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "Components/PointLightComponent.h"

namespace
{
constexpr const TCHAR* PartNames[]={
    TEXT("Wall"),TEXT("Window"),TEXT("Entry"),TEXT("LoftDoors"),TEXT("Post"),TEXT("Beam"),
    TEXT("Brace"),TEXT("Floor"),TEXT("Plinth"),TEXT("Corner"),TEXT("Steps"),TEXT("Gable"),
    TEXT("RoofSlope"),TEXT("Ridge"),TEXT("Dormer"),TEXT("Chimney"),TEXT("Lantern"),TEXT("Hoist"),
    TEXT("Wheel"),TEXT("AxleSupport"),TEXT("Bridge"),TEXT("Market"),TEXT("Pavers"),TEXT("Riverbank"),
    TEXT("Roof high"),TEXT("Roof base"),TEXT("Oak stairs"),TEXT("Partition"),
    TEXT("Guardrail"),TEXT("Masonry"),TEXT("Arrow slit"),TEXT("Banner"),TEXT("Gate arch"),TEXT("Castle"),TEXT("Deck")
};
static_assert(UE_ARRAY_COUNT(PartNames)==int(MillPart::Count));

void AddCastle(TArray<SdfBlock>& Plan)
{
    using P=MillPart;
    const FIntVector Base(-12,-365,57);
    Plan.Add({P::Citadel,Base.X,Base.Y,Base.Z,0,0,0,MillForm::House,1});
    auto Cell=[&](P Part,int X,int Y,int Z,int Turn=0,int Detail=0)
    {
        Plan.Add({Part,Base.X+X,Base.Y+Y,Base.Z+Z,Turn,0,0,MillForm::Panel,Detail});
    };
    // The keep and towers share a hollow rectangular plan. Leave courtyard
    // entrances open and alternate the merlons along each parapet.
    auto Tower=[&](int X,int Y,int Width,int Depth,int Height,bool Spire,bool Keep)
    {
        for(int I=0;I<Width;++I)
            for(int J=0;J<Depth;++J)
            {
                if(I && J && I<Width-1 && J<Depth-1) continue;
                const bool Front=J==Depth-1,Back=J==0;
                const int Turn=Front?0:Back?2:I==0?1:3;
                const int U=Front||Back ? I : J;
                const int Mid=(Front||Back ? Width : Depth)/2;
                for(int Z=0;Z<Height+int(!Spire);++Z)
                {
                    if(Z==Height && U%2) continue;
                    const bool Door=Keep ? Front && FMath::Abs(I-Mid)<=1 :
                        Spire ? Front && I==(X==0?3:1) :
                        !Front && !Back && (X==0?I==Width-1:I==0) && J==Mid;
                    if(Door && Z<(Keep?3:2)) continue;
                    const bool Gallery=(Z>=4 && Z<7) || Z>=8;
                    if(Keep && (I==0 || I==Width-1) && (J==4 || J==5) && Gallery && Z<11) continue;
                    if(Spire && Door && Gallery) continue;
                    if(!Keep && !Spire && Z>=6 && Z<8 &&
                       (Door || (Back && (I==2 || I==(X==0?3:1))))) continue;
                    P Kind=P::Masonry;
                    int Detail=Z==Height-1 || Z==0 ? 1 : 0;
                    if(Front && !Spire && (Keep ? FMath::Abs(I-Mid)==2 : I==Mid) && Z>=Height-5 && Z<=Height-3)
                    {
                        Kind=P::Standard;
                        Detail=Height-3-Z;
                    }
                    else if((Z==Height-2 || Z==2 || (Keep && Z==6)) &&
                            (Mid>2 ? (U==Mid || U==1 || U==2*Mid-1) : U==Mid))
                        Kind=P::ArrowLoop;
                    Cell(Kind,X+I,Y+J,Z,Turn,Detail);
                }
            }
    };
    for(int X:{0,14})
    {
        Tower(X,0,5,5,10,true,false);
        Tower(X,10,5,5,8,false,false);
        for(int Y=5;Y<10;++Y)
            for(int Z=0;Z<5;++Z)
                if(Z!=4 || Y%2==0) Cell(P::Masonry,X==0?1:17,Y,Z,X==0?1:3,Z==3);
    }
    Tower(5,1,9,7,12,false,true);
    for(int X=5;X<=13;++X)
        for(int Z=0;Z<=6;++Z)
        {
            if(Z==6 && X%2==0) continue;
            if(X>=8 && X<=10 && Z<4)
            {
                if(Z==3 && X!=9)
                    Plan.Add({P::Steps,Base.X+X,Base.Y+13,Base.Z+Z,X==8?3:1,0,0,MillForm::Unit,2});
                continue;
            }
            Cell(Z==2 && (X==6 || X==12)?P::ArrowLoop:P::Masonry,X,13,Z,0,Z==5 || Z==0);
        }

    // Heights below are walking surfaces, measured from the courtyard.
    auto Deck=[&](int X,int Y,int Height,bool Stone=false)
    {
        Cell(P::Deck,X,Y,Height-1,0,Stone);
    };
    auto Step=[&](int X,int Y,int Height,int Turn,int Index)
    {
        Cell(P::StairFlight,X,Y,Height+Index,Turn);
        if(Index>0) Cell(P::StairFlight,X,Y,Height+Index-1,Turn,1);
    };
    // Three stacked two-metre flights. Walk back along the gallery on
    // each floor to climb again. The same opening continues to the roof.
    for(int H:{4,8,12})
    {
        for(int X=6;X<=12;++X)
            for(int Y=2;Y<=6;++Y)
                if(Y>=4 || X<7 || X>10) Deck(X,Y,H,H==12);
        for(int I=0;I<4;++I)
        {
            for(int Y:{2,3}) Step(7+I,Y,H-4,0,I);
            Cell(P::Rail,7+I,4,H);
        }
    }
    // Gatehouse walk. The two short flights at its ends climb outward
    // onto the front tower roofs through gaps between the merlons.
    for(int X=5;X<=13;++X)
    {
        for(int Y:{11,12}) Deck(X,Y,6);
        if(X>=7 && X<=11) Cell(P::Rail,X,11,6);
    }
    for(bool East:{false,true})
    {
        auto Mirror=[&](int X){return East ? 18-X : X;};
        for(int X=1;X<=3;++X)
            for(int J=1;J<=3;++J)
            {
                for(int H:{4,8}) Deck(Mirror(X),J,H);
                Deck(Mirror(X),10+J,6);
                Deck(Mirror(X),10+J,8,true);
            }
        for(int X=2;X<=4;++X)
        {
            for(int Y=5;Y<=9;++Y) Deck(Mirror(X),Y,4);
            for(int Y:{5,6}) Deck(Mirror(X),Y,8);
            if(X>2) Cell(P::Rail,Mirror(X),6,8,2);
            if(X<4)
            {
                for(int I=0;I<2;++I) Step(Mirror(X),7+I,4,1,I);
                Deck(Mirror(X),9,6);
            }
        }
        for(int Y:{5,6}) Cell(P::Rail,Mirror(2),Y,8,East?1:3);
        for(int I=0;I<2;++I) Step(Mirror(6-I),11,6,East?0:2,I);
    }
}
}

TArray<SdfBlock> FWatermill::Create(AActor* Root)
{
    using P=MillPart;
    // Fill the enclosed rooms where procedural walls receive very little
    // indirect light. Keep the lights local and below the timber ceilings.
    auto Fill=[&](FVector At,float Radius)
    {
        auto* Light=NewObject<UPointLightComponent>(Root);
        Root->AddInstanceComponent(Light);
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetWorldLocation(At*100.);
        Light->SetAttenuationRadius(Radius);
        Light->SetLightColor(FLinearColor(1,.82f,.63f));
        Light->SetCastShadows(false);
        Light->bUseInverseSquaredFalloff=false;
        Light->LightFalloffExponent=2.f;
        Light->SetIntensity(1.65f);
        Light->RegisterComponent();
    };
    for(FVector At:{FVector(-9.6,-329,51.9),FVector(-6.6,-326.8,51.9),
                    FVector(-8,-329.8,54.7),FVector(-10,-326.4,54.7),FVector(-6.8,-326,54.7)})
        Fill(At,440);
    for(int H:{59,63,67}) Fill(FVector(-2.5,-360.5,H),530);
    for(double X:{-9.5,4.5})
    {
        for(int H:{59,63,66}) Fill(FVector(X,-362.5,H),280);
        Fill(FVector(X,-352.5,64),260);
        Fill(FVector(X,-352.5,59.5),360);
    }
    TArray<SdfBlock> Plan;
    for(P Part:{P::Plinth,P::Steps,P::Floor,P::RoofSlope,P::Chimney})
        Plan.Add(SdfBlock{Part,-8,-328,50,0,0,0,MillForm::House,Part==P::Floor?2:1});
    auto Cell=[&](P Part,int X,int Y,int Z,int Turn,int Detail=0)
    {
        Plan.Add(SdfBlock{Part,X-12,Y-332,Z+50,Turn,0,0,MillForm::Panel,Detail});
    };
    for(int Z=0;Z<6;++Z)
    {
        bool Beam=Z%3==2, Window=Z%3==1;
        for(int Side:{0,1})
        {
            int Y=Side?7:0,Turn=Side?0:2;
            Cell(P::Post,0,Y,Z,Side?1:2,Beam?4:0);
            Cell(P::Post,7,Y,Z,Side?0:3,Beam?4:0);
            for(int X=1;X<=6;++X)
            {
                bool Middle=X==3 || X==4;
                if(Side && Middle && Z<2) Cell(P::Entry,X,Y,Z,0,(X-3)+2*Z);
                else if(Window && (X==1 || X==6 || (Middle && Z==4)))
                    Cell(P::Window,X,Y,Z,Turn,Side && Middle ? X-2 : 0);
                else Cell(Beam?P::Beam:P::Wall,X,Y,Z,Turn,(X==2 || X==5)?((X==2)==bool(Side)?2:1):0);
            }
            for(int J=1;J<7;++J)
            {
                int U=Side?7-J:J;
                if(Window && U%2==1) Cell(P::Window,Side?7:0,J,Z,Side?3:1);
                else Cell(Beam?P::Beam:P::Wall,Side?7:0,J,Z,Side?3:1,U==2||U==4?1:0);
            }
        }
    }
    for(int Z=0;Z<4;++Z)
        for(int U=Z;U<8-Z;++U)
            for(int Side:{0,1})
                Cell(P::Gable,Side?U:7-U,Side?7:0,Z+6,Side?0:2,
                    (U<4?1:0)|(U==Z||U==7-Z?2:0)|(U==3||U==4?4:0));
    // Complete the three partition ends inside the exterior cells.
    for(auto& B:Plan)
    {
        if(B.Form!=MillForm::Panel || B.Z<53 || B.Z>=56) continue;
        if(B.Y==-329 && B.X==-12) B.Detail|=8;
        if(B.Y==-329 && B.X==-5) B.Detail|=16;
        if(B.Y==-325 && B.X==-9) B.Detail|=16;
    }
    for(int I=0;I<3;++I)
    {
        Cell(P::StairFlight,2+I,1,I,0);
        // Clip the diagonal stringers at each floor of the block grid.
        if(I>0) Cell(P::StairFlight,2+I,1,I-1,0,1);
        Cell(P::Rail,2+I,2,3,0);
    }
    Cell(P::Rail,1,1,3,1);
    for(int Z=3;Z<6;++Z)
    {
        for(int X=1;X<=6;++X)
            if(Z==5 || (X!=2 && X!=5))
                Cell(P::Partition,X,3,Z,0,Z==5?1:0);
        for(int Y=4;Y<=6;++Y) Cell(P::Partition,3,Y,Z,1,Z==5?1:0);
    }
    AddCastle(Plan);
    UE_LOG(LogTemp,Display,TEXT("House and castle: %d building records"),Plan.Num());
    return Plan;
}

void FWatermill::Inspect(SdfSession* Session,UTerrainStream& Stream)
{
    if (!Session || !Stream.ShowShapes || !ShapesDirty) return;
    using P=MillPart;
    static constexpr P Sections[]={P::Count,P::Plinth,P::Steps,P::Floor,P::Wall,P::Post,
        P::Beam,P::Window,P::Entry,P::RoofSlope,P::Chimney,P::Citadel,P::Count};
    const int Num=UE_ARRAY_COUNT(Sections);
    Section=(Section%Num+Num)%Num;
    Stream.ShapeSection=Section==0 ? TEXT("Whole building") :
        Section==Num-1 ? TEXT("Cell edits") : PartNames[int(Sections[Section])];
    Stream.SolidLines.Reset();
    Stream.CutLines.Reset();
    Stream.SolidCount=Stream.CutCount=0;
    const SdfBlock* Parts=nullptr;
    const int Count=GetBlocks(Session,&Parts);
    for (int I=0;I<Count;++I)
    {
        const auto& B=Parts[I];
        const bool Edit=B.Form==MillForm::Unit || B.Form==MillForm::Hole;
        if (Section && (Section==Num-1 ? !Edit : Edit || B.Part!=Sections[Section])) continue;
        for (int J=0;J<B.Count;++J)
        {
            SdfPartLine Lines[3*(2*128+2)]; // Two side profiles and their cross edges.
            bool Cut=false;
            const int Size=PrimitiveOutline(Session,B.First+J,Lines,UE_ARRAY_COUNT(Lines),&Cut);
            if (!Size) continue;
            if (Cut) ++Stream.CutCount; else ++Stream.SolidCount;
            auto& Out=Cut ? Stream.CutLines : Stream.SolidLines;
            for (int K=0;K<Size;++K)
            {
                const auto& L=Lines[K];
                Out.Add(FVector(L.A[0],L.A[1],L.A[2])*100.);
                Out.Add(FVector(L.B[0],L.B[1],L.B[2])*100.);
            }
        }
    }
    ShapesDirty=false;
}

void FWatermill::Select(int Delta)
{
    const int Count=int(MillPart::Count);
    do
    {
        Selected.Part=MillPart((int(Selected.Part)+Delta+Count)%Count);
        Selected.SelectForm();
    } while (Selected.Form!=MillForm::Unit && !Selected.IsPanelType());
    Selected.Detail=0;
    Lift=0;
}

void FWatermill::Aim(APlayerController* PC, SdfSession* Session, bool Building, FString& Hint, TArray<FVector>& Lines)
{
    Hint.Reset();
    Aimed.Reset();
    CanPlace=false;
    Lines.Reset();
    if (!Session) return;
    if (Blocks.IsEmpty())
    {
        const SdfBlock* Initial=nullptr;
        const int Count=GetBlocks(Session,&Initial);
        if (Count>0) Blocks.Append(Initial,Count);
    }
    FVector Eye;
    FRotator Look;
    PC->GetPlayerViewPoint(Eye,Look);
    const FVector Dir=Look.Vector();
    const float Origin[]={float(Eye.X/100),float(Eye.Y/100),float(Eye.Z/100)};
    const float Ray[]={float(Dir.X),float(Dir.Y),float(Dir.Z)};
    SdfPartHit Hit{};
    bool Surface=Trace(Session,Origin,Ray,&Hit);
    double Limit=Surface ? FVector::Dist(Eye,FVector(Hit.Point[0],Hit.Point[1],Hit.Point[2])*100.) : 9600.;
    if (TracePanel(Eye,Dir,Limit,Hit)) Surface=true;
    const FVector Point(Hit.Point[0],Hit.Point[1],Hit.Point[2]);
    if (Surface && Blocks.IsValidIndex(Hit.Index))
    {
        Aimed=Blocks[Hit.Index];
        if (Aimed->Form!=MillForm::Unit)
        {
            Aimed->X=Hit.Cell[0]; Aimed->Y=Hit.Cell[1]; Aimed->Z=Hit.Cell[2];
        }
    }
    auto CellOutline=[&](SdfBlock Cell)
    {
        Cell.Part=MillPart::Corner;
        Cell.Form=MillForm::Unit;
        SdfPartLine Edges[12];
        const int Count=Outline(&Cell,Edges,UE_ARRAY_COUNT(Edges));
        for(int I=0;I<Count;++I)
        {
            const auto& E=Edges[I];
            Lines.Add(FVector(E.A[0],E.A[1],E.A[2])*100.);
            Lines.Add(FVector(E.B[0],E.B[1],E.B[2])*100.);
        }
    };
    if (!Building)
    {
        if (Aimed)
        {
            CellOutline(*Aimed);
            Hint=FString::Printf(TEXT("%s   LMB mine cell   MMB pick"),PartNames[int(Aimed->Part)]);
        }
        return;
    }

    Target=Selected;
    Target.SelectForm();
    Target.First=Target.Count=0;
    if (Target.IsPanelType()) Target.Form=MillForm::Panel;
    // Ray-test saved openings, including ones made before a reload. Stop at
    // the first solid surface so a hole behind a wall can't steal placement.
    double Reach=Surface ? FVector::Dist(Eye,Point*100.)+1. : 9600.;
    for (const auto& B:Blocks)
    {
        if (B.Form!=MillForm::Hole && B.Form!=MillForm::Vacancy) continue;
        const FVector Min=FVector(B.X,B.Y,B.Z)*100.;
        const FBox Box(Min,Min+FVector(100.));
        FVector HitPoint,HitNormal;
        float HitTime=0;
        if (!FMath::LineExtentBoxIntersection(Box,Eye,Eye+Dir*Reach,FVector::ZeroVector,HitPoint,HitNormal,HitTime))
            continue;
        SdfBlock Candidate=Target;
        Candidate.X=B.X; Candidate.Y=B.Y; Candidate.Z=B.Z;
        if (B.Form==MillForm::Vacancy && Candidate.Part==B.Part) Candidate.Detail=B.Detail;
        auto Check=Candidate;
        if (!MillCanPlace(Blocks.GetData(),Blocks.Num(),Check)) continue;
        Reach=FVector::Dist(Eye,HitPoint);
        Target=Candidate;
        CanPlace=true;
    }
    if (!CanPlace && Surface)
    {
        const FVector N(Hit.Normal[0],Hit.Normal[1],Hit.Normal[2]);
        Target.X=Hit.Cell[0]; Target.Y=Hit.Cell[1]; Target.Z=Hit.Cell[2];
        const auto Abs=N.GetAbs();
        if (Abs.Z>=Abs.X && Abs.Z>=Abs.Y) Target.Z+=N.Z>=0 ? 1 : -1;
        else if (Abs.X>=Abs.Y) Target.X+=N.X>=0 ? 1 : -1;
        else Target.Y+=N.Y>=0 ? 1 : -1;
        CanPlace=true;
    }
    Target.Z+=Lift;
    CanPlace=CanPlace && Target.Z>=0 && Target.Z<=128 && MillCanPlace(Blocks.GetData(),Blocks.Num(),Target);
    if (CanPlace && Target.Form==MillForm::Panel) PreviewPanel(Target,Lines);
    else if (CanPlace && Target.Form==MillForm::Hole) CellOutline(Target);
    else if (CanPlace)
    {
        SdfPartLine Segments[1024];
        const int Count=Outline(&Target,Segments,UE_ARRAY_COUNT(Segments));
        for (int I=0; I<Count; ++I)
        {
            const auto& L=Segments[I];
            Lines.Add(FVector(L.A[0],L.A[1],L.A[2])*100.);
            Lines.Add(FVector(L.B[0],L.B[1],L.B[2])*100.);
        }
    }
    Hint=FString::Printf(TEXT("%s  %d°  %s   Wheel select   R turn   PgUp/Dn height"),
        PartNames[int(Selected.Part)],Selected.Turn*90,
        CanPlace ? *FString::Printf(TEXT("RMB place (%d,%d,%d)"),Target.X,Target.Y,Target.Z) : TEXT("Cell unavailable"));
}

bool FWatermill::Intercept(SdfCommand& Cmd, bool Building, FString& Status)
{
    using A=SdfAction;
    if (Cmd.Action==A::Mine && Aimed)
    {
        Cmd.Action=A::MinePart;
        Cmd.Block=*Aimed;
        Selected=*Aimed;
        Lift=0;
    }
    else if (Cmd.Action==A::Place && Building)
    {
        if (!CanPlace) { Status=TEXT("Aim at a free block anchor"); return false; }
        Cmd.Action=A::PlacePart;
        Cmd.Block=Target;
    }
    else if (Aimed && Aimed->Form==MillForm::Panel &&
        (Cmd.Action==A::Cut || Cmd.Action==A::Add || Cmd.Action==A::Paint || Cmd.Action==A::Place || Cmd.Action==A::Torch))
    {
        Status=TEXT("Use 1 to mine construction cells or 6 to build");
        return false;
    }
    else if (Cmd.Action==A::Mine && Building)
    {
        Status=TEXT("Use 1 to mine terrain");
        return false;
    }
    else if (Aimed && (Cmd.Action==A::Rotate || Cmd.Action==A::Tilt ||
             Cmd.Action==A::Raise || Cmd.Action==A::Lower || Cmd.Action==A::Grow || Cmd.Action==A::Shrink))
    {
        Status=TEXT("Pick the block with MMB, then rotate in Build mode");
        return false;
    }
    return true;
}

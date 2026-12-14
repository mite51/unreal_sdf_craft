#pragma once
#include "SdfNative.h"

// Source axes in metres, Y up. One pose per logical frame. Both backends
// hold edit poses until completion and drain streaming at each phase end.
namespace WorkshopRoute
{
enum Segment { Spawn, Grow, Seam, Mining, Crown, Wall, Sun, Flight, Away, Back, Count };
inline constexpr int Length[]={90,240,96,144,48,96,360,1200,180,360};
inline constexpr const char* Labels[]={"spawn","grow","seam","mining","tree","wall","sun","flight","away","back"};
struct Pose
{
    float X=22.2f,Y=57.4f,Z=-288, Tx=16,Ty=53.3f,Tz=-300,Hour=12;
    SdfCommand Command{};
};
inline Pose sample(int Part,int Index)
{
    Pose P;
    const float T=float(Index)/float(Length[Part]-1);
    auto Set=[&](SdfAction Action,float X,float Y,float Z,bool Horizontal=false)
    {
        auto& C=P.Command;
        C.Action=Action;
        C.Origin[0]=X; C.Origin[1]=Y; C.Origin[2]=Z;
        C.Direction[Horizontal?2:1]=-1;
    };
    using A=SdfAction;
    const int I=Index/12;
    switch(Part)
    {
    case Seam:
        P.X=5;P.Y=56;P.Z=-299;P.Tx=0;P.Ty=49;P.Tz=-306.5f;
        if(Index%12==0) Set(I%2?A::Undo:A::Cut,.05f,90,-306.5f);
        break;
    case Mining:
        P.X=4;P.Y=55;P.Z=-302;P.Tx=2.5f;P.Ty=48;P.Tz=-306.5f;
        if(Index%12==0) Set(I<6?A::Mine:A::Undo,2.5f,65,-306.5f);
        break;
    case Crown:
        P.X=45.5f;P.Y=64;P.Z=-310;P.Tx=45.5f;P.Ty=52;P.Tz=-313.5f;
        if(Index%12==0) Set(I%2?A::Undo:A::Mine,45.5f,85,-313.5f);
        break;
    case Wall:
        if(Index%12==0) Set(I%2?A::Undo:A::Cut,16,51.9f,-296,true);
        break;
    case Sun: P.Hour=12+6*(T<.5f?2*T:2-2*T); break;
    case Flight:
    {
        const float D=T<.5f?T*2:2-2*T;
        P.X-=108*D; P.Z+=23*D; P.Y+=15*D;
        P.Tx-=108*D; P.Tz+=23*D; P.Ty+=12*D;
        break;
    }
    case Away:
        P.X=384;P.Y=102;P.Z=-640;P.Tx=361;P.Ty=68;P.Tz=-690;
        break;
    }
    return P;
}
}

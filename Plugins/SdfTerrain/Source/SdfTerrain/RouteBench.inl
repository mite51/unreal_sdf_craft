#if !UE_BUILD_SHIPPING
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectArray.h"
#endif

struct FRouteBench
{
    int Part=0,Index=0,Cycle=0,Loops=2,Actions=0;
    bool Waiting=false,Finish=false;
    const bool LaunchOnly=FParse::Param(FCommandLine::Get(),TEXT("SdfLaunchOnly"));
    FRenderCommandFence LaunchFence;
    double PublishedMs=0, FenceMs=0;
    int PendingAtFence=0;
    const bool Audit=FParse::Param(FCommandLine::Get(),TEXT("SdfRouteAudit"));
    FString Plan=TEXT("step,cycle,phase,frame,action,x,y,z,hour\n");
#if !UE_BUILD_SHIPPING
    const bool SampleMemory=FParse::Param(FCommandLine::Get(),TEXT("SdfRouteMemory"));
    FString Memory=TEXT("cycle,step,phase,elapsed_ms,tiles,trees,working_mib,uobjects,last_gc_ms\n");
#endif
    void Tick(FStreamState& S,APlayerController* PC,bool Ready)
    {
        using namespace WorkshopRoute;
        if(Finish) return;
        if(LaunchOnly && Ready)
        {
            // As in the forest comparison, queue a swapchain fence on
            // the tick after publication. Never block or force a flush.
            if(!PublishedMs)
            {
                PublishedMs=(FPlatformTime::Seconds()-S.Start)*1000.;
                LaunchFence.BeginFence(FRenderCommandFence::ESyncDepth::Swapchain);
            }
            else if(!FenceMs && LaunchFence.IsFenceComplete())
            {
                FenceMs=(FPlatformTime::Seconds()-S.Start)*1000.;
                PendingAtFence=S.PendingPSOs();
            }
        }
        if(Waiting)
        {
            if(!Ready) return;
            if(Audit && (Part==Grow || sample(Part,Index-1).Command.Action!=SdfAction::Workshop))
            {
                // Untimed correctness pass only. Save after all workers drain.
                const FString File=S.Test/FString::Printf(TEXT("state%d.sdf"),Actions);
                SdfCommand Save{};
                Save.Action=SdfAction::Save;
                Save.File=*File;
                SdfResult Result{};
                if(!S.Native->Edit(S.Native->Session,&Save,&Result))
                {
                    FPlatformMisc::RequestExitWithStatus(false,1);
                    return;
                }
            }
            Waiting=false;
            if(Index==Length[Part])
            {
#if !UE_BUILD_SHIPPING
                if(SampleMemory)
                {
                    const double GC=GetLastGCTime();
                    Memory+=FString::Printf(TEXT("%d,%d,%s,%.2f,%d,%d,%llu,%d,%.2f\n"),
                        Cycle,S.Step,UTF8_TO_TCHAR(Labels[Part]),(FPlatformTime::Seconds()-S.Start)*1000.,
                        S.Tiles.Num(),S.Forest.Sites.Num(),uint64(FPlatformMemory::GetStats().UsedPhysical>>20),
                        GUObjectArray.GetObjectArrayNumMinusAvailable(),GC>0?(GC-S.Start)*1000.:-1.);
                }
#endif
                Index=0;
                if(LaunchOnly && !FenceMs) { Index=Length[Part]; Waiting=true; return; }
                if(++Part==Count || LaunchOnly)
                {
                    if(++Cycle==Loops || LaunchOnly)
                    {
                        --Cycle; --Part; Index=Length[Part]; Waiting=true;
                        if(!S.PendingPresentation.IsEmpty()) return;
                        Finish=true;
#if !UE_BUILD_SHIPPING
                        if(SampleMemory) FFileHelper::SaveStringToFile(Memory,*(S.Test/TEXT("memory.csv")));
#endif
                        if(LaunchOnly)
                            FFileHelper::SaveStringToFile(FString::Printf(
                                TEXT(R"({"firstReadyTickMs":%.3f,"fenceMs":%.3f,"pendingPublish":%d,"pendingFence":%d,"pendingEnd":%d})"),PublishedMs,FenceMs,S.PendingAtPublish,PendingAtFence,S.PendingPSOs()),*(S.Test/TEXT("launch.json")));
                        FFileHelper::SaveStringToFile(Plan,*(S.Test/TEXT("route.csv")));
                        FFileHelper::SaveStringToFile(S.PlayFrames,*(S.Test/TEXT("play.csv")));
                        FFileHelper::SaveStringToFile(S.Presented,*(S.Test/TEXT("presentation.csv")));
                        FFileHelper::SaveStringToFile(S.TraceRows,*(S.Test/TEXT("edits.csv")));
                        auto& Console=IConsoleManager::Get();
                        const auto Size=GEngine->GameViewport->Viewport->GetSizeXY();
                        FFileHelper::SaveStringToFile(FString::Printf(
                            TEXT(R"({"actions":%d,"trees":%d,"damaged":%d,"width":%d,"height":%d,"screen":%.1f,"vsync":%d,"hardware":%d,"lumen":%d,"aa":%d})"),
                            Actions,S.Forest.Sites.Num(),S.Forest.DamagedCount(),Size.X,Size.Y,
                            Console.FindConsoleVariable(TEXT("r.ScreenPercentage"))->GetFloat(),
                            Console.FindConsoleVariable(TEXT("r.VSync"))->GetInt(),int(SdfHardwareLumen()),int(S.Native->Lumen),
                            Console.FindConsoleVariable(TEXT("r.AntiAliasingMethod"))->GetInt()),*(S.Test/TEXT("settings.json")));
                        FScreenshotRequest::OnScreenshotRequestProcessed().AddLambda([]{FPlatformMisc::RequestExit(false);});
                        FScreenshotRequest::RequestScreenshot(S.Test/TEXT("Workshop.png"),false,false);
                        return;
                    }
                    Part=0;
                }
            }
        }
        const auto P=sample(Part,Index);
        S.Radius=Part==Spawn?0:1;
        S.Target=Part==Spawn?1:9;
        S.Lighting.Hour=P.Hour;
        PC->GetPawn()->SetActorLocation(FVector(P.X,P.Z,P.Y)*100.-FVector(0,0,PC->GetPawn()->BaseEyeHeight));
        PC->SetControlRotation(FVector(P.Tx-P.X,P.Tz-P.Z,P.Ty-P.Y).Rotation());
        ++S.Step;
        Plan+=FString::Printf(TEXT("%d,%d,%s,%d,%d,%.4f,%.4f,%.4f,%.4f\n"),S.Step,Cycle,
            UTF8_TO_TCHAR(Labels[Part]),Index,int(P.Command.Action),P.X,P.Y,P.Z,P.Hour);
        if(P.Command.Action!=SdfAction::Workshop)
        {
            S.Commands.Add(P.Command);
            ++Actions;
            Waiting=true;
        }
        if(++Index==Length[Part]) Waiting=true;
    }
};

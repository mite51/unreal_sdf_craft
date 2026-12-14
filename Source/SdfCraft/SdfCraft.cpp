#include "CoreMinimal.h"
#include "Application/SlateApplicationBase.h"
#include "Rendering/SlateRenderer.h"
#include "Fonts/FontCache.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Modules/ModuleManager.h"
#include "SdfTerrain.h"
#include "UnrealClient.h"
#include "TerrainStream.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

class FSdfCraftModule final : public FDefaultGameModuleImpl
{
    FString Output;
    int32 Device = INDEX_NONE;
    int32 Warmup = 120;
    double Previous = 0;
    double CrossingStart = 0;
    double CrossingMs = 0;
    bool Empty = false;
    TArray<double> Samples;
    TArray<double> StreamingFrames;
    int32 CrossingFrame = 0;
    double LastStream = 0;

    void EndFrame()
    {
        if (!GEngine || !GEngine->GameViewport || !GEngine->GameViewport->Viewport) return;
        UWorld* World = GEngine->GameViewport->GetWorld();
        if (!World || !World->HasBegunPlay()) return;
        auto* Stream = World->GetSubsystem<UTerrainStream>();
        if (!Empty)
        {
            if (!CrossingMs)
            {
                const double Stamp = FPlatformTime::Seconds();
                if (LastStream) StreamingFrames.Add((Stamp - LastStream)*1000.);
                LastStream = Stamp;
            }
            if (!Stream || !Stream->Ready()) return;
            if (!CrossingStart)
            {
                CrossingStart = FPlatformTime::Seconds();
                CrossingFrame = StreamingFrames.Num();
                World->GetFirstPlayerController()->SetControlRotation(FRotator(-13,-97,0));
                World->GetFirstPlayerController()->GetPawn()->SetActorLocation(FVector(800,-30600,7400));
                return;
            }
            if (Stream->Committed < 12) return;
            if (!CrossingMs) CrossingMs = (FPlatformTime::Seconds()-CrossingStart)*1000.;
        }
        if (Warmup == 120)
        {
            Device = SdfTerrain::FindCudaDevice();
            Samples.Reserve(600);
        }
        const double Now = FPlatformTime::Seconds();
        if (Warmup > 0) --Warmup;
        else Samples.Add((Now - Previous) * 1000.0);
        Previous = Now;
        if (Samples.Num() != 600) return;

        FCoreDelegates::OnEndFrame.RemoveAll(this);
        const FIntPoint Size = GEngine->GameViewport->Viewport->GetSizeXY();
        FString Json = FString::Printf(TEXT("{\"scene\":\"%s\",\"device_prepare_ms\":%.4f,\"tiles_submitted\":%d,\"first_submit_ms\":%.4f,\"max_submit_ms\":%.4f,\"crossing_ms\":%.4f,\"sharing_probe\":%d,\"cuda_device\":%d,\"width\":%d,\"height\":%d,\"warmup\":120,\"frame_ms\":["),
            Empty ? TEXT("Entry") : TEXT("Hillside"), SdfTerrain::PreparationMs(), Empty ? 0 : Stream->Committed,
            Empty ? 0. : Stream->FirstTileMs, Empty ? 0. : Stream->MaxSubmitMs, CrossingMs,
            Empty ? -1 : SdfTerrain::ProbeSharing(), Device, Size.X, Size.Y);
        for (int32 i = 0; i < Samples.Num(); ++i)
            Json += FString::Printf(TEXT("%s%.6f"), i ? TEXT(",") : TEXT(""), Samples[i]);
        Json += FString::Printf(TEXT("],\"crossing_frame\":%d,\"streaming_ms\":["), CrossingFrame);
        for (int32 i = 0; i < StreamingFrames.Num(); ++i)
            Json += FString::Printf(TEXT("%s%.6f"), i ? TEXT(",") : TEXT(""), StreamingFrames[i]);
        Json += TEXT("]}");
        FFileHelper::SaveStringToFile(Json, *(Output / TEXT("frames.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        if (!Empty) FFileHelper::SaveStringToFile(Stream->TileTrace, *(Output / TEXT("tiles.csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        FScreenshotRequest::OnScreenshotRequestProcessed().AddLambda([] { FPlatformMisc::RequestExit(false); });
        FScreenshotRequest::RequestScreenshot(Output / (Empty ? TEXT("Entry.png") : TEXT("Hillside.png")), false, false);
    }

    void FinishStartupFonts()
    {
        // Service any pending culture/font changes before the first expensive
        // scene render. A deferred Slate flush otherwise drains that frame.
        if (!FSlateApplicationBase::IsInitialized()) return;
        if (auto* Renderer=FSlateApplicationBase::Get().GetRenderer())
        {
            const double Start=FPlatformTime::Seconds();
            if (Renderer->GetFontCache()->ConditionalFlushCache())
                UE_LOG(LogTemp,Display,TEXT("Startup font flush %.3f ms"),(FPlatformTime::Seconds()-Start)*1000.);
        }
    }

public:
    virtual void StartupModule() override
    {
        if (!GIsEditor && FApp::IsGame() && !IsRunningCommandlet() &&
            !FParse::Param(FCommandLine::Get(),TEXT("SdfNoEarlyFonts")))
            FCoreDelegates::OnFEngineLoopInitComplete.AddRaw(this,&FSdfCraftModule::FinishStartupFonts);
        Empty = FParse::Param(FCommandLine::Get(), TEXT("SdfEmpty"));
        if (FParse::Value(FCommandLine::Get(), TEXT("SdfBench="), Output) && !Output.IsEmpty())
            FCoreDelegates::OnEndFrame.AddRaw(this, &FSdfCraftModule::EndFrame);
    }

    virtual void ShutdownModule() override
    {
        FCoreDelegates::OnFEngineLoopInitComplete.RemoveAll(this);
        FCoreDelegates::OnEndFrame.RemoveAll(this);
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FSdfCraftModule, SdfCraft, "SdfCraft");

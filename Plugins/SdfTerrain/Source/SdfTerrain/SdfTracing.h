#pragma once

#include "RenderUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"

// Each terrain proxy records its first submission to the ray tracing scene.
inline std::atomic<uint64> SdfSubmittedMeshes{0};
inline std::atomic<int32> SdfLiveTraceGeometry{0};
inline std::atomic<uint64> SdfEvictedMeshes{0}, SdfResumedMeshes{0}, SdfPendingBuilds{0};

inline bool SdfHardwareLumen()
{
#if RHI_RAYTRACING
    static const auto* Hardware=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.HardwareRayTracing"));
    return IsRayTracingEnabled(GMaxRHIShaderPlatform) && CanUseInlineRayTracing(GMaxRHIShaderPlatform)
        && Hardware && Hardware->GetInt()!=0
        && !FParse::Param(FCommandLine::Get(),TEXT("SdfRaster"))
        && !FParse::Param(FCommandLine::Get(),TEXT("SdfSoftware"));
#else
    return false;
#endif
}

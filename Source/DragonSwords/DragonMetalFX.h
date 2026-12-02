#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace FDragonMetalFX
{
    struct FScaleValidationResult
    {
        bool bValid = false;
        float ScaleX = 0.0f;
        float ScaleY = 0.0f;
        float MinScale = 0.0f;
        float AdjustedMaxScale = 0.0f;
        FString Reason;
    };

    void Initialize();
    void Shutdown();
    void ApplySettings(bool bEnableTemporal, bool bEnableFrameInterpolator);
    void RequestHistoryReset();

    bool IsTemporalSupported();
    bool IsTemporalEnabled();
    bool IsFrameInterpolatorSupported();
    bool IsFrameInterpolatorEnabled();

    FScaleValidationResult ValidateScalePair(
        uint32 InputWidth,
        uint32 InputHeight,
        uint32 OutputWidth,
        uint32 OutputHeight,
        float MinSupportedScale = 1.0f,
        float MaxSupportedScale = 3.0f);

    TSharedRef<FJsonObject> RunStressSelfTest(int32 Iterations = 24);
    TSharedRef<FJsonObject> RunHeavyLoadPacingSelfTest(int32 Frames = 24, double SimulatedGpuLoadMs = 12.5);
    TSharedRef<FJsonObject> RunRhiUiConsistencySelfTest(int32 Frames = 36);
    TSharedRef<FJsonObject> Diagnostics();
}

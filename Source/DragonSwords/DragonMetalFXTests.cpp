#if WITH_DEV_AUTOMATION_TESTS

#include "DragonMetalFX.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonMetalFXScaleValidationTest,
    "DragonSwords.MetalFX.ScaleAndTextureValidation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDragonMetalFXScaleValidationTest::RunTest(const FString&)
{
    // Valid gameplay resolution pairs (including exact Ch10 4K 75% crash-session config & 4:3 pillarbox)
    const auto Ch10CrashPair = FDragonMetalFX::ValidateScalePair(2880, 1620, 3840, 2160, 1.0f, 3.0f);
    TestTrue(TEXT("4K 75% (2880x1620 -> 3840x2160) is valid"), Ch10CrashPair.bValid);

    const auto Pillarbox4x3 = FDragonMetalFX::ValidateScalePair(2160, 1620, 2880, 2160, 1.0f, 3.0f);
    TestTrue(TEXT("4:3 pillarbox (2160x1620 -> 2880x2160) is valid"), Pillarbox4x3.bValid);

    const auto HalfRes4K = FDragonMetalFX::ValidateScalePair(1920, 1080, 3840, 2160, 1.0f, 3.0f);
    TestTrue(TEXT("4K 50% (1920x1080 -> 3840x2160) is valid"), HalfRes4K.bValid);

    const auto Native4K = FDragonMetalFX::ValidateScalePair(3840, 2160, 3840, 2160, 1.0f, 3.0f);
    TestTrue(TEXT("4K 100% (3840x2160 -> 3840x2160) is valid"), Native4K.bValid);

    const auto Max3x = FDragonMetalFX::ValidateScalePair(1280, 720, 3840, 2160, 1.0f, 3.0f);
    TestTrue(TEXT("Exact 3.0x upper bound (1280x720 -> 3840x2160) is valid"), Max3x.bValid);

    // Invalid / hazard scale pairs must be rejected prior to MetalFX descriptor/encode calls
    TestFalse(TEXT("Zero dimensions rejected"),
              FDragonMetalFX::ValidateScalePair(0, 0, 3840, 2160, 1.0f, 3.0f).bValid);
    TestFalse(TEXT("Below-32 dimensions rejected"),
              FDragonMetalFX::ValidateScalePair(16, 16, 64, 64, 1.0f, 3.0f).bValid);
    TestFalse(TEXT("Above-16384 dimensions rejected"),
              FDragonMetalFX::ValidateScalePair(16385, 2160, 16385, 2160, 1.0f, 3.0f).bValid);
    TestFalse(TEXT("Downscale (<1.0x) rejected"),
              FDragonMetalFX::ValidateScalePair(3840, 2160, 1920, 1080, 1.0f, 3.0f).bValid);
    TestFalse(TEXT("Over-max scale (6.0x > 3.0x) rejected"),
              FDragonMetalFX::ValidateScalePair(640, 360, 3840, 2160, 1.0f, 3.0f).bValid);
    TestFalse(TEXT("Anamorphic aspect mismatch (2.0x vs 1.0x) rejected"),
              FDragonMetalFX::ValidateScalePair(1920, 1080, 3840, 1080, 1.0f, 3.0f).bValid);

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonMetalFXLifecycleSettingsTest,
    "DragonSwords.MetalFX.LifecycleAndSettingsThreadSafety",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDragonMetalFXLifecycleSettingsTest::RunTest(const FString&)
{
    FDragonMetalFX::Initialize();
    const bool bOrigTemporal = FDragonMetalFX::IsTemporalEnabled();
    const bool bOrigFI = FDragonMetalFX::IsFrameInterpolatorEnabled();

    for (int32 Iter = 0; Iter < 16; ++Iter)
    {
        const bool bEnableTS = (Iter % 2) == 0;
        const bool bEnableFI = ((Iter / 2) % 2) == 0;
        FDragonMetalFX::ApplySettings(bEnableTS, bEnableFI);
        FDragonMetalFX::RequestHistoryReset();

        const TSharedRef<FJsonObject> Diag = FDragonMetalFX::Diagnostics();
        TestTrue(TEXT("Diagnostics has device field"), Diag->HasField(TEXT("device")));
#if PLATFORM_MAC
        TestEqual(TEXT("Crash-safe pure Metal GPU execution backend active"),
                  Diag->GetStringField(TEXT("execution_backend")), FString(TEXT("gpu")));
        TestEqual(TEXT("Pure Metal 3 Compute/Tile scaler class (_MFXTemporalScalingEffectBBR) configured"),
                  Diag->GetStringField(TEXT("temporal_scaler_class")), FString(TEXT("_MFXTemporalScalingEffectBBR")));
        TestFalse(TEXT("Active TemporalScaler never enables faulty ANE queue"),
                  Diag->GetBoolField(TEXT("temporal_scaler_use_ane")));
        TestFalse(TEXT("Active TemporalScaler never spawns async MetalFX GCD queue"),
                  Diag->GetBoolField(TEXT("temporal_scaler_has_async_queue")));
        TestTrue(TEXT("TemporalScaler synchronous initialization enforced"),
                 Diag->GetBoolField(TEXT("temporal_scaler_sync_init")));
        TestTrue(TEXT("Diagnostics exposes persistent_scaler_pool_size"),
                 Diag->HasField(TEXT("persistent_scaler_pool_size")));
        TestEqual(TEXT("Zero Temporal GPU errors"),
                  int64(Diag->GetNumberField(TEXT("temporal_gpu_errors"))), int64(0));
        TestEqual(TEXT("Zero FrameInterpolator GPU errors"),
                  int64(Diag->GetNumberField(TEXT("frame_interpolator_gpu_errors"))), int64(0));
        TestEqual(TEXT("Zero uncaught/caught ObjC exceptions"),
                  int64(Diag->GetNumberField(TEXT("objc_exceptions_caught"))), int64(0));
        TestTrue(TEXT("Diagnostics exposes 3-slot FIFO paired_enqueued counter"),
                 Diag->HasField(TEXT("frame_interpolator_paired_enqueued")));
        TestTrue(TEXT("Diagnostics exposes 3-slot FIFO paired_completed counter"),
                 Diag->HasField(TEXT("frame_interpolator_paired_completed")));
        TestTrue(TEXT("Diagnostics exposes 3-slot FIFO slots_in_flight counter"),
                 Diag->HasField(TEXT("frame_interpolator_slots_in_flight")));
#endif
    }

    FDragonMetalFX::ApplySettings(bOrigTemporal, bOrigFI);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonMetalFXConcurrentDrainStressTest,
    "DragonSwords.MetalFX.MultiResConcurrentDrainStress",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDragonMetalFXConcurrentDrainStressTest::RunTest(const FString&)
{
#if PLATFORM_MAC
    // Run two consecutive full stress rounds back-to-back to verify repeat-run MLIR/Mimalloc stability.
    TSharedPtr<FJsonObject> LastReport;
    for (int32 Round = 0; Round < 2; ++Round)
    {
        const TSharedRef<FJsonObject> Report = FDragonMetalFX::RunStressSelfTest(24);
        LastReport = Report;

        TestTrue(TEXT("Offscreen MetalFX stress self-test passed"), Report->GetBoolField(TEXT("passed")));
        TestEqual(TEXT("Pure Metal 3 Compute/Tile scaler class verified (_MFXTemporalScalingEffectBBR)"),
                  Report->GetStringField(TEXT("temporal_scaler_class")), FString(TEXT("_MFXTemporalScalingEffectBBR")));
        TestTrue(TEXT("HDR output pixel readback verified non-black and color-accurate"),
                 Report->GetBoolField(TEXT("verified_hdr_nonblack_output")));
        TestTrue(TEXT("requiresSynchronousInitialization=YES active during stress"),
                 Report->GetBoolField(TEXT("temporal_scaler_sync_init")));
        TestEqual(TEXT("Zero-delay Frame-0 hotpath passes succeeded cleanly"),
                  int64(Report->GetNumberField(TEXT("zero_delay_frame0_hotpath_passes"))), int64(4));
        TestTrue(TEXT("PersistentScalerPool retains all 8 specialized scalers across rounds"),
                 int64(Report->GetNumberField(TEXT("persistent_scaler_pool_size"))) >= int64(8));
        TestFalse(TEXT("Zero ANE backend usage across all resolution switches"), Report->GetBoolField(TEXT("observed_any_ane")));
        TestFalse(TEXT("Zero async MetalFX GCD queue usage across all resolution switches"), Report->GetBoolField(TEXT("observed_any_async_queue")));
        TestTrue(TEXT("Non-Private MTLStorageModeShared texture rejected by pre-encode guard"),
                 Report->GetBoolField(TEXT("rejected_shared_storage_texture")));

        const int64 EncTS = int64(Report->GetNumberField(TEXT("temporal_encoded")));
        const int64 CompTS = int64(Report->GetNumberField(TEXT("temporal_completed")));
        const int64 EncFI = int64(Report->GetNumberField(TEXT("frame_interpolator_encoded")));
        const int64 CompFI = int64(Report->GetNumberField(TEXT("frame_interpolator_completed")));
        const int64 Fallbacks = int64(Report->GetNumberField(TEXT("fallback_upscale_passes")));
        const int64 Retired = int64(Report->GetNumberField(TEXT("retired_objects")));
        const int64 Remaining = int64(Report->GetNumberField(TEXT("remaining_retirements_after_drain")));
        const int64 GpuErrs = int64(Report->GetNumberField(TEXT("gpu_errors")));
        const int64 CaughtEx = int64(Report->GetNumberField(TEXT("objc_exceptions_caught")));

        TestTrue(TEXT("Encoded TemporalScaler frames > 0"), EncTS > 0);
        TestEqual(TEXT("All encoded TemporalScaler frames completed cleanly"), CompTS, EncTS);
        TestEqual(TEXT("All encoded FrameInterpolator frames completed cleanly"), CompFI, EncFI);
        TestTrue(TEXT("Out-of-range scale routed cleanly to HDR fallback compute pass"), Fallbacks > 0);
        TestTrue(TEXT("Deferred retirement queue exercised across resolution switches"), Retired >= 4);
        TestEqual(TEXT("All retired GPU objects drained and released cleanly"), Remaining, int64(0));
        TestEqual(TEXT("Zero GPU command buffer errors"), GpuErrs, int64(0));
        TestEqual(TEXT("Zero Objective-C exceptions"), CaughtEx, int64(0));
    }

    if (LastReport.IsValid())
    {
        LastReport->SetNumberField(TEXT("consecutive_rounds_verified"), 2.0);
        FString JsonText;
        FJsonSerializer::Serialize(LastReport.ToSharedRef(), TJsonWriterFactory<>::Create(&JsonText));
        FFileHelper::SaveStringToFile(
            JsonText,
            *(FPaths::ProjectDir() / TEXT("work/fixes152/metalfx-stress-selftest.json")));
    }
#endif
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonMetalFXHeavyLoadPacingTest,
    "DragonSwords.MetalFX.HeavyLoadPairedPacingNoDrop",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDragonMetalFXHeavyLoadPacingTest::RunTest(const FString&)
{
#if PLATFORM_MAC
    const int32 TestFrames = 24;
    const TSharedRef<FJsonObject> Report = FDragonMetalFX::RunHeavyLoadPacingSelfTest(TestFrames, 12.5);

    TestTrue(TEXT("Heavy-GPU-load 3-slot FIFO paired pacing self-test passed"),
             Report->GetBoolField(TEXT("passed")));
    TestEqual(TEXT("All 24 paired frame items enqueued"),
              int64(Report->GetNumberField(TEXT("paired_enqueued"))), int64(TestFrames));
    TestEqual(TEXT("All 24 paired frame items completed 1:1"),
              int64(Report->GetNumberField(TEXT("paired_completed"))), int64(TestFrames));
    TestEqual(TEXT("All 24 interpolated drawables submitted & completed"),
              int64(Report->GetNumberField(TEXT("submitted_interpolated_drawables"))), int64(TestFrames));
    TestEqual(TEXT("All 24 real drawables completed (zero LatestPacedSerial cancellation!)"),
              int64(Report->GetNumberField(TEXT("completed_real_drawables"))), int64(TestFrames));
    TestEqual(TEXT("CAMetalLayer presented all 24 interpolated drawables"),
              int64(Report->GetNumberField(TEXT("presented_interpolated"))), int64(TestFrames));
    TestEqual(TEXT("CAMetalLayer presented all 24 real drawables (strict 1:1 ratio)"),
              int64(Report->GetNumberField(TEXT("presented_real"))), int64(TestFrames));
    TestEqual(TEXT("Zero dropped real frames under 12.5ms GPU load + 1-frame CPU pipeline lead"),
              int64(Report->GetNumberField(TEXT("dropped_real_frames"))), int64(0));
    TestEqual(TEXT("Strict alternating (Interp_k, Real_k) FIFO presentation order"),
              int64(Report->GetNumberField(TEXT("order_errors"))), int64(0));
    TestEqual(TEXT("Zero backpressure drops under 3-slot ring"),
              int64(Report->GetNumberField(TEXT("backpressure_drops"))), int64(0));
    TestEqual(TEXT("Zero leaked in-flight slots after mid-flight Epoch abort drain"),
              int64(Report->GetNumberField(TEXT("slots_in_flight_after_drain"))), int64(0));
    TestEqual(TEXT("Zero GPU errors"),
              int64(Report->GetNumberField(TEXT("gpu_errors"))), int64(0));

    FString JsonText;
    FJsonSerializer::Serialize(Report, TJsonWriterFactory<>::Create(&JsonText));
    FFileHelper::SaveStringToFile(
        JsonText,
        *(FPaths::ProjectDir() / TEXT("work/fixes152/metalfx-pacing-selftest.json")));
#endif
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonMetalFXRhiUiConsistencyTest,
    "DragonSwords.MetalFX.RhiOrderingAndUiConsistency",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDragonMetalFXRhiUiConsistencyTest::RunTest(const FString&)
{
#if PLATFORM_MAC
    const int32 TestFrames = 36;
    const TSharedRef<FJsonObject> Report = FDragonMetalFX::RunRhiUiConsistencySelfTest(TestFrames);

    TestTrue(TEXT("36-frame RHI + shared BackBuffer + UI consistency self-test passed"),
             Report->GetBoolField(TEXT("passed")));
    TestEqual(TEXT("Pure Metal 3 Compute/Tile scaler class verified (_MFXTemporalScalingEffectBBR)"),
              Report->GetStringField(TEXT("temporal_scaler_class")), FString(TEXT("_MFXTemporalScalingEffectBBR")));
    TestFalse(TEXT("TemporalScaler never enables ANE"), Report->GetBoolField(TEXT("temporal_scaler_use_ane")));
    TestFalse(TEXT("TemporalScaler never spawns async queue"), Report->GetBoolField(TEXT("temporal_scaler_has_async_queue")));
    TestTrue(TEXT("Evaluated >= 34 steady-state (Interpolated, Real) pairs"),
             int64(Report->GetNumberField(TEXT("evaluated_pairs"))) >= int64(34));
    TestEqual(TEXT("Zero interpolated frames missing UI across 34+ pairs"),
              int64(Report->GetNumberField(TEXT("missing_ui_interp_frames"))), int64(0));
    TestEqual(TEXT("Zero real frames missing UI across 34+ pairs"),
              int64(Report->GetNumberField(TEXT("missing_ui_real_frames"))), int64(0));
    TestTrue(TEXT("Static UI mean luminance diff between paired (Interpolated, Real) < 1.0 (8-bit)"),
             Report->GetNumberField(TEXT("max_static_ui_luma_diff_8bit")) < 1.0);
    TestTrue(TEXT("Semi-transparent UI mean luminance diff between paired (Interpolated, Real) < 1.5 (8-bit)"),
             Report->GetNumberField(TEXT("max_semitransparent_ui_luma_diff_8bit")) < 1.5);
    TestTrue(TEXT("3D scene optical-flow interpolation active (distinct from endpoint frames)"),
             Report->GetNumberField(TEXT("mean_3d_motion_diff_8bit")) > 1.0);
    TestEqual(TEXT("Zero NaN/Inf in BBR 0x10004 moving HDR emissive spell orb"),
              int64(Report->GetNumberField(TEXT("bbr_emissive_nan_inf_count"))), int64(0));
    TestEqual(TEXT("Zero negative dark halos around BBR 0x10004 HDR emissive spell orb"),
              int64(Report->GetNumberField(TEXT("bbr_emissive_negative_halo_count"))), int64(0));
    TestTrue(TEXT("BBR 0x10004 preserves HDR > 3.0 emissive spell peak"),
             Report->GetNumberField(TEXT("bbr_emissive_peak_hdr")) > 3.0);
    TestEqual(TEXT("Zero GPU command buffer errors"),
              int64(Report->GetNumberField(TEXT("gpu_errors"))), int64(0));

    const FString TagSuffix = Report->GetBoolField(TEXT("rhi_pipeline_exercised"))
        ? TEXT("work/fixes153/metalfx-rhi-ui-consistency-offscreen.json")
        : TEXT("work/fixes153/metalfx-rhi-ui-consistency-nullrhi.json");
    FString JsonText;
    FJsonSerializer::Serialize(Report, TJsonWriterFactory<>::Create(&JsonText));
    FFileHelper::SaveStringToFile(JsonText, *(FPaths::ProjectDir() / TagSuffix));
#endif
    return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS

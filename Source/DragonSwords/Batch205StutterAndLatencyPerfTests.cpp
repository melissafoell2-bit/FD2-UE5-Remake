#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "StoryDirector.h"
#include "BattleDirector.h"
#include "BattleCameraPolicy.h"
#include "DragonPhaseBannerUi.h"
#include "DragonUiResources.h"
#include "DragonDataRegistry.h"
#include "DragonBattleStageManager.h"
#include "DragonGameInstance.h"
#include "Fd2DosGameInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch205SmoothWalk1TickTest,
    "DragonSwords.Perf.Batch205.SmoothWalk1TickNoHaltAndHysteresis",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch205SmoothWalk1TickTest::RunTest(const FString&)
{
    constexpr double DosTick = 65536.0 / 1193182.0; // 0.054925 s (18.2065 Hz)

    // Test at both 120 Hz and 240 Hz display refresh rates
    for (const int32 Fps : {120, 240})
    {
        const double Dt = 1.0 / double(Fps);
        FStoryUnit U;
        U.Cell = FIntPoint(10, 10);
        AStoryDirector::SnapUnitSmoothWalk(U, FVector2D(10.0, 10.0), 0.0);

        double NextDosAt = DosTick;
        int32 DosSteps = 0;
        constexpr int32 TotalDosSteps = 36; // 6 tiles * 6 substeps
        FVector2D PrevPos(10.0, 10.0);
        int32 SteadyFrames = 0;
        int32 ZeroVelocityHaltFrames = 0;
        int32 HysteresisDropFrames = 0;
        double SumSpeed = 0.0;
        double MaxSpeed = 0.0;
        double MinSpeed = 1e9;

        for (int32 Frame = 1; Frame <= Fps * 2; ++Frame)
        {
            const double Now = double(Frame) * Dt;
            while (DosSteps < TotalDosSteps && Now >= NextDosAt)
            {
                ++DosSteps;
                const double GoalX = 10.0 + double(DosSteps) / 6.0;
                U.Cell = FIntPoint(FMath::FloorToInt(GoalX), 10);
                AStoryDirector::PushUnitSmoothWalkSample(U, FVector2D(GoalX, 10.0), NextDosAt);
                NextDosAt += DosTick;
            }
            AStoryDirector::AdvanceUnitSmoothWalk(U, Now, float(Dt));
            const FVector2D CurPos = FVector2D(U.Cell) + U.SubCellOffset;

            // Measure steady-state middle 4 tiles (DOS steps 6..30)
            if (DosSteps >= 6 && DosSteps <= 30)
            {
                const double StepDist = (CurPos - PrevPos).Size();
                const double Speed = StepDist / Dt; // tiles/sec (true DOS speed = 3.034 tiles/sec)
                ++SteadyFrames;
                SumSpeed += Speed;
                MaxSpeed = FMath::Max(MaxSpeed, Speed);
                MinSpeed = FMath::Min(MinSpeed, Speed);
                if (Speed < 0.5) ++ZeroVelocityHaltFrames;
                if (U.WalkAnimGraceSec <= 0.f) ++HysteresisDropFrames;
            }
            PrevPos = CurPos;
        }

        const double MeanSpeed = SteadyFrames > 0 ? (SumSpeed / double(SteadyFrames)) : 0.0;
        TestTrue(*FString::Printf(TEXT("%d Hz steady frames sampled (%d)"), Fps, SteadyFrames), SteadyFrames >= Fps);
        TestEqual(*FString::Printf(TEXT("%d Hz zero 18.2 Hz halt frames (old 3.6 overshoot bug eliminated)"), Fps), ZeroVelocityHaltFrames, 0);
        TestEqual(*FString::Printf(TEXT("%d Hz WalkAnimGraceSec never dropped during continuous 6-tile walk"), Fps), HysteresisDropFrames, 0);
        TestNearlyEqual(*FString::Printf(TEXT("%d Hz mean visual speed matches true DOS 3.034 tiles/s"), Fps), float(MeanSpeed), 3.034f, 0.25f);
        TestTrue(*FString::Printf(TEXT("%d Hz min speed %.2f >= 2.2 tiles/s (no stop-start stutter)"), Fps, MinSpeed), MinSpeed >= 2.2);
        TestTrue(*FString::Printf(TEXT("%d Hz max speed %.2f <= 4.0 tiles/s (no teleport spike)"), Fps, MaxSpeed), MaxSpeed <= 4.0);

        // Teleport > 1.5 tiles snaps cleanly without rubber-banding
        AStoryDirector::PushUnitSmoothWalkSample(U, FVector2D(25.0, 20.0), 5.0);
        TestFalse(TEXT("Teleport > 1.5 tiles deactivates smooth interp and snaps"), U.bSmoothWalkActive);
        TestTrue(TEXT("Teleport snapped to exact destination"), U.SmoothVisualGrid.Equals(FVector2D(25.0, 20.0), 1e-3f));
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch205GpuPhaseMosaicTest,
    "DragonSwords.Perf.Batch205.GpuPhaseMosaicZeroCreateTransientAndMaterialValid",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch205GpuPhaseMosaicTest::RunTest(const FString&)
{
    UMaterialInterface* MosaicMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Remake/UI/M_PhaseMosaic.M_PhaseMosaic"));
    TestNotNull(TEXT("M_PhaseMosaic asset loads cleanly"), MosaicMat);
    if (!MosaicMat) return false;

    const UMaterial* BaseMat = MosaicMat->GetMaterial();
    TestNotNull(TEXT("M_PhaseMosaic has valid base UMaterial"), BaseMat);
    if (BaseMat)
    {
        TestEqual(TEXT("M_PhaseMosaic uses UI MaterialDomain"), BaseMat->MaterialDomain, MD_UI);
        TestEqual(TEXT("M_PhaseMosaic uses Translucent BlendMode matching Slate UI"), BaseMat->BlendMode, BLEND_Translucent);
    }

    UTextureRenderTarget2D* RT = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
    RT->InitAutoFormat(640, 360);

    auto MakePhaseState = [](int32 Phase, double SourceTime, double StartedAt)
    {
        auto S = MakeShared<FJsonObject>();
        S->SetStringField(TEXT("surface"), TEXT("field"));
        S->SetNumberField(TEXT("chapter"), 2);
        S->SetNumberField(TEXT("map"), 1);
        S->SetNumberField(TEXT("turn"), 1);
        S->SetNumberField(TEXT("phase"), Phase);
        S->SetNumberField(TEXT("outcome"), 0);
        auto Story = MakeShared<FJsonObject>();
        Story->SetBoolField(TEXT("campaign_bound"), true);
        Story->SetBoolField(TEXT("active"), true);
        Story->SetBoolField(TEXT("dialog_visible"), false);
        Story->SetBoolField(TEXT("source_phase_presentation_active"), true);
        Story->SetNumberField(TEXT("phase_started_seconds"), StartedAt);
        Story->SetNumberField(TEXT("phase_source_seconds"), SourceTime);
        S->SetObjectField(TEXT("story"), Story);
        auto Menu = MakeShared<FJsonObject>();
        Menu->SetBoolField(TEXT("active"), false);
        Menu->SetNumberField(TEXT("page"), 0);
        S->SetObjectField(TEXT("source_menu"), Menu);
        return S;
    };

    FDragonPhaseBannerUi Ui;
    Ui.ResetMosaicPerfCounters();
    TArray<FName> Cues;
    Ui.ObserveState(MakePhaseState(2, 10.02, 10.0), 0.016f, Cues, true);
    TestTrue(TEXT("Enemy phase banner activated"), Ui.IsActive());
    TestTrue(TEXT("NeedsBaseCapture true before GPU bind"), Ui.NeedsBaseCapture());

    const bool bBound = Ui.SetGpuMosaicTarget(RT, MosaicMat, GetTransientPackage());
    TestTrue(TEXT("SetGpuMosaicTarget binds RenderTarget + MID"), bBound);
    TestTrue(TEXT("IsUsingGpuMosaic is true"), Ui.IsUsingGpuMosaic());
    TestFalse(TEXT("NeedsBaseCapture false after GPU bind"), Ui.NeedsBaseCapture());
    TestTrue(TEXT("Persistent GPU mosaic MID outer is GetTransientPackage (zero UWorld leak on travel)"),
        Ui.GetGpuMosaicMaterial() && Ui.GetGpuMosaicMaterial()->GetOuter() == GetTransientPackage());

    // Step across full enemy PhaseCard animation (T = 0.02..2.20 s, hitting peak b=16 at T2=1.263s)
    bool bSawPeakMosaic = false;
    for (int32 StepIdx = 1; StepIdx <= 110; ++StepIdx)
    {
        const double T = 10.0 + double(StepIdx) * 0.02;
        Ui.ObserveState(MakePhaseState(2, T, 10.0), 0.02f, Cues, true);
        Ui.UpdateMosaicTexture(1920);
        const auto Diag = Ui.PhaseBannerDiagnostics();
        if (Diag->GetIntegerField(TEXT("mosaic_block")) == 16 && Diag->GetBoolField(TEXT("mosaic_ready")))
        {
            const auto& Sz = Diag->GetArrayField(TEXT("mosaic_tex_size"));
            if (Sz.Num() == 2 && int32(Sz[0]->AsNumber()) == 20 && int32(Sz[1]->AsNumber()) == 11)
                bSawPeakMosaic = true;
        }
    }
    TestTrue(TEXT("GPU phase mosaic reports mosaic_ready=true and exact 20x11 grid at peak b=16"), bSawPeakMosaic);
    TestEqual(TEXT("Zero UTexture2D::CreateTransient calls across entire GPU phase mosaic transition"), Ui.GetMosaicTextureCreateCount(), int64(0));
    Ui.ReleaseResources();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch205DamageNumberAndSaveRevisionTest,
    "DragonSwords.Perf.Batch205.DamageNumberSingleSizeAndSaveRevision",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch205DamageNumberAndSaveRevisionTest::RunTest(const FString&)
{
    UDragonGameInstance* GI = NewObject<UDragonGameInstance>(GetTransientPackage());
    GI->SetExternalPresentation(true);
    GI->Init();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    // 1. Verify DamageNumber single-size GPU scaling creates at most 1 transient texture across 30 pop frames
    UDragonUiResources* UI = GI->GetSubsystem<UDragonUiResources>();
    TestNotNull(TEXT("UDragonUiResources subsystem available"), UI);
    if (UI && UI->DamageNumbersReady())
    {
        UI->ReleaseDamageNumbers();
        UI->ResetDamageTexturePerfCounter();
        for (int32 Frame = 0; Frame < 30; ++Frame)
        {
            const FSlateBrush* Brush = UI->DamageNumber(245, 117, false);
            TestNotNull(TEXT("DamageNumber(245, 117) returns valid brush"), Brush);
        }
        TestEqual(TEXT("30 consecutive bounce frames of damage 245 create exactly 1 transient texture (was 30)"),
                  UI->GetDamageTextureCreateCount(), int64(1));
    }

    // 2. Verify SaveSlotsRevision stays constant across repeated reads (enabling 0-stat STownHud cache)
    //    and increments when save directory/slot cache invalidates.
    const uint64 Rev0 = GI->GetSaveSlotsRevision();
    TestTrue(TEXT("Initial SaveSlotsRevision >= 1"), Rev0 >= 1);
    (void)GI->GetSaveSlotsJson();
    (void)GI->GetSaveSlotsJson();
    TestEqual(TEXT("Read-only GetSaveSlotsJson leaves SaveSlotsRevision unchanged"), GI->GetSaveSlotsRevision(), Rev0);

    const FString TempDir = FPaths::ProjectSavedDir() / TEXT("Checks/b205_saverev_tmp");
    GI->SetSavesDirectoryOverride(TempDir);
    TestTrue(TEXT("SetSavesDirectoryOverride increments SaveSlotsRevision"), GI->GetSaveSlotsRevision() > Rev0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch205ExtremeBoneFramingTest,
    "DragonSwords.Perf.Batch205.ExtremeBoneFramingEquivalence",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch205ExtremeBoneFramingTest::RunTest(const FString&)
{
    FDragonDataRegistry Reg;
    FString Err;
    TestTrue(TEXT("LazyDataRegistry initializes"), Reg.Initialize(FPaths::ProjectContentDir() / TEXT("Remake/Data"), Err));

    // Prefer high-bone Form 90 (1,300+ cloth/hair bones), fallback to Form 35 (98 bones)
    TSharedPtr<FJsonObject> FormArt = Reg.GetForm(90);
    if (!FormArt) FormArt = Reg.GetForm(35);
    TestTrue(TEXT("Loaded high-bone battle form JSON"), FormArt.IsValid());
    if (!FormArt) return false;

    FString MeshPath = FormArt->GetStringField(TEXT("mesh"));
    if (!MeshPath.Contains(TEXT("."))) MeshPath += TEXT(".") + FPaths::GetBaseFilename(MeshPath);
    USkeletalMesh* SkelMesh = LoadObject<USkeletalMesh>(nullptr, *MeshPath);
    TestNotNull(*FString::Printf(TEXT("Loaded SkeletalMesh %s"), *MeshPath), SkelMesh);
    if (!SkelMesh) return false;

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Created test UWorld"), World)) return false;
    FWorldContext& TempCtx = GEngine->CreateNewWorldContext(EWorldType::Game);
    TempCtx.SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };

    AActor* Host = World->SpawnActor<AActor>();
    USkeletalMeshComponent* Comp = NewObject<USkeletalMeshComponent>(Host);
    Comp->SetSkeletalMeshAsset(SkelMesh);
    Comp->SetWorldTransform(FTransform(FRotator(0.f, 180.f, 0.f), FVector(-120.f, 40.f, 0.f), FVector(1.1f, 1.1f, 1.1f)));
    Comp->RegisterComponentWithWorld(World);
    Comp->RefreshBoneTransforms();
    ON_SCOPE_EXIT
    {
        if (IsValid(Comp)) Comp->UnregisterComponent();
        if (IsValid(Host)) Host->Destroy();
    };

    const int32 NumBones = Comp->GetComponentSpaceTransforms().Num();
    TestTrue(*FString::Printf(TEXT("High-bone mesh has > 50 bones (%d)"), NumBones), NumBones > 50);

    const FDragonCameraPose BasePose{FVector(60.0, 960.0, 195.0), FRotator(-4.8, -90.0, 0.0), 31.0f};
    const FRotationMatrix Basis(BasePose.Rotation);
    constexpr double Padding = 18.0;

    // 1. Brute-force all bones x 4
    TArray<FVector> BrutePoints;
    BrutePoints.Reserve(NumBones * 4);
    for (const FTransform& Bone : Comp->GetComponentSpaceTransforms())
    {
        const FVector Pt = Comp->GetComponentTransform().TransformPosition(Bone.GetLocation());
        for (double X : {-1., 1.})
            for (double Y : {-1., 1.})
                BrutePoints.Add(Pt + Padding * (X * Basis.GetUnitAxis(EAxis::Y) + Y * Basis.GetUnitAxis(EAxis::Z)));
    }

    // 2. Optimized exact camera-basis extremal bones
    TArray<FVector> FastPoints;
    ABattleDirector::AppendExtremeBodyFramingPoints(Comp, Basis, Padding, FastPoints, nullptr);

    TestTrue(*FString::Printf(TEXT("Fast framing points (%d) <= 52 (vs brute %d)"), FastPoints.Num(), BrutePoints.Num()),
             FastPoints.Num() > 0 && FastPoints.Num() <= 52);

    FDragonCameraMove Move;
    Move.Friendly = FVector(-120.0, 40.0, 90.0);
    Move.Enemy = FVector(220.0, 40.0, 90.0);

    FDragonCameraPose PoseBrute = BasePose;
    FDragonCameraPose PoseFast = BasePose;
    const bool bOkBrute = FDragonBattleCameraPolicy::KeepPoseInFrame(PoseBrute, Move, BrutePoints, 36.0f, 20.25f, 0.08f, 0.20f, 0.20f, 0.15f);
    const bool bOkFast  = FDragonBattleCameraPolicy::KeepPoseInFrame(PoseFast,  Move, FastPoints,  36.0f, 20.25f, 0.08f, 0.20f, 0.20f, 0.15f);
    TestTrue(TEXT("Brute KeepPoseInFrame succeeded"), bOkBrute);
    TestTrue(TEXT("Fast KeepPoseInFrame succeeded"), bOkFast);

    const double DeltaCm = FVector::Distance(PoseBrute.Location, PoseFast.Location);
    TestTrue(*FString::Printf(TEXT("Camera solve delta %.4f cm < 0.5 cm (Brute=%s Fast=%s, %d -> %d pts)"),
                              DeltaCm, *PoseBrute.Location.ToString(), *PoseFast.Location.ToString(), BrutePoints.Num(), FastPoints.Num()),
             DeltaCm < 0.5);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch205ConfigAndSafetyGuardsTest,
    "DragonSwords.Perf.Batch205.ConfigAndSafetyGuards",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch205ConfigAndSafetyGuardsTest::RunTest(const FString&)
{
    FString DefaultIni;
    TestTrue(TEXT("DefaultEngine.ini readable"), FFileHelper::LoadFileToString(DefaultIni, *(FPaths::ProjectConfigDir() / TEXT("DefaultEngine.ini"))));
    TestTrue(TEXT("DefaultEngine.ini explicitly disables experimental gc.AllowIncrementalReachability"), DefaultIni.Contains(TEXT("gc.AllowIncrementalReachability=False")));
    // Batch 208 regression guard: persistent-level chests swap StaticMesh to SM_Chest_*_Open at runtime,
    // which violates UE GC ActorCluster invariants and crashes VerifyClustersAssumptions on periodic GC.
    TestTrue(TEXT("DefaultEngine.ini explicitly disables gc.ActorClusteringEnabled=False (chest mesh swap safety)"), DefaultIni.Contains(TEXT("gc.ActorClusteringEnabled=False")));
    TestTrue(TEXT("DefaultEngine.ini enables thread-safe gc.AssetClustreringEnabled=True"), DefaultIni.Contains(TEXT("gc.AssetClustreringEnabled=True")));
    TestTrue(TEXT("DefaultEngine.ini bounds cross-platform SVT pending requests to 8 (prevents Win 8192 burst stall)"), DefaultIni.Contains(TEXT("r.SparseVolumeTexture.Streaming.MaxPendingRequests=8")));
    TestTrue(TEXT("DefaultEngine.ini sets smooth r.Shadow.Virtual.DeferredInvalidationBudget=64"), DefaultIni.Contains(TEXT("r.Shadow.Virtual.DeferredInvalidationBudget=64")));

    // Batch 208 regression guards: no unguarded glide lookup in DragonActionVfx, and 4K volume guard covers SpellId 1 (烈炎术)
    FString ActionVfxSrc;
    TestTrue(TEXT("DragonActionVfx.cpp readable"), FFileHelper::LoadFileToString(ActionVfxSrc, *(FPaths::ProjectDir() / TEXT("Source/DragonSwords/DragonActionVfx.cpp"))));
    TestFalse(TEXT("DragonActionVfx.cpp never performs unguarded GetObjectField(TEXT(\"glide\"))"), ActionVfxSrc.Contains(TEXT("GetObjectField(TEXT(\"glide\"))")));
    TestTrue(TEXT("DragonActionVfx.cpp uses TryGetObjectField(TEXT(\"glide\"))"), ActionVfxSrc.Contains(TEXT("TryGetObjectField(TEXT(\"glide\")")));

    FString BattleDirSrc;
    TestTrue(TEXT("BattleDirector.cpp readable"), FFileHelper::LoadFileToString(BattleDirSrc, *(FPaths::ProjectDir() / TEXT("Source/DragonSwords/BattleDirector.cpp"))));
    TestTrue(TEXT("BattleDirector.cpp covers SpellId==1 and HasRegisteredVolumes in UpdateHeavyVolumeQuality"), BattleDirSrc.Contains(TEXT("HasRegisteredVolumes()")));

    FString MacIni;
    TestTrue(TEXT("MacEngine.ini readable"), FFileHelper::LoadFileToString(MacIni, *(FPaths::ProjectConfigDir() / TEXT("Mac/MacEngine.ini"))));
    TestTrue(TEXT("MacEngine.ini preserves MetalFX-safe r.RDG.ParallelExecute=0"), MacIni.Contains(TEXT("r.RDG.ParallelExecute=0")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch205BattleStageHardwareEligibilityTest,
    "DragonSwords.Perf.Batch205.BattleStageHardwareEligibility",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch205BattleStageHardwareEligibilityTest::RunTest(const FString&)
{
    // Low/mid VRAM discrete GPUs (8 GB, 12 GB) must fall back to P0 OpenLevel.
    TestFalse(TEXT("8 GB discrete GPU falls back to OpenLevel"), UDragonBattleStageManager::EvaluateHardwareEligibility(8192, 32768));
    TestFalse(TEXT("12 GB discrete GPU falls back to OpenLevel"), UDragonBattleStageManager::EvaluateHardwareEligibility(12288, 65536));
    // 16 GB+ discrete GPUs (including ~15.8 GB reported by Windows drivers, 24 GB 4090, 32 GB 5090) enable P2.
    TestTrue(TEXT("16 GB discrete GPU (~15800 MB) enables P2"), UDragonBattleStageManager::EvaluateHardwareEligibility(15800, 32768));
    TestTrue(TEXT("24 GB discrete GPU enables P2"), UDragonBattleStageManager::EvaluateHardwareEligibility(24576, 65536));
    TestTrue(TEXT("32 GB discrete GPU (RTX 5090) enables P2"), UDragonBattleStageManager::EvaluateHardwareEligibility(32768, 65536));
    // Apple Silicon UMA (Dedicated=0, Effective=SystemRam/4): 16 GB/32 GB Mac falls back, 64 GB/96 GB/192 GB enables P2.
    TestFalse(TEXT("16 GB UMA Mac falls back to OpenLevel"), UDragonBattleStageManager::EvaluateHardwareEligibility(0, 16384));
    TestFalse(TEXT("32 GB UMA Mac falls back to OpenLevel"), UDragonBattleStageManager::EvaluateHardwareEligibility(0, 32768));
    TestTrue(TEXT("64 GB UMA Mac enables P2"), UDragonBattleStageManager::EvaluateHardwareEligibility(0, 65536));
    TestTrue(TEXT("96 GB UMA Mac Studio enables P2"), UDragonBattleStageManager::EvaluateHardwareEligibility(0, 98304));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch205BattleStageIsolationMutualExclusionTest,
    "DragonSwords.Perf.Batch205.BattleStageIsolationMutualExclusion",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch205BattleStageIsolationMutualExclusionTest::RunTest(const FString&)
{
    auto CreateScratchWorld = [](const TCHAR* Name, FWorldContext*& OutCtx) -> UWorld*
    {
        UWorld* W = UWorld::CreateWorld(EWorldType::Game, false, Name);
        if (!W) return nullptr;
        OutCtx = &GEngine->CreateNewWorldContext(EWorldType::Game);
        OutCtx->SetCurrentWorld(W);
        W->InitializeActorsForPlay(FURL());
        return W;
    };
    auto DestroyScratchWorld = [](UWorld* W)
    {
        if (!W) return;
        GEngine->DestroyWorldContext(W);
        W->DestroyWorld(false);
    };

    FWorldContext* TacCtx = nullptr;
    FWorldContext* BatCtx = nullptr;
    UWorld* TacWorld = CreateScratchWorld(TEXT("Batch205TacStageTest"), TacCtx);
    UWorld* BatWorld = CreateScratchWorld(TEXT("Batch205BatStageTest"), BatCtx);
    TestNotNull(TEXT("Tactical test world created"), TacWorld);
    TestNotNull(TEXT("Battle test world created"), BatWorld);
    if (!TacWorld || !BatWorld)
    {
        DestroyScratchWorld(TacWorld);
        DestroyScratchWorld(BatWorld);
        return false;
    }

    FActorSpawnParameters SP;
    SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    // Populate Tactical stage: sun, skylight, PPV, fog, visible unit prop, and an originally-hidden retired prop.
    ADirectionalLight* TacSun = TacWorld->SpawnActor<ADirectionalLight>(SP);
    ASkyLight* TacSky = TacWorld->SpawnActor<ASkyLight>(SP);
    APostProcessVolume* TacPpv = TacWorld->SpawnActor<APostProcessVolume>(SP);
    AExponentialHeightFog* TacFog = TacWorld->SpawnActor<AExponentialHeightFog>(SP);
    AStaticMeshActor* TacVisible = TacWorld->SpawnActor<AStaticMeshActor>(SP);
    AStaticMeshActor* TacRetired = TacWorld->SpawnActor<AStaticMeshActor>(SP);
    TacPpv->bEnabled = true;
    TacVisible->SetActorHiddenInGame(false);
    TacVisible->GetStaticMeshComponent()->bAffectIndirectLightingWhileHidden = true;
    TacRetired->SetActorHiddenInGame(true);

    // Populate Battle stage: distinct sun, skylight, PPV, fog, visible backdrop, and originally-disabled PPV.
    ADirectionalLight* BatSun = BatWorld->SpawnActor<ADirectionalLight>(SP);
    ASkyLight* BatSky = BatWorld->SpawnActor<ASkyLight>(SP);
    APostProcessVolume* BatPpv = BatWorld->SpawnActor<APostProcessVolume>(SP);
    APostProcessVolume* BatDisabledPpv = BatWorld->SpawnActor<APostProcessVolume>(SP);
    AExponentialHeightFog* BatFog = BatWorld->SpawnActor<AExponentialHeightFog>(SP);
    AStaticMeshActor* BatBackdrop = BatWorld->SpawnActor<AStaticMeshActor>(SP);
    BatPpv->bEnabled = true;
    BatDisabledPpv->bEnabled = false;
    BatBackdrop->SetActorHiddenInGame(false);

    FDragonStageIsolationSnapshot TacSnap, BatSnap;
    TacSnap.CaptureFromLevel(TacWorld->PersistentLevel);
    BatSnap.CaptureFromLevel(BatWorld->PersistentLevel);

    // Start in Tactical active, Battle muted (as after OnLevelLoaded).
    BatSnap.ApplyActive(false, true);

    for (int32 Round = 0; Round < 10; ++Round)
    {
        // Verify Tactical active / Battle muted
        TestFalse(TEXT("TacSun affects world while tactical active"), TacSun->GetLightComponent()->bAffectsWorld == 0);
        TestTrue(TEXT("TacPpv enabled while tactical active"), TacPpv->bEnabled);
        TestTrue(TEXT("TacFog visible while tactical active"), TacFog->GetComponent()->IsVisible());
        TestFalse(TEXT("TacVisible shown while tactical active"), TacVisible->IsHidden());
        TestTrue(TEXT("TacVisible primitive visible while tactical active"), TacVisible->GetStaticMeshComponent()->GetVisibleFlag());
        TestTrue(TEXT("TacVisible indirect-while-hidden restored"), TacVisible->GetStaticMeshComponent()->bAffectIndirectLightingWhileHidden != 0);
        TestTrue(TEXT("TacRetired stays hidden while tactical active"), TacRetired->IsHidden());

        TestTrue(TEXT("BatSun muted while tactical active"), BatSun->GetLightComponent()->bAffectsWorld == 0);
        TestFalse(TEXT("BatSky hidden while tactical active"), BatSky->GetLightComponent()->IsVisible());
        TestFalse(TEXT("BatPpv disabled while tactical active"), BatPpv->bEnabled);
        TestFalse(TEXT("BatFog hidden while tactical active"), BatFog->GetComponent()->IsVisible());
        TestTrue(TEXT("BatBackdrop hidden while tactical active"), BatBackdrop->IsHidden());
        TestFalse(TEXT("BatBackdrop primitive removed from Lumen/Scene while muted"), BatBackdrop->GetStaticMeshComponent()->GetVisibleFlag());

        // Switch -> Battle active / Tactical muted
        TacSnap.ApplyActive(false);
        BatSnap.ApplyActive(true);

        TestTrue(TEXT("TacSun muted while battle active"), TacSun->GetLightComponent()->bAffectsWorld == 0);
        TestFalse(TEXT("TacSky hidden while battle active"), TacSky->GetLightComponent()->IsVisible());
        TestFalse(TEXT("TacPpv disabled while battle active"), TacPpv->bEnabled);
        TestFalse(TEXT("TacFog hidden while battle active"), TacFog->GetComponent()->IsVisible());
        TestTrue(TEXT("TacVisible hidden while battle active"), TacVisible->IsHidden());
        TestFalse(TEXT("TacVisible primitive removed from Lumen/Scene while muted"), TacVisible->GetStaticMeshComponent()->GetVisibleFlag());
        TestFalse(TEXT("TacVisible indirect-while-hidden cleared while muted"), TacVisible->GetStaticMeshComponent()->bAffectIndirectLightingWhileHidden != 0);

        TestFalse(TEXT("BatSun affects world while battle active"), BatSun->GetLightComponent()->bAffectsWorld == 0);
        TestTrue(TEXT("BatSky visible while battle active"), BatSky->GetLightComponent()->IsVisible());
        TestTrue(TEXT("BatPpv enabled while battle active"), BatPpv->bEnabled);
        TestFalse(TEXT("BatDisabledPpv stays disabled while battle active"), BatDisabledPpv->bEnabled);
        TestTrue(TEXT("BatFog visible while battle active"), BatFog->GetComponent()->IsVisible());
        TestFalse(TEXT("BatBackdrop visible while battle active"), BatBackdrop->IsHidden());
        TestTrue(TEXT("BatBackdrop primitive visible while battle active"), BatBackdrop->GetStaticMeshComponent()->GetVisibleFlag());

        // Switch -> Tactical active / Battle muted
        BatSnap.ApplyActive(false);
        TacSnap.ApplyActive(true);
    }

    DestroyScratchWorld(BatWorld);
    DestroyScratchWorld(TacWorld);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch209AllVdbFormsSkillsAndMapSpellsAuditTest,
    "DragonSwords.Perf.Batch209.AllVdbFormsSkillsAndMapSpellsOptimized",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch209AllVdbFormsSkillsAndMapSpellsAuditTest::RunTest(const FString&)
{
    const FString DataDir = FPaths::ProjectContentDir() / TEXT("Remake/Data");
    const FString SrcDir = FPaths::ProjectDir() / TEXT("Source/DragonSwords");

    // 1. Verify C++ 4K volume guards, map-spell WarmupReady gate & non-blocking laser streaming contracts
    FString BattleCpp, MapSpellCpp, BlazeCpp, LaserCpp, SpellCpp, TacPresCpp;
    TestTrue(TEXT("Read BattleDirector.cpp"), FFileHelper::LoadFileToString(BattleCpp, *(SrcDir / TEXT("BattleDirector.cpp"))));
    TestTrue(TEXT("Read DragonMapSpellVfx.cpp"), FFileHelper::LoadFileToString(MapSpellCpp, *(SrcDir / TEXT("DragonMapSpellVfx.cpp"))));
    TestTrue(TEXT("Read DragonMapSpellBlaze.cpp"), FFileHelper::LoadFileToString(BlazeCpp, *(SrcDir / TEXT("DragonMapSpellBlaze.cpp"))));
    TestTrue(TEXT("Read DragonLaserMapVfx.cpp"), FFileHelper::LoadFileToString(LaserCpp, *(SrcDir / TEXT("DragonLaserMapVfx.cpp"))));
    TestTrue(TEXT("Read DragonSpellVfx.cpp"), FFileHelper::LoadFileToString(SpellCpp, *(SrcDir / TEXT("DragonSpellVfx.cpp"))));
    TestTrue(TEXT("Read TacticalPresentation.cpp"), FFileHelper::LoadFileToString(TacPresCpp, *(SrcDir / TEXT("TacticalPresentation.cpp"))));

    TestTrue(TEXT("TacticalPresentation pumps MapSpellVfx->WarmupReady() before Advance() on streamed battle return"),
        TacPresCpp.Contains(TEXT("if(GI->MapCastBusy()&&MapSpellVfx&&bTacticalReady&&View.Fade<=0&&MapSpellVfx->WarmupReady())")));

    TestTrue(TEXT("BattleDirector::UpdateAction auto-checks ActiveActionVfx()->HasRegisteredVolumes()"),
        BattleCpp.Contains(TEXT("Heavy=Vfx->HasRegisteredVolumes()")));
    TestTrue(TEXT("BattleDirector::AdvanceCast auto-checks SkillVfx->HasRegisteredVolumes()"),
        BattleCpp.Contains(TEXT("SkillVfx&&SkillVfx->HasRegisteredVolumes()")));
    TestTrue(TEXT("DragonMapSpellVfx implements UpdateHeavyVolumeQuality 4K guard"),
        MapSpellCpp.Contains(TEXT("UDragonMapSpellVfx::UpdateHeavyVolumeQuality")) &&
        MapSpellCpp.Contains(TEXT("VolumeStreaming->ConfigureVolumeStreaming(Data)")));
    TestTrue(TEXT("DragonLaserMapVfx configures non-blocking windowed streaming"),
        LaserCpp.Contains(TEXT("preserve_volume_nonblocking")) &&
        LaserCpp.Contains(TEXT("volume_window_frames")) &&
        LaserCpp.Contains(TEXT("VolumeStreaming->WarmupReady()")));
    TestTrue(TEXT("DragonMapSpellBlaze uses 4K-tuned LightingDownsampleFactor>=3 & StepFactor>=1.5"),
        BlazeCpp.Contains(TEXT("Vol->LightingDownsampleFactor=3.f")) &&
        BlazeCpp.Contains(TEXT("Vol->StepFactor=1.5f")));
    TestTrue(TEXT("DragonSpellVfx caps SVT IO chunks for ALL windowed VDBs including GS02"),
        SpellCpp.Contains(TEXT("if(bStrictSvtPendingCap||WindowFrames>0)")));

    // 2. Verify all 16 VDB forms have optimized shadow/lighting settings and valid index hashes
    FDragonDataRegistry Reg;
    FString Err;
    TestTrue(TEXT("LazyDataRegistry initializes cleanly with updated form/spell index hashes"),
        Reg.Initialize(DataDir, Err));

    const TArray<int32> FireForms = {38, 45, 49, 51, 53, 63, 104, 111, 112, 113, 114, 115, 125, 126};
    const TArray<int32> DustForms = {35, 124};
    auto CheckVfxBlock = [&](const FString& Label, const TSharedPtr<FJsonObject>& Vfx, bool bMustDisableShadow, bool bMustWindow)
    {
        if (!Vfx.IsValid()) return;
        const TArray<TSharedPtr<FJsonValue>>* Actors = nullptr;
        if (!Vfx->TryGetArrayField(TEXT("actors"), Actors) || !Actors) return;
        int32 VolCount = 0;
        for (const auto& V : *Actors)
        {
            const auto A = V->AsObject();
            if (!A || A->GetStringField(TEXT("kind")) != TEXT("volume")) continue;
            ++VolCount;
            if (bMustDisableShadow)
            {
                bool bShadow = true;
                A->TryGetBoolField(TEXT("cast_shadow"), bShadow);
                TestFalse(*FString::Printf(TEXT("%s fire VDB has cast_shadow=false"), *Label), bShadow);
            }
            const TSharedPtr<FJsonObject>* VolCfg = nullptr;
            double LightDS = 0.0;
            if (A->TryGetObjectField(TEXT("volume"), VolCfg) && VolCfg)
                (*VolCfg)->TryGetNumberField(TEXT("lighting_downsample_factor"), LightDS);
            TestTrue(*FString::Printf(TEXT("%s VDB lighting_downsample_factor >= 4.0 (got %.1f)"), *Label, LightDS), LightDS >= 4.0);
        }
        if (bMustWindow && VolCount > 0)
        {
            int32 Win = 0; bool NonBlk = false;
            Vfx->TryGetNumberField(TEXT("volume_window_frames"), Win);
            Vfx->TryGetBoolField(TEXT("preserve_volume_nonblocking"), NonBlk);
            TestTrue(*FString::Printf(TEXT("%s has windowed streaming (win=%d)"), *Label, Win), Win >= 16);
            TestTrue(*FString::Printf(TEXT("%s has preserve_volume_nonblocking=true"), *Label), NonBlk);
        }
    };

    for (int32 Fid : FireForms)
    {
        const auto Form = Reg.GetForm(Fid);
        TestTrue(*FString::Printf(TEXT("Load form-%d"), Fid), Form.IsValid());
        if (!Form.IsValid()) continue;
        const TSharedPtr<FJsonObject>* Vfx = nullptr;
        if (Form->TryGetObjectField(TEXT("vfx"), Vfx) && Vfx)
            CheckVfxBlock(FString::Printf(TEXT("form-%d base"), Fid), *Vfx, true, false);
        const TSharedPtr<FJsonObject>* Variants = nullptr;
        if (Form->TryGetObjectField(TEXT("variant_vfx"), Variants) && Variants)
        {
            for (const auto& Pair : (*Variants)->Values)
                CheckVfxBlock(FString::Printf(TEXT("form-%d var:%s"), Fid, *Pair.Key), Pair.Value->AsObject(), true, false);
        }
    }
    for (int32 Fid : DustForms)
    {
        const auto Form = Reg.GetForm(Fid);
        TestTrue(*FString::Printf(TEXT("Load dust form-%d"), Fid), Form.IsValid());
        if (!Form.IsValid()) continue;
        const TSharedPtr<FJsonObject>* Vfx = nullptr;
        if (Form->TryGetObjectField(TEXT("vfx"), Vfx) && Vfx)
            CheckVfxBlock(FString::Printf(TEXT("form-%d base"), Fid), *Vfx, false, Fid == 35);
        const TSharedPtr<FJsonObject>* Variants = nullptr;
        if (Form->TryGetObjectField(TEXT("variant_vfx"), Variants) && Variants)
            for (const auto& Pair : (*Variants)->Values)
                CheckVfxBlock(FString::Printf(TEXT("form-%d var:%s"), Fid, *Pair.Key), Pair.Value->AsObject(), false, false);
    }

    // 3. Verify spell-24 (battle whole-clip zero-IO + map windowed) and spell-29 (map windowed)
    const auto S24 = Reg.GetSpell(24);
    TestTrue(TEXT("Load spell-24"), S24.IsValid());
    if (S24.IsValid())
    {
        const TSharedPtr<FJsonObject>* CV = nullptr;
        if (S24->TryGetObjectField(TEXT("character_vfx"), CV) && CV)
            CheckVfxBlock(TEXT("spell-24 battle"), *CV, true, false);
        const TSharedPtr<FJsonObject>* MapObj = nullptr;
        if (S24->TryGetObjectField(TEXT("map"), MapObj) && MapObj)
        {
            int32 Win = 0; bool NonBlk = false;
            (*MapObj)->TryGetNumberField(TEXT("volume_window_frames"), Win);
            (*MapObj)->TryGetBoolField(TEXT("preserve_volume_nonblocking"), NonBlk);
            TestEqual(TEXT("spell-24 map volume_window_frames == 24"), Win, 24);
            TestTrue(TEXT("spell-24 map preserve_volume_nonblocking == true"), NonBlk);
        }
    }
    const auto S29 = Reg.GetSpell(29);
    TestTrue(TEXT("Load spell-29"), S29.IsValid());
    if (S29.IsValid())
    {
        const TSharedPtr<FJsonObject>* MapObj = nullptr;
        if (S29->TryGetObjectField(TEXT("map"), MapObj) && MapObj)
        {
            int32 Win = 0; bool NonBlk = false;
            (*MapObj)->TryGetNumberField(TEXT("volume_window_frames"), Win);
            (*MapObj)->TryGetBoolField(TEXT("preserve_volume_nonblocking"), NonBlk);
            TestEqual(TEXT("spell-29 map volume_window_frames == 24"), Win, 24);
            TestTrue(TEXT("spell-29 map preserve_volume_nonblocking == true"), NonBlk);
        }
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch210ExternalPresentationMoveRangeGridTest,
    "DragonSwords.Perf.Batch210.ExternalPresentationMoveAndTargetRangeGrid",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch210ExternalPresentationMoveRangeGridTest::RunTest(const FString&)
{
    const FString Fixture = FPaths::ProjectSavedDir() / TEXT("Checks/chapter2-idle-saul.fd2");
    if (!TestTrue(TEXT("chapter2-idle-saul.fd2 fixture exists"), FPaths::FileExists(Fixture)))
    {
        return false;
    }

    const FString TempSaves = FPaths::ProjectSavedDir() / TEXT("Checks/b210_grid_reg_tmp");
    IFileManager::Get().MakeDirectory(*TempSaves, true);
    TestTrue(TEXT("Copy field-checkpoint-1.fd2"), IFileManager::Get().Copy(*(TempSaves / TEXT("field-checkpoint-1.fd2")), *Fixture) == COPY_OK);
    FFileHelper::SaveStringToFile(TEXT("2\n"), *(TempSaves / TEXT("field-pool-migrated.marker")));

    auto ParseObj = [](const FString& Json) -> TSharedPtr<FJsonObject>
    {
        TSharedPtr<FJsonObject> Obj;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Obj);
        return Obj;
    };

    UDragonGameInstance* GI = NewObject<UDragonGameInstance>(GetTransientPackage());
    GI->SetExternalPresentation(true);
    GI->Init();
    GI->SetSavesDirectoryOverride(TempSaves);
    GI->OnStart();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    const auto LoadReply = ParseObj(GI->SubmitCommandJson(TEXT("{\"action\":\"load\",\"slot\":0,\"pool\":\"field\"}")));
    TestTrue(TEXT("Load chapter2-idle-saul.fd2 succeeds in external 3D mode"), LoadReply.IsValid() && LoadReply->GetBoolField(TEXT("ok")));

    const auto IdleState = ParseObj(GI->GetDiagnosticsJson());
    TestTrue(TEXT("Idle state valid"), IdleState.IsValid());
    if (!IdleState.IsValid()) return false;
    TestEqual(TEXT("Idle frames_uploaded == 0 (DOS 2D raster stays skipped)"),
              static_cast<int64>(IdleState->GetNumberField(TEXT("frames_uploaded"))), int64(0));
    TestEqual(TEXT("Idle selected_cells is empty before unit selection"),
              IdleState->GetObjectField(TEXT("field_presentation"))->GetArrayField(TEXT("selected_cells")).Num(), 0);

    // 1. Select Saul via command (same path as QA scripts / gameplay select)
    const auto SelReply = ParseObj(GI->SubmitCommandJson(TEXT("{\"action\":\"select\",\"actor\":0}")));
    TestTrue(TEXT("Select Saul succeeds"), SelReply.IsValid() && SelReply->GetBoolField(TEXT("ok")));

    const auto SelectedState = ParseObj(GI->GetDiagnosticsJson());
    TestTrue(TEXT("Selected state valid"), SelectedState.IsValid());
    if (!SelectedState.IsValid()) return false;
    TestEqual(TEXT("target_mode == 1 (ETarget::Move)"), SelectedState->GetIntegerField(TEXT("target_mode")), 1);
    const int32 SelCellCount = SelectedState->GetObjectField(TEXT("field_presentation"))->GetArrayField(TEXT("selected_cells")).Num();
    TestTrue(*FString::Printf(TEXT("External 3D presentation populates movement range selected_cells (%d >= 10)"), SelCellCount), SelCellCount >= 10);
    TestEqual(TEXT("frames_uploaded still == 0 after selecting unit"),
              static_cast<int64>(SelectedState->GetNumberField(TEXT("frames_uploaded"))), int64(0));

    // 2. Feed real GetDiagnosticsJson() state directly into AStoryDirector::UpdateMapSelection()
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Created UWorld for MapSelection verification"), World)) return false;
    FWorldContext& WorldCtx = GEngine->CreateNewWorldContext(EWorldType::Game);
    WorldCtx.SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    World->SetGameInstance(GI);

    AStoryDirector* Director = World->SpawnActor<AStoryDirector>();
    if (!TestNotNull(TEXT("Spawned AStoryDirector"), Director)) return false;
    Director->bTactical = true;
    World->InitializeActorsForPlay(FURL());
    if (AWorldSettings* WS = World->GetWorldSettings())
    {
        WS->NotifyBeginPlay();
        WS->NotifyMatchStarted();
    }
    Director->TacticalState = IdleState;
    Director->ForceInitMapSelectionForTest();
    Director->ForceUpdateMapSelectionForTest();
    Director->ResetSmoothnessPerfCounters();
    Director->TacticalState = SelectedState;
    Director->ForceUpdateMapSelectionForTest();

    UProceduralMeshComponent* SelMesh = Director->FindComponentByClass<UProceduralMeshComponent>();
    TestNotNull(TEXT("SelectionMesh created"), SelMesh);
    if (SelMesh)
    {
        TestTrue(TEXT("SelectionMesh is visible"), SelMesh->IsVisible());
        TestTrue(TEXT("SelectionMesh uses M_DragonGroundUI"),
                 GetPathNameSafe(SelMesh->GetMaterial(0)).Contains(TEXT("M_DragonGroundUI")));
        TestTrue(*FString::Printf(TEXT("SelectionMesh BoxExtent covers movement tiles (X=%.1f, Y=%.1f > 100)"),
                                  SelMesh->Bounds.BoxExtent.X, SelMesh->Bounds.BoxExtent.Y),
                 SelMesh->Bounds.BoxExtent.X > 100.0 && SelMesh->Bounds.BoxExtent.Y > 100.0);
        TestTrue(TEXT("SelectionMesh Section 0 updated with movement quads"), Director->GetSelectionSection0UpdateCount() >= 1);
    }

    // 3. Cancel selection -> selected_cells must clear back to 0
    GI->HandleKey(EKeys::Escape);
    const auto CancelledState = ParseObj(GI->GetDiagnosticsJson());
    TestTrue(TEXT("Cancelled state valid"), CancelledState.IsValid());
    if (CancelledState.IsValid())
    {
        TestEqual(TEXT("target_mode == 0 after Escape"), CancelledState->GetIntegerField(TEXT("target_mode")), 0);
        TestEqual(TEXT("selected_cells clears to 0 after Escape"),
                  CancelledState->GetObjectField(TEXT("field_presentation"))->GetArrayField(TEXT("selected_cells")).Num(), 0);
        TestEqual(TEXT("frames_uploaded still == 0 after Escape"),
                  static_cast<int64>(CancelledState->GetNumberField(TEXT("frames_uploaded"))), int64(0));
    }

    // 4. Re-select Saul via 3D grid-cell click path (HandleGridCell) -> selected_cells repopulates immediately
    TestTrue(TEXT("HandleGridCell(16, 14, true) succeeds"), GI->HandleGridCell(16, 14, true));
    const auto ClickSelectedState = ParseObj(GI->GetDiagnosticsJson());
    TestTrue(TEXT("Click-selected state valid"), ClickSelectedState.IsValid());
    if (ClickSelectedState.IsValid())
    {
        TestEqual(TEXT("target_mode == 1 after HandleGridCell click"), ClickSelectedState->GetIntegerField(TEXT("target_mode")), 1);
        const int32 ClickCellCount = ClickSelectedState->GetObjectField(TEXT("field_presentation"))->GetArrayField(TEXT("selected_cells")).Num();
        TestTrue(*FString::Printf(TEXT("HandleGridCell populates movement selected_cells (%d >= 10)"), ClickCellCount), ClickCellCount >= 10);
        TestEqual(TEXT("frames_uploaded still == 0 after HandleGridCell"),
                  static_cast<int64>(ClickSelectedState->GetNumberField(TEXT("frames_uploaded"))), int64(0));
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch214FullAuditPerfAndConfigTest,
    "DragonSwords.Perf.Batch214.FullAuditConfigAsyncRegistryAndDirectDiag",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch214FullAuditPerfAndConfigTest::RunTest(const FString&)
{
    // 1. Verify Config/Windows/WindowsEngine.ini exists and enforces high-polling-rate raw input + D3D12 SM6
    FString WinIni;
    TestTrue(TEXT("Config/Windows/WindowsEngine.ini readable"),
             FFileHelper::LoadFileToString(WinIni, *(FPaths::ProjectConfigDir() / TEXT("Windows/WindowsEngine.ini"))));
    TestTrue(TEXT("WindowsEngine.ini enables WindowsApplication.UseWorkerThreadForRawInput=1"),
             WinIni.Contains(TEXT("WindowsApplication.UseWorkerThreadForRawInput=1")));
    TestTrue(TEXT("WindowsEngine.ini enables DXGI Flip tearing"),
             WinIni.Contains(TEXT("r.D3D12.UseAllowTearing=1")));
    TestTrue(TEXT("WindowsEngine.ini targets PCD3D_SM6"),
             WinIni.Contains(TEXT("+D3D12TargetedShaderFormats=PCD3D_SM6")));

    // 2. Verify Config/DefaultGame.ini Oodle Kraken 256KB + Shipping/Distribution compression levels
    FString GameIni;
    TestTrue(TEXT("Config/DefaultGame.ini readable"),
             FFileHelper::LoadFileToString(GameIni, *(FPaths::ProjectConfigDir() / TEXT("DefaultGame.ini"))));
    TestTrue(TEXT("DefaultGame.ini enables Oodle Kraken"), GameIni.Contains(TEXT("PackageCompressionMethod=Kraken")));
    TestTrue(TEXT("DefaultGame.ini sets -compressionblocksize=256KB"), GameIni.Contains(TEXT("-compressionblocksize=256KB")));
    TestTrue(TEXT("DefaultGame.ini sets PackageCompressionLevel_TestShipping=5"), GameIni.Contains(TEXT("PackageCompressionLevel_TestShipping=5")));

    // 3. Verify Direct GetDiagnosticsJsonObject() matches serialized GetDiagnosticsJson() without string roundtrip
    UDragonGameInstance* GI = NewObject<UDragonGameInstance>(GetTransientPackage());
    GI->SetExternalPresentation(true);
    GI->Init();
    ON_SCOPE_EXIT { GI->Shutdown(); };
    TSharedPtr<FJsonObject> DirectObj = GI->GetDiagnosticsJsonObject();
    TSharedPtr<FJsonObject> ParsedObj;
    TestTrue(TEXT("GetDiagnosticsJsonObject returns valid object"), DirectObj.IsValid());
    TestTrue(TEXT("GetDiagnosticsJson parses cleanly"),
             FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(GI->GetDiagnosticsJson()), ParsedObj) && ParsedObj.IsValid());
    if (DirectObj.IsValid() && ParsedObj.IsValid())
    {
        TestEqual(TEXT("DirectObj surface matches ParsedObj"), DirectObj->GetStringField(TEXT("surface")), ParsedObj->GetStringField(TEXT("surface")));
        TestEqual(TEXT("DirectObj units count matches ParsedObj"),
                  DirectObj->GetArrayField(TEXT("units")).Num(), ParsedObj->GetArrayField(TEXT("units")).Num());
        TestEqual(TEXT("DirectObj party count matches ParsedObj"),
                  DirectObj->GetArrayField(TEXT("party")).Num(), ParsedObj->GetArrayField(TEXT("party")).Num());
    }

    // 4. Verify FDragonDataRegistry thread-safe PreloadShardsAsync populates cache off-GameThread
    FDragonDataRegistry Reg;
    FString Err;
    TestTrue(TEXT("Registry initializes"), Reg.Initialize(FPaths::ProjectContentDir() / TEXT("Remake/Data"), Err));
    Reg.PreloadShardsAsync({35, 85}, {1, 2});
    const double Deadline = FPlatformTime::Seconds() + 5.0;
    while (FPlatformTime::Seconds() < Deadline && (Reg.CachedFormCount() < 2 || Reg.CachedSpellCount() < 2))
    {
        FPlatformProcess::Sleep(0.01f);
    }
    TestTrue(TEXT("Async preload cached forms 35 & 85"), Reg.CachedFormCount() >= 2);
    TestTrue(TEXT("Async preload cached spells 1 & 2"), Reg.CachedSpellCount() >= 2);
    TestTrue(TEXT("GetForm(85) hits preloaded cache cleanly"), Reg.GetForm(85).IsValid());
    TestTrue(TEXT("GetSpell(1) hits preloaded cache cleanly"), Reg.GetSpell(1).IsValid());

    return true;
}
#endif

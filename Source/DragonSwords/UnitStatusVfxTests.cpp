#if WITH_DEV_AUTOMATION_TESTS
#include "DragonUnitStatusVfx.h"
#include "DragonSurfaceSampling.h"

#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NiagaraActor.h"
#include "NiagaraSystem.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/SoftObjectPath.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonUnitStatusVfxTest,
    "DragonSwords.Presentation.UnitStatusVfx",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
TSharedPtr<FJsonObject> MakeUnitStatusJson(bool bAlive, double Hp, int32 Poison, int32 Paralyze, int32 Forbid)
{
    TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
    Obj->SetBoolField(TEXT("alive"), bAlive);
    Obj->SetNumberField(TEXT("hp"), Hp);
    TArray<TSharedPtr<FJsonValue>> Status;
    Status.Add(MakeShared<FJsonValueNumber>(0));
    Status.Add(MakeShared<FJsonValueNumber>(0));
    Status.Add(MakeShared<FJsonValueNumber>(0));
    Status.Add(MakeShared<FJsonValueNumber>(Poison));
    Status.Add(MakeShared<FJsonValueNumber>(Paralyze));
    Status.Add(MakeShared<FJsonValueNumber>(Forbid));
    Obj->SetArrayField(TEXT("status"), Status);
    return Obj;
}

int32 CountWorldNiagaraActors(UWorld* World)
{
    int32 Count = 0;
    for (TActorIterator<ANiagaraActor> It(World); It; ++It)
    {
        if (IsValid(*It) && !It->IsActorBeingDestroyed())
        {
            ++Count;
        }
    }
    return Count;
}

TSharedPtr<FJsonObject> LoadJsonFileObject(const FString& Path)
{
    FString Raw;
    if (!FFileHelper::LoadFileToString(Raw, *Path)) return nullptr;
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Root)) return nullptr;
    return Root;
}
} // namespace

bool FDragonUnitStatusVfxTest::RunTest(const FString&)
{
    // 1. Read-only Fd2Core status array extraction & lethal-hit (0x20535) guard.
    {
        const FDragonUnitStatusFlags LiveFlags = DragonExtractUnitStatus(MakeUnitStatusJson(true, 48.0, 2, 4, 3));
        TestTrue(TEXT("Living unit reports bAlive"), LiveFlags.bAlive);
        TestEqual(TEXT("Poison turns at index 3"), LiveFlags.PoisonTurns, 2);
        TestEqual(TEXT("Paralyze turns at index 4"), LiveFlags.ParalyzeTurns, 4);
        TestEqual(TEXT("Forbid turns at index 5"), LiveFlags.ForbidTurns, 3);
        TestTrue(TEXT("Living unit activates bParalyzed"), LiveFlags.bParalyzed);
        TestTrue(TEXT("Living unit activates bForbid"), LiveFlags.bForbid);

        const FDragonUnitStatusFlags ZeroHpFlags = DragonExtractUnitStatus(MakeUnitStatusJson(true, 0.0, 0, 3, 2));
        TestFalse(TEXT("Zero-HP unit suppresses persistent paralysis"), ZeroHpFlags.bParalyzed);
        TestFalse(TEXT("Zero-HP unit suppresses persistent forbid"), ZeroHpFlags.bForbid);

        const FDragonUnitStatusFlags DeadFlags = DragonExtractUnitStatus(MakeUnitStatusJson(false, 25.0, 0, 5, 5));
        TestFalse(TEXT("Dead unit suppresses persistent paralysis"), DeadFlags.bParalyzed);
        TestFalse(TEXT("Dead unit suppresses persistent forbid"), DeadFlags.bForbid);
    }

    // 2. Paralysis ArcScale bucketing & deterministic late-segment micro-jerk curves.
    {
        TestTrue(TEXT("Tactical Q-chibi floors ArcScale at adult 1.0"), FMath::IsNearlyEqual(DragonParalysisArcScale(78.0, true), 1.0));
        TestTrue(TEXT("3D battle small creature buckets to 0.5"), FMath::IsNearlyEqual(DragonParalysisArcScale(85.0, false), 0.5));
        TestTrue(TEXT("3D battle humanoid buckets to 1.0"), FMath::IsNearlyEqual(DragonParalysisArcScale(185.0, false), 1.0));
        TestTrue(TEXT("Mounted/dragon buckets to 3.0"), FMath::IsNearlyEqual(DragonParalysisArcScale(520.0, false), 3.0));

        bool bSawImpulseMap = false, bSawRestMap = false;
        bool bSawImpulseBattle = false, bSawRestBattle = false;
        for (int32 Frame = 0; Frame < 80; ++Frame)
        {
            const FRotator JMap = DragonParalysisMicroJerkRotator(double(Frame) / 24.0, 0, true);
            const FRotator JBat = DragonParalysisMicroJerkRotator(double(Frame) / 24.0, 0, false);
            bSawImpulseMap |= (FMath::Abs(JMap.Roll) > 0.35 || FMath::Abs(JMap.Pitch) > 0.20);
            bSawRestMap |= JMap.IsNearlyZero(1e-4);
            bSawImpulseBattle |= (FMath::Abs(JBat.Roll) > 0.35 || FMath::Abs(JBat.Pitch) > 0.20);
            bSawRestBattle |= JBat.IsNearlyZero(1e-4);
        }
        TestTrue(TEXT("Map micro-jerk contains authored electric twitches and quiet rests"), bSawImpulseMap && bSawRestMap);
        TestTrue(TEXT("Battle micro-jerk contains authored electric twitches and quiet rests"), bSawImpulseBattle && bSawRestBattle);

        const FRotator LoopA = DragonParalysisMicroJerkRotator(0.25, 3, true);
        const FRotator LoopB = DragonParalysisMicroJerkRotator(0.25 + (155.0 - 84.0) / 24.0, 3, true);
        TestTrue(TEXT("Map micro-jerk loops cleanly over 71-frame late segment"), LoopA.Equals(LoopB, 1e-4));
    }

    // 3. Forbid 3-band winding orbit geometry (1.4 turns/sec, +38/-38/+6 deg).
    {
        FDragonForbidHeadMetrics MapMetrics;
        MapMetrics.WrapRadius = 40.0;
        MapMetrics.OrbitRadius = 0.92 * 40.0;
        const FVector Head(100.0, 200.0, 110.0);
        const FVector Ground(100.0, 200.0, 0.0);
        const FVector Cam(-500.0, -400.0, 950.0);

        for (int32 Band = 0; Band < 3; ++Band)
        {
            const FVector P0 = DragonEvaluateForbidBandPosition(Head, Ground, Cam, MapMetrics, Band, 0.15, true);
            const FVector PPeriod = DragonEvaluateForbidBandPosition(Head, Ground, Cam, MapMetrics, Band, 0.15 + (1.0 / 1.4), true);
            TestTrue(TEXT("Map forbid band stays on exact OrbitRadius sphere"),
                FMath::IsNearlyEqual(FVector::Dist(P0, Head), MapMetrics.OrbitRadius, 0.02));
            TestTrue(TEXT("Map forbid band completes exact period at 1.4 turns/sec"),
                P0.Equals(PPeriod, 0.02));
        }
    }

    // 4. Verify all cooked Niagara status systems exist on disk and load cleanly.
    {
        const TCHAR* AssetPaths[] = {
            UDragonUnitStatusVfxComponent::MapParalyzeArcAssetPath(),
            UDragonUnitStatusVfxComponent::BattleParalyzeArcAssetPath(),
            UDragonUnitStatusVfxComponent::MapForbidBandAssetPath(),
            UDragonUnitStatusVfxComponent::BattleForbidHeadWrapAssetPath(),
            UDragonUnitStatusVfxComponent::BattleForbidBandAssetPath(),
        };
        for (const TCHAR* Path : AssetPaths)
        {
            UNiagaraSystem* Sys = Cast<UNiagaraSystem>(FSoftObjectPath(Path).TryLoad());
            TestNotNull(*FString::Printf(TEXT("Load status NiagaraSystem %s"), Path), Sys);
        }
    }

    // 5. Full tactical + battle SkeletalMesh CPU surface sampling completeness (including 002, 076, 119).
    {
        const FString DataDir = FPaths::ProjectContentDir() / TEXT("Remake/Data");
        const TSharedPtr<FJsonObject> TacticalReg = LoadJsonFileObject(DataDir / TEXT("tactical-registry.json"));
        const TSharedPtr<FJsonObject> BattleIdx = LoadJsonFileObject(DataDir / TEXT("battle-character-index.json"));
        if (!TestTrue(TEXT("Load tactical-registry.json & battle-character-index.json"), TacticalReg.IsValid() && BattleIdx.IsValid()))
        {
            return false;
        }

        TMap<FString, FString> UniqueMeshes;
        TSet<int32> CheckedTacticalForms, CheckedBattleForms;

        const TSharedPtr<FJsonObject> TacForms = TacticalReg->GetObjectField(TEXT("forms"));
        for (const auto& Pair : TacForms->Values)
        {
            const int32 FormId = FCString::Atoi(*Pair.Key);
            CheckedTacticalForms.Add(FormId);
            const FString SkPkg = Pair.Value->AsObject()->GetStringField(TEXT("sk"));
            FString AssetName;
            SkPkg.Split(TEXT("/"), nullptr, &AssetName, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
            const FString ObjPath = SkPkg.Contains(TEXT(".")) ? SkPkg : FString::Printf(TEXT("%s.%s"), *SkPkg, *AssetName);
            UniqueMeshes.FindOrAdd(ObjPath, FString::Printf(TEXT("tactical_form_%d"), FormId));
        }

        const TSharedPtr<FJsonObject> BatForms = BattleIdx->GetObjectField(TEXT("forms"));
        for (const auto& Pair : BatForms->Values)
        {
            const int32 FormId = FCString::Atoi(*Pair.Key);
            CheckedBattleForms.Add(FormId);
            const FString ShardRel = Pair.Value->AsObject()->GetStringField(TEXT("shard"));
            const TSharedPtr<FJsonObject> Shard = LoadJsonFileObject(DataDir / ShardRel);
            if (!TestTrue(*FString::Printf(TEXT("Load battle form shard %s"), *ShardRel), Shard.IsValid()))
            {
                return false;
            }
            UniqueMeshes.FindOrAdd(Shard->GetStringField(TEXT("mesh")), FString::Printf(TEXT("battle_form_%d"), FormId));
            const TArray<TSharedPtr<FJsonValue>>* Companions = nullptr;
            if (Shard->TryGetArrayField(TEXT("companion_parts"), Companions) && Companions)
            {
                for (const TSharedPtr<FJsonValue>& Val : *Companions)
                {
                    FString CompMesh;
                    if (Val->AsObject() && Val->AsObject()->TryGetStringField(TEXT("mesh"), CompMesh) && !CompMesh.IsEmpty())
                    {
                        UniqueMeshes.FindOrAdd(CompMesh, FString::Printf(TEXT("battle_companion_%d"), FormId));
                    }
                }
            }
        }

        for (int32 KeyForm : {2, 76, 119})
        {
            TestTrue(*FString::Printf(TEXT("Tactical registry covers form %03d"), KeyForm), CheckedTacticalForms.Contains(KeyForm));
            TestTrue(*FString::Printf(TEXT("Battle registry covers form %03d"), KeyForm), CheckedBattleForms.Contains(KeyForm));
        }

        int32 MissingCpuCount = 0;
        for (const auto& Pair : UniqueMeshes)
        {
            USkeletalMesh* Mesh = Cast<USkeletalMesh>(FSoftObjectPath(Pair.Key).TryLoad());
            if (!TestNotNull(*FString::Printf(TEXT("Load %s (%s)"), *Pair.Value, *Pair.Key), Mesh))
            {
                ++MissingCpuCount;
                continue;
            }
            const FSkeletalMeshRenderData* Render = Mesh->GetResourceForRendering();
            const bool bBufferCpu = Render && !Render->LODRenderData.IsEmpty() &&
                Render->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess();
            const bool bNativeSurface = UDragonSurfaceSampling::HasNativeSurfaceSampling(Mesh);
            if (!bBufferCpu || !bNativeSurface)
            {
                ++MissingCpuCount;
                AddError(FString::Printf(TEXT("SkeletalMesh missing CPU surface sampling [%s]: %s (native=%d buffer=%d)"),
                    *Pair.Value, *Pair.Key, bNativeSurface ? 1 : 0, bBufferCpu ? 1 : 0));
            }
        }
        TestEqual(TEXT("100% of tactical + battle SkeletalMeshes have CPU surface sampling enabled"), MissingCpuCount, 0);
    }

    // 6. Live UWorld component lifecycle: 600-tick stationary drift guard, peak-jerk cure/suspend reset, and mounted DepthProxy guard.
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Create transient world for status VFX lifecycle test"), World))
    {
        return false;
    }

    USkeletalMesh* ChibiMesh = Cast<USkeletalMesh>(
        FSoftObjectPath(TEXT("/Game/Shared/SkeletalMesh/2bfcf2c55831/SK_Hano_Map_V2B1R05.SK_Hano_Map_V2B1R05")).TryLoad());
    UAnimSequence* ChibiIdle = Cast<UAnimSequence>(
        FSoftObjectPath(TEXT("/Game/Shared/AnimSequence/27f0d0cff34b/A_Hano_Idle_V2B1R05.A_Hano_Idle_V2B1R05")).TryLoad());
    USkeletalMesh* RiderMesh = Cast<USkeletalMesh>(
        FSoftObjectPath(TEXT("/Game/Shared/BattleCharacters/Form001/SK_Form001.SK_Form001")).TryLoad());
    USkeletalMesh* DragonMesh = Cast<USkeletalMesh>(
        FSoftObjectPath(TEXT("/Game/Shared/BattleCharacters/Dragons104105127/SK_Dragon.SK_Dragon")).TryLoad());

    if (!TestNotNull(TEXT("Load Q-chibi mesh"), ChibiMesh) ||
        !TestNotNull(TEXT("Load Q-chibi idle anim"), ChibiIdle) ||
        !TestNotNull(TEXT("Load battle rider mesh"), RiderMesh) ||
        !TestNotNull(TEXT("Load battle dragon companion mesh"), DragonMesh))
    {
        World->DestroyWorld(false);
        return false;
    }

    AActor* Host = World->SpawnActor<AActor>();
    UDragonUnitStatusVfxComponent* StatusComp = NewObject<UDragonUnitStatusVfxComponent>(Host, TEXT("TestStatusVfx"));
    Host->AddInstanceComponent(StatusComp);
    StatusComp->RegisterComponent();

    constexpr double InitialYaw = 135.0;
    ASkeletalMeshActor* ChibiActor = World->SpawnActor<ASkeletalMeshActor>(
        FVector(0.0, 0.0, 0.0), FRotator(0.0, InitialYaw, 0.0));
    USkeletalMeshComponent* ChibiComp = ChibiActor->GetSkeletalMeshComponent();
    ChibiComp->SetSkeletalMeshAsset(ChibiMesh);
    ChibiComp->PlayAnimation(ChibiIdle, true);
    ChibiComp->SetPosition(0.25f, false);
    ChibiComp->TickAnimation(0.0f, false);
    ChibiComp->RefreshBoneTransforms();

    // 6a. Tactical Map: 600 stationary ticks without external ActorRotation reset -> zero quaternion drift & clean zeroing at peak jerk.
    {
        FDragonTacticalStatusInput In;
        In.Slot = 0;
        In.Form = 1;
        In.UnitActor = ChibiActor;
        In.bParalyzed = true;
        In.bForbid = true;
        In.bAllowBodyFreezeAndJerk = true;

        bool bBoundedAcross600Ticks = true;
        bool bObservedNonZeroJerkOnActor = false;
        for (int32 TickIdx = 0; TickIdx < 600; ++TickIdx)
        {
            StatusComp->UpdateTactical(1.0 / 24.0, FVector(-600.0, -600.0, 950.0), {In});
            const FRotator Rot = ChibiActor->GetActorRotation();
            if (FMath::Abs(Rot.Pitch) >= 1.0 || FMath::Abs(Rot.Roll) >= 1.0 ||
                FMath::Abs(FMath::FindDeltaAngleDegrees(Rot.Yaw, InitialYaw)) >= 0.05)
            {
                bBoundedAcross600Ticks = false;
                break;
            }
            if (FMath::Abs(Rot.Pitch) > 0.25 || FMath::Abs(Rot.Roll) > 0.25)
            {
                bObservedNonZeroJerkOnActor = true;
            }
        }
        TestTrue(TEXT("600 stationary UpdateTactical ticks keep |Pitch| < 1 deg, |Roll| < 1 deg and zero Yaw drift"), bBoundedAcross600Ticks);
        TestTrue(TEXT("Stationary paralyzed actor exhibits authored micro-jerk impulses"), bObservedNonZeroJerkOnActor);
        TestEqual(TEXT("Tactical spawned Niagara actors (1 arc + 3 bands)"), StatusComp->SpawnedEffectActorCount(), 4);
        TestTrue(TEXT("Tactical paralysis pauses unit idle animation"), bool(ChibiComp->bPauseAnims));

        // Advance specifically onto an active micro-jerk peak frame, then test SuspendTacticalSlots zeroing.
        for (int32 Step = 0; Step < 80; ++Step)
        {
            const FRotator Cur = ChibiActor->GetActorRotation();
            if (FMath::Abs(Cur.Pitch) > 0.25 || FMath::Abs(Cur.Roll) > 0.25) break;
            StatusComp->UpdateTactical(1.0 / 24.0, FVector(-600.0, -600.0, 950.0), {In});
        }
        TestTrue(TEXT("Positioned at active micro-jerk peak before SuspendTacticalSlots"),
            FMath::Abs(ChibiActor->GetActorRotation().Pitch) > 0.20 || FMath::Abs(ChibiActor->GetActorRotation().Roll) > 0.20);

        StatusComp->SuspendTacticalSlots({0}, {0}, {0});
        TestFalse(TEXT("SuspendTacticalSlots restores bPauseAnims=false before spell Initialize"), bool(ChibiComp->bPauseAnims));
        TestTrue(TEXT("SuspendTacticalSlots zeroes Pitch & Roll at micro-jerk peak"),
            FMath::IsNearlyZero(ChibiActor->GetActorRotation().Pitch, 1e-4) &&
            FMath::IsNearlyZero(ChibiActor->GetActorRotation().Roll, 1e-4) &&
            FMath::IsNearlyEqual(FMath::FindDeltaAngleDegrees(ChibiActor->GetActorRotation().Yaw, InitialYaw), 0.0, 1e-3));

        // Resume and stop on another active micro-jerk peak, then cure/expire directly (e.g. item-7 / turn expiry).
        for (int32 Step = 0; Step < 80; ++Step)
        {
            StatusComp->UpdateTactical(1.0 / 24.0, FVector(-600.0, -600.0, 950.0), {In});
            const FRotator Cur = ChibiActor->GetActorRotation();
            if (FMath::Abs(Cur.Pitch) > 0.25 || FMath::Abs(Cur.Roll) > 0.25) break;
        }
        TestTrue(TEXT("Positioned at active micro-jerk peak before direct status cure/expiry"),
            FMath::Abs(ChibiActor->GetActorRotation().Pitch) > 0.20 || FMath::Abs(ChibiActor->GetActorRotation().Roll) > 0.20);

        StatusComp->UpdateTactical(1.0 / 24.0, FVector(-600.0, -600.0, 950.0), {});
        TestTrue(TEXT("Direct cure/expiry zeroes Pitch & Roll and preserves exact Yaw"),
            FMath::IsNearlyZero(ChibiActor->GetActorRotation().Pitch, 1e-4) &&
            FMath::IsNearlyZero(ChibiActor->GetActorRotation().Roll, 1e-4) &&
            FMath::IsNearlyEqual(FMath::FindDeltaAngleDegrees(ChibiActor->GetActorRotation().Yaw, InitialYaw), 0.0, 1e-3));
        TestEqual(TEXT("Tactical cure clears all spawned Niagara actors"), StatusComp->SpawnedEffectActorCount(), 0);
        TestEqual(TEXT("Zero residual Niagara actors in world after tactical cure"), CountWorldNiagaraActors(World), 0);
        TestFalse(TEXT("Cured tactical unit resumes normal animation"), bool(ChibiComp->bPauseAnims));
    }

    // 6b. 3D Battle: mounted rider + dragon companion + LeaderPose DepthProxy -> 2 ParaArcs + 1 HeadWrap + 3 Bands = 6 actors.
    ASkeletalMeshActor* MountedActor = World->SpawnActor<ASkeletalMeshActor>(FVector(300.0, 0.0, 0.0), FRotator(0.0, 90.0, 0.0));
    USkeletalMeshComponent* PrimaryRider = MountedActor->GetSkeletalMeshComponent();
    PrimaryRider->SetSkeletalMeshAsset(RiderMesh);
    PrimaryRider->RefreshBoneTransforms();

    USkeletalMeshComponent* MountComp = NewObject<USkeletalMeshComponent>(MountedActor);
    MountComp->SetSkeletalMeshAsset(DragonMesh);
    MountedActor->AddInstanceComponent(MountComp);
    MountComp->SetupAttachment(PrimaryRider);
    MountComp->RegisterComponent();
    MountComp->RefreshBoneTransforms();

    USkeletalMeshComponent* DepthProxy = NewObject<USkeletalMeshComponent>(MountedActor);
    DepthProxy->SetSkeletalMeshAsset(RiderMesh);
    DepthProxy->SetLeaderPoseComponent(PrimaryRider, true, false);
    MountedActor->AddInstanceComponent(DepthProxy);
    DepthProxy->SetupAttachment(PrimaryRider);
    DepthProxy->RegisterComponent();

    {
        FDragonBattleStatusInput BattleIn;
        BattleIn.Slot = 7;
        BattleIn.Side = 1;
        BattleIn.Form = 104;
        BattleIn.UnitActor = MountedActor;
        BattleIn.bParalyzed = true;
        BattleIn.bForbid = true;
        StatusComp->UpdateBattle(1.0 / 24.0, FVector(0.0, -700.0, 220.0), {BattleIn});

        TestEqual(TEXT("Battle mounted unit spawns 2 ParaArcs (skips DepthProxy) + 1 HeadWrap + 3 Bands"),
            StatusComp->SpawnedEffectActorCount(), 6);
        const TSharedRef<FJsonObject> Diag = StatusComp->Diagnostics();
        TestEqual(TEXT("Diagnostics reports 6 spawned Niagara actors"),
            int32(Diag->GetNumberField(TEXT("spawned_niagara_actors"))), 6);

        StatusComp->ClearAll();
        TestEqual(TEXT("ClearAll destroys every battle Niagara actor cleanly"), CountWorldNiagaraActors(World), 0);
    }

    World->DestroyWorld(false);
    return true;
}
#endif

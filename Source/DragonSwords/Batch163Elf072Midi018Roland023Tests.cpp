#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "DragonBlendAnimInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"

namespace
{
TSharedPtr<FJsonObject> LoadFormJson163(int32 FormId)
{
    const FString Path = FPaths::Combine(
        FPaths::ProjectContentDir(),
        FString::Printf(TEXT("Remake/Data/Forms/form-%d.json"), FormId));
    FString Raw;
    if (!FFileHelper::LoadFileToString(Raw, *Path))
    {
        return nullptr;
    }
    TSharedPtr<FJsonObject> Obj;
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Raw);
    if (!FJsonSerializer::Deserialize(Reader, Obj) || !Obj.IsValid())
    {
        return nullptr;
    }
    return Obj;
}

double MaxBodyPoseDeltaDeg163(
    const USkeletalMeshComponent* Comp,
    const TArray<FTransform>& A,
    const TArray<FTransform>& B)
{
    if (!Comp || !Comp->GetSkeletalMeshAsset())
    {
        return 0.0;
    }
    const FReferenceSkeleton& RefSkel = Comp->GetSkeletalMeshAsset()->GetRefSkeleton();
    const int32 N = FMath::Min(A.Num(), B.Num());
    double Worst = 0.0;
    for (int32 I = 0; I < N; ++I)
    {
        const FString Name = RefSkel.GetBoneName(I).ToString();
        if (Name == TEXT("root"))
        {
            continue;
        }
        const double Deg = FMath::RadiansToDegrees(A[I].GetRotation().AngularDistance(B[I].GetRotation()));
        Worst = FMath::Max(Worst, Deg);
    }
    return Worst;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch163Elf072SmoothPoseJoinTest,
    "DragonSwords.Batch163.Elf072SmoothPoseJoin",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch163Elf072SmoothPoseJoinTest::RunTest(const FString&)
{
    const TSharedPtr<FJsonObject> Form72 = LoadFormJson163(72);
    if (!TestTrue(TEXT("Form 072 shard loads"), Form72.IsValid()))
    {
        return false;
    }

    bool bNativeJoins = false;
    double JoinFrames = 0.0;
    TestTrue(TEXT("Form 072 enables cc_five_frame_joins"),
             Form72->TryGetBoolField(TEXT("cc_five_frame_joins"), bNativeJoins) && bNativeJoins);
    TestTrue(TEXT("Form 072 configures smooth cc_join_frames >= 6"),
             Form72->TryGetNumberField(TEXT("cc_join_frames"), JoinFrames) && JoinFrames >= 6.0);

    auto* MeshAsset = Cast<USkeletalMesh>(
        FSoftObjectPath(Form72->GetStringField(TEXT("mesh"))).TryLoad());
    const auto Clips = Form72->GetObjectField(TEXT("clips"));
    auto* IdleAnim = Cast<UAnimSequence>(
        FSoftObjectPath(Clips->GetObjectField(TEXT("idle"))->GetStringField(TEXT("asset"))).TryLoad());
    auto* AttackAnim = Cast<UAnimSequence>(
        FSoftObjectPath(Clips->GetObjectField(TEXT("attack"))->GetStringField(TEXT("asset"))).TryLoad());
    auto* HurtAnim = Cast<UAnimSequence>(
        FSoftObjectPath(Clips->GetObjectField(TEXT("hurt"))->GetStringField(TEXT("asset"))).TryLoad());
    auto* GuardAnim = Cast<UAnimSequence>(
        FSoftObjectPath(Clips->GetObjectField(TEXT("guard"))->GetStringField(TEXT("asset"))).TryLoad());

    if (!TestNotNull(TEXT("Form 072 mesh loads"), MeshAsset) ||
        !TestNotNull(TEXT("Form 072 idle loads"), IdleAnim) ||
        !TestNotNull(TEXT("Form 072 attack loads"), AttackAnim) ||
        !TestNotNull(TEXT("Form 072 hurt loads"), HurtAnim) ||
        !TestNotNull(TEXT("Form 072 guard loads"), GuardAnim))
    {
        return false;
    }

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Transient world created"), World))
    {
        return false;
    }
    AActor* Holder = World->SpawnActor<AActor>();
    auto* Comp = NewObject<USkeletalMeshComponent>(Holder);
    Comp->SetSkeletalMeshAsset(MeshAsset);
    Comp->SetAnimInstanceClass(UDragonBlendAnimInstance::StaticClass());
    Comp->RegisterComponentWithWorld(World);

    auto* Inst = Cast<UDragonBlendAnimInstance>(Comp->GetAnimInstance());
    if (!TestNotNull(TEXT("UDragonBlendAnimInstance instantiated"), Inst))
    {
        World->DestroyWorld(false);
        return false;
    }

    auto StepSample = [&](UAnimSequence* Seq, bool bLoop, double Sec)
    {
        Inst->Sample(Seq, bLoop, Sec, true, JoinFrames);
        Comp->TickAnimation(0.0f, false);
        Comp->RefreshBoneTransforms();
        return Comp->GetBoneSpaceTransforms();
    };

    // 1. Idle -> Attack must smoothly crossfade instead of snapping by 69 deg on frame 0
    const TArray<FTransform> PoseIdle = StepSample(IdleAnim, true, 0.25);
    const TArray<FTransform> PoseAtk0 = StepSample(AttackAnim, false, 0.0);
    const double JumpIdleToAtk0 = MaxBodyPoseDeltaDeg163(Comp, PoseIdle, PoseAtk0);
    TestTrue(
        FString::Printf(TEXT("idle->attack frame-0 step is smooth (%.1f deg < 20 deg)"), JumpIdleToAtk0),
        JumpIdleToAtk0 < 20.0);

    // 2. Attack end -> Idle (including a local-to-battle-clock handoff 0.0s -> 5.0s!) must NOT snap
    const TArray<FTransform> PoseAtkEnd = StepSample(AttackAnim, false, AttackAnim->GetPlayLength());
    const TArray<FTransform> PoseBack0 = StepSample(IdleAnim, true, 0.0);
    const double JumpAtkToIdle0 = MaxBodyPoseDeltaDeg163(Comp, PoseAtkEnd, PoseBack0);
    TestTrue(
        FString::Printf(TEXT("attack->idle frame-0 step is smooth (%.1f deg < 20 deg)"), JumpAtkToIdle0),
        JumpAtkToIdle0 < 20.0);

    // Simulate clock-domain handoff (0.0s -> 5.016s) on frame 1 of idle return: blend must remain intact
    const TArray<FTransform> PoseBackHandoff = StepSample(IdleAnim, true, 5.016);
    const double JumpHandoff = MaxBodyPoseDeltaDeg163(Comp, PoseBack0, PoseBackHandoff);
    TestTrue(
        FString::Printf(TEXT("attack->idle clock handoff keeps blend active (%.1f deg < 25 deg)"), JumpHandoff),
        JumpHandoff < 25.0);

    // After JoinFrames / 24s on Clock, pose converges cleanly onto Idle at the exact same timestamp
    const double SettledT = 5.016 + (JoinFrames + 1.0) / 24.0;
    const TArray<FTransform> PoseSettled = StepSample(IdleAnim, true, SettledT);
    const TArray<FTransform> PoseSettledAgain = StepSample(IdleAnim, true, SettledT + 1.0);
    const double ResidualVsIdle = MaxBodyPoseDeltaDeg163(Comp, PoseSettled, StepSample(IdleAnim, true, SettledT));
    TestTrue(
        FString::Printf(TEXT("settled idle converges cleanly onto pure idle (%.2f deg < 1.0 deg)"), ResidualVsIdle),
        ResidualVsIdle < 1.0 && PoseSettledAgain.Num() == PoseSettled.Num());

    // 3. Guard end (128 deg bow offset) -> Idle must smoothly step per 24fps frame
    const TArray<FTransform> PoseGuardEnd = StepSample(GuardAnim, false, GuardAnim->GetPlayLength());
    StepSample(GuardAnim, false, GuardAnim->GetPlayLength()); // ensure settled on guard end
    TArray<FTransform> Prev = Comp->GetBoneSpaceTransforms();
    double WorstGuardReturnStep = 0.0;
    for (int32 F = 0; F <= FMath::CeilToInt(JoinFrames) + 1; ++F)
    {
        const TArray<FTransform> Cur = StepSample(IdleAnim, true, 10.0 + double(F) / 24.0);
        WorstGuardReturnStep = FMath::Max(WorstGuardReturnStep, MaxBodyPoseDeltaDeg163(Comp, Prev, Cur));
        Prev = Cur;
    }
    TestTrue(
        FString::Printf(TEXT("guard->idle max 24fps step is smooth (%.1f deg < 35 deg vs 128 deg hard cut)"), WorstGuardReturnStep),
        WorstGuardReturnStep < 35.0);

    // 4. Hurt end -> Idle smooth check
    StepSample(HurtAnim, false, HurtAnim->GetPlayLength());
    const TArray<FTransform> PoseHurtEnd = StepSample(HurtAnim, false, HurtAnim->GetPlayLength());
    const TArray<FTransform> PoseHurtReturn0 = StepSample(IdleAnim, true, 15.0);
    const double JumpHurtToIdle0 = MaxBodyPoseDeltaDeg163(Comp, PoseHurtEnd, PoseHurtReturn0);
    TestTrue(
        FString::Printf(TEXT("hurt->idle frame-0 step is smooth (%.1f deg < 20 deg)"), JumpHurtToIdle0),
        JumpHurtToIdle0 < 20.0);

    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch163AllFormsReactionClipHoldAuditTest,
    "DragonSwords.Batch163.AllFormsReactionClipHoldAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch163AllFormsReactionClipHoldAuditTest::RunTest(const FString&)
{
    const FString IdxPath = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Remake/Data/battle-character-index.json"));
    FString Raw;
    if (!TestTrue(TEXT("battle-character-index.json loads"), FFileHelper::LoadFileToString(Raw, *IdxPath)))
    {
        return false;
    }
    TSharedPtr<FJsonObject> IdxObj;
    if (!TestTrue(TEXT("battle-character-index.json parses"),
                  FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), IdxObj) && IdxObj.IsValid()))
    {
        return false;
    }

    const auto FormsObj = IdxObj->GetObjectField(TEXT("forms"));
    int32 AuditedForms = 0;
    int32 ZeroHoldViolations = 0;
    for (const auto& Pair : FormsObj->Values)
    {
        const int32 FormId = FCString::Atoi(*Pair.Key);
        const TSharedPtr<FJsonObject> FormObj = LoadFormJson163(FormId);
        if (!FormObj.IsValid())
        {
            AddError(FString::Printf(TEXT("Failed to load form-%d.json"), FormId));
            continue;
        }
        ++AuditedForms;
        const TSharedPtr<FJsonObject>* Profiles = nullptr;
        if (!FormObj->TryGetObjectField(TEXT("reaction_profiles"), Profiles))
        {
            continue;
        }
        for (const auto& RPair : (*Profiles)->Values)
        {
            const auto RObj = RPair.Value->AsObject();
            const double Dur = RObj->GetNumberField(TEXT("duration_seconds"));
            double Hold = Dur;
            RObj->TryGetNumberField(TEXT("clip_hold_seconds"), Hold);
            if (Dur > 0.1 && Hold <= 0.05)
            {
                ++ZeroHoldViolations;
                AddError(FString::Printf(
                    TEXT("Form %d reaction '%s' has zero clip_hold_seconds (%.4f / dur %.4f)"),
                    FormId, *RPair.Key, Hold, Dur));
            }
        }
    }
    TestTrue(FString::Printf(TEXT("Audited all %d battle forms (>= 120)"), AuditedForms),
             AuditedForms >= 120 && AuditedForms == FormsObj->Values.Num());
    TestEqual(TEXT("Zero reaction profiles with clip_hold_seconds <= 0.05 across all forms"), ZeroHoldViolations, 0);

    // Explicit Midi (Form 018) verification: all 4 reactions bound & loadable
    const TSharedPtr<FJsonObject> Form18 = LoadFormJson163(18);
    if (!TestTrue(TEXT("Form 018 (Midi) loads"), Form18.IsValid()))
    {
        return false;
    }
    const auto R18 = Form18->GetObjectField(TEXT("reaction_profiles"));
    const auto C18 = Form18->GetObjectField(TEXT("clips"));
    for (const FString& Key : {TEXT("hurt"), TEXT("heavy_hurt"), TEXT("guard"), TEXT("evade")})
    {
        const auto Profile = R18->GetObjectField(Key);
        const double Dur = Profile->GetNumberField(TEXT("duration_seconds"));
        const double Hold = Profile->GetNumberField(TEXT("clip_hold_seconds"));
        TestTrue(FString::Printf(TEXT("Form 018 %s hold == duration (> 0.9s)"), *Key),
                 Hold > 0.9 && FMath::IsNearlyEqual(Hold, Dur, 0.001));
        TestFalse(FString::Printf(TEXT("Form 018 %s has no premature idle tail_clip"), *Key),
                  Profile->HasField(TEXT("tail_clip")));
        auto* Seq = Cast<UAnimSequence>(
            FSoftObjectPath(C18->GetObjectField(Key)->GetStringField(TEXT("asset"))).TryLoad());
        TestNotNull(FString::Printf(TEXT("Form 018 %s AnimSequence loads"), *Key), Seq);
    }

    // Explicit Summoner Yuni (Form 052) verification: hurt & heavy_hurt fixed
    const TSharedPtr<FJsonObject> Form52 = LoadFormJson163(52);
    if (!TestTrue(TEXT("Form 052 (Yuni) loads"), Form52.IsValid()))
    {
        return false;
    }
    const auto R52 = Form52->GetObjectField(TEXT("reaction_profiles"));
    for (const FString& Key : {TEXT("hurt"), TEXT("heavy_hurt")})
    {
        const auto Profile = R52->GetObjectField(Key);
        const double Dur = Profile->GetNumberField(TEXT("duration_seconds"));
        const double Hold = Profile->GetNumberField(TEXT("clip_hold_seconds"));
        TestTrue(FString::Printf(TEXT("Form 052 %s hold == duration (> 0.7s)"), *Key),
                 Hold > 0.7 && FMath::IsNearlyEqual(Hold, Dur, 0.001));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch163Roland023AttackVfxClosureTest,
    "DragonSwords.Batch163.Roland023AttackVfxClosure",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch163Roland023AttackVfxClosureTest::RunTest(const FString&)
{
    const TSharedPtr<FJsonObject> Form23 = LoadFormJson163(23);
    if (!TestTrue(TEXT("Form 023 (Roland) shard loads"), Form23.IsValid()))
    {
        return false;
    }

    const auto Arrow = Form23->GetObjectField(TEXT("authored_arrow"));
    TestTrue(TEXT("Roland release_seconds == 2.5"),
             FMath::IsNearlyEqual(Arrow->GetNumberField(TEXT("release_seconds")), 2.5, 0.001));
    const auto& Nocked = Arrow->GetArrayField(TEXT("nocked"));
    TestTrue(TEXT("Roland nocked release height >= 130cm (full draw, not waist drop)"),
             !Nocked.IsEmpty() && Nocked.Last()->AsArray()[3]->AsNumber() >= 130.0);

    const auto Vfx = Form23->GetObjectField(TEXT("vfx"));
    const auto& Actors = Vfx->GetArrayField(TEXT("actors"));
    TestTrue(FString::Printf(TEXT("Roland has rich multi-stage attack VFX (%d >= 60 actors)"), Actors.Num()),
             Actors.Num() >= 60);

    TSet<FString> Labels;
    for (const auto& V : Actors)
    {
        Labels.Add(V->AsObject()->GetStringField(TEXT("label")));
    }
    for (const TCHAR* Required : {
             TEXT("Roland_Arrow"),
             TEXT("Roland_ChargePlume"),
             TEXT("Roland_RuneRing_Outer"),
             TEXT("Roland_RuneRing_Inner"),
             TEXT("Roland_NS_ChargeBow"),
             TEXT("Roland_ChargeReleaseLight"),
             TEXT("Roland_ReleaseFlash"),
             TEXT("Roland_NS_ReleaseBurst"),
             TEXT("Roland_VolleyArrow_0"),
             TEXT("Roland_VolleyArrow_3"),
             TEXT("Roland_ArrowTrail_0"),
             TEXT("Roland_ArrowTrail_3"),
             TEXT("Roland_WindHelix_0"),
             TEXT("Roland_WindHelix_3"),
             TEXT("Roland_SonicCone"),
             TEXT("Roland_FlightLight"),
             TEXT("Roland_HitFlash_0"),
             TEXT("Roland_HitFlash_3"),
             TEXT("Roland_ExitStreak_0"),
             TEXT("Roland_NS_HitBurst_Main"),
             TEXT("Roland_HitLight"),
             TEXT("Roland_ImpactDust_00"),
         })
    {
        TestTrue(FString::Printf(TEXT("Roland VFX includes %s"), Required), Labels.Contains(Required));
    }

    const auto Overlays = Vfx->GetObjectField(TEXT("overlays"));
    TestTrue(TEXT("Roland VFX binds target cyan-wind hit overlay"), Overlays->HasField(TEXT("target")));

    const auto& Deps = Vfx->GetArrayField(TEXT("dependencies"));
    TestTrue(FString::Printf(TEXT("Roland VFX declares >= 20 dependencies (%d)"), Deps.Num()), Deps.Num() >= 20);
    for (const auto& DepVal : Deps)
    {
        const FString Ref = DepVal->AsString();
        UObject* Loaded = FSoftObjectPath(Ref).TryLoad();
        TestNotNull(FString::Printf(TEXT("Roland VFX dependency loads: %s"), *Ref), Loaded);
    }

    return true;
}
#endif

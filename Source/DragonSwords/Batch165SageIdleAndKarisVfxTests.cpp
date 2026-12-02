#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NiagaraSystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/SoftObjectPath.h"

namespace
{
TSharedPtr<FJsonObject> LoadJson165(const FString& RelContentPath)
{
    const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), RelContentPath);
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

double SampleCurve165(const TArray<TSharedPtr<FJsonValue>>& Pts, double X)
{
    if (Pts.IsEmpty())
    {
        return 0.0;
    }
    const auto First = Pts[0]->AsArray();
    if (X <= First[0]->AsNumber())
    {
        return First[1]->AsNumber();
    }
    for (int32 I = 1; I < Pts.Num(); ++I)
    {
        const auto A = Pts[I - 1]->AsArray();
        const auto B = Pts[I]->AsArray();
        const double AX = A[0]->AsNumber();
        const double BX = B[0]->AsNumber();
        if (X <= BX)
        {
            const double T = FMath::Clamp((X - AX) / FMath::Max(1e-6, BX - AX), 0.0, 1.0);
            return FMath::Lerp(A[1]->AsNumber(), B[1]->AsNumber(), T);
        }
    }
    return Pts.Last()->AsArray()[1]->AsNumber();
}

double CurveMax165(const TArray<TSharedPtr<FJsonValue>>& Pts)
{
    double Best = -1e9;
    for (const auto& V : Pts)
    {
        const auto& A = V->AsArray();
        if (A.Num() >= 2)
        {
            Best = FMath::Max(Best, A[1]->AsNumber());
        }
    }
    return Best;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch165SophiaAndShanUprightIdleTest,
    "DragonSwords.Batch165.SophiaAndShanUprightIdle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch165SophiaAndShanUprightIdleTest::RunTest(const FString&)
{
    const FString S61NewPath = TEXT("/Game/Shared/AnimSequence/Batch165/A_S61_idle_b165.A_S61_idle_b165");
    const FString S64NewPath = TEXT("/Game/Shared/AnimSequence/Batch165/A_S64_idle_b165.A_S64_idle_b165");

    for (const TCHAR* FormFile : {TEXT("Remake/Data/Forms/form-43.json"), TEXT("Remake/Data/Forms/form-61.json")})
    {
        const auto Form = LoadJson165(FormFile);
        if (!TestTrue(FString::Printf(TEXT("%s loads"), FormFile), Form.IsValid()))
        {
            return false;
        }
        const FString IdleAsset = Form->GetObjectField(TEXT("clips"))->GetObjectField(TEXT("idle"))->GetStringField(TEXT("asset"));
        TestEqual(FString::Printf(TEXT("%s uses A_S61_idle_b165"), FormFile), IdleAsset, S61NewPath);
    }

    for (const TCHAR* FormFile : {TEXT("Remake/Data/Forms/form-46.json"), TEXT("Remake/Data/Forms/form-64.json")})
    {
        const auto Form = LoadJson165(FormFile);
        if (!TestTrue(FString::Printf(TEXT("%s loads"), FormFile), Form.IsValid()))
        {
            return false;
        }
        const FString IdleAsset = Form->GetObjectField(TEXT("clips"))->GetObjectField(TEXT("idle"))->GetStringField(TEXT("asset"));
        TestEqual(FString::Printf(TEXT("%s uses A_S64_idle_b165"), FormFile), IdleAsset, S64NewPath);
    }

    USkeletalMesh* S61Mesh = Cast<USkeletalMesh>(
        FSoftObjectPath(TEXT("/Game/Shared/SkeletalMesh/21dbf4983ab9/SK_S61Game_a05_v2.SK_S61Game_a05_v2")).TryLoad());
    UAnimSequence* S61New = Cast<UAnimSequence>(FSoftObjectPath(S61NewPath).TryLoad());
    UAnimSequence* S61Old = Cast<UAnimSequence>(
        FSoftObjectPath(TEXT("/Game/Shared/AnimSequence/4c432a3a536c/A_S61_idle_a05_v2.A_S61_idle_a05_v2")).TryLoad());

    USkeletalMesh* S64Mesh = Cast<USkeletalMesh>(
        FSoftObjectPath(TEXT("/Game/Shared/SkeletalMesh/9167af310f5d/SK_S64Game_a29_v2.SK_S64Game_a29_v2")).TryLoad());
    UAnimSequence* S64New = Cast<UAnimSequence>(FSoftObjectPath(S64NewPath).TryLoad());
    UAnimSequence* S64Old = Cast<UAnimSequence>(
        FSoftObjectPath(TEXT("/Game/Shared/AnimSequence/b312f178ad32/A_S64_idle_a29_v2.A_S64_idle_a29_v2")).TryLoad());

    if (!TestNotNull(TEXT("SK_S61Game_a05_v2 loads"), S61Mesh) ||
        !TestNotNull(TEXT("A_S61_idle_b165 loads"), S61New) ||
        !TestNotNull(TEXT("A_S61_idle_a05_v2 loads"), S61Old) ||
        !TestNotNull(TEXT("SK_S64Game_a29_v2 loads"), S64Mesh) ||
        !TestNotNull(TEXT("A_S64_idle_b165 loads"), S64New) ||
        !TestNotNull(TEXT("A_S64_idle_a29_v2 loads"), S64Old))
    {
        return false;
    }

    TestEqual(TEXT("S61 idle skeleton matches"), S61New->GetSkeleton(), S61Mesh->GetSkeleton());
    TestEqual(TEXT("S64 idle skeleton matches"), S64New->GetSkeleton(), S64Mesh->GetSkeleton());

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Transient world created"), World))
    {
        return false;
    }
    AActor* Holder = World->SpawnActor<AActor>();
    auto* Comp = NewObject<USkeletalMeshComponent>(Holder);
    Comp->SetAnimationMode(EAnimationMode::AnimationSingleNode);
    Comp->RegisterComponentWithWorld(World);

    auto VerifyUprightSage = [&](USkeletalMesh* Mesh, UAnimSequence* OldAnim, UAnimSequence* NewAnim, const TCHAR* Label, bool bCheckPlantedStaff)
    {
        Comp->SetSkeletalMeshAsset(Mesh);
        const float Dur = NewAnim->GetPlayLength();
        TestTrue(FString::Printf(TEXT("%s duration >= 2.5s (%.3f)"), Label, Dur), Dur >= 2.5f);

        // Sample old frame 0 for comparison
        Comp->PlayAnimation(OldAnim, true);
        Comp->SetPosition(0.f, false);
        Comp->TickAnimation(0.f, false);
        Comp->RefreshBoneTransforms();
        const FVector OldHead0 = Comp->GetBoneLocation(TEXT("head_x"), EBoneSpaces::ComponentSpace);
        const FVector OldHandR0 = Comp->GetBoneLocation(TEXT("hand_r"), EBoneSpaces::ComponentSpace);

        // Sample new animation across full loop
        Comp->PlayAnimation(NewAnim, true);
        FVector FirstHead = FVector::ZeroVector;
        FVector LastHead = FVector::ZeroVector;
        FVector FirstHandR = FVector::ZeroVector;
        FVector LastHandR = FVector::ZeroVector;
        double MaxNeckHeadFwd = -1e9;
        for (int32 I = 0; I <= 8; ++I)
        {
            const float T = Dur * (float(I) / 8.f);
            Comp->SetPosition(T, false);
            Comp->TickAnimation(0.f, false);
            Comp->RefreshBoneTransforms();
            const FVector Neck = Comp->GetBoneLocation(TEXT("neck_x"), EBoneSpaces::ComponentSpace);
            const FVector Head = Comp->GetBoneLocation(TEXT("head_x"), EBoneSpaces::ComponentSpace);
            const FVector HandR = Comp->GetBoneLocation(TEXT("hand_r"), EBoneSpaces::ComponentSpace);
            MaxNeckHeadFwd = FMath::Max(MaxNeckHeadFwd, double(Head.Y - Neck.Y));
            if (I == 0)
            {
                FirstHead = Head;
                FirstHandR = HandR;
            }
            if (I == 8)
            {
                LastHead = Head;
                LastHandR = HandR;
            }
        }
        const double HeadRetractedCm = double(OldHead0.Y - FirstHead.Y);
        TestTrue(FString::Printf(TEXT("%s turtle-neck eliminated (head_y-neck_y=%.2f <= 1.0 cm)"), Label, MaxNeckHeadFwd),
                 MaxNeckHeadFwd <= 1.0);
        TestTrue(FString::Printf(TEXT("%s head pulled upright >= 8.5 cm (delta=%.2f cm)"), Label, HeadRetractedCm),
                 HeadRetractedCm >= 8.5);
        TestTrue(FString::Printf(TEXT("%s cyclic loop closes (head=%.3f cm, hand_r=%.3f cm)"),
                                 Label, FVector::Dist(FirstHead, LastHead), FVector::Dist(FirstHandR, LastHandR)),
                 FVector::Dist(FirstHead, LastHead) < 0.25 && FVector::Dist(FirstHandR, LastHandR) < 0.25);
        if (bCheckPlantedStaff)
        {
            const double StaffDriftCm = FVector::Dist(OldHandR0, FirstHandR);
            TestTrue(FString::Printf(TEXT("%s planted vertical staff hand_r drift < 0.15 cm (%.3f cm)"), Label, StaffDriftCm),
                     StaffDriftCm < 0.15);
        }
    };

    VerifyUprightSage(S61Mesh, S61Old, S61New, TEXT("Sophia061"), true);
    VerifyUprightSage(S64Mesh, S64Old, S64New, TEXT("Shan064"), false);

    World->DestroyWorld(false);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch165Karis022OrbBeamContinuityTest,
    "DragonSwords.Batch165.Karis022OrbBeamContinuity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch165Karis022OrbBeamContinuityTest::RunTest(const FString&)
{
    const auto Form22 = LoadJson165(TEXT("Remake/Data/Forms/form-22.json"));
    if (!TestTrue(TEXT("form-22.json loads"), Form22.IsValid()))
    {
        return false;
    }

    const TArray<TSharedPtr<FJsonValue>>* BodyClock = nullptr;
    if (!TestTrue(TEXT("form-22 has attack_body_clock"),
                  Form22->TryGetArrayField(TEXT("attack_body_clock"), BodyClock) && BodyClock && BodyClock->Num() >= 100))
    {
        return false;
    }

    double PrevT = -1.0;
    double PrevClip = -1.0;
    for (const auto& Entry : *BodyClock)
    {
        const auto& Pair = Entry->AsArray();
        const double T = Pair[0]->AsNumber();
        const double C = Pair[1]->AsNumber();
        TestTrue(TEXT("attack_body_clock monotonic elapsed time"), T > PrevT);
        TestTrue(TEXT("attack_body_clock non-decreasing clip time"), C + 1e-6 >= PrevClip);
        PrevT = T;
        PrevClip = C;
    }
    TestTrue(TEXT("attack_body_clock spans >= 2.75s"), PrevT >= 2.75);
    TestEqual(TEXT("attack_root_clock is body"), Form22->GetStringField(TEXT("attack_root_clock")), FString(TEXT("body")));
    TestTrue(TEXT("attack_duration_seconds >= 2.75"), Form22->GetNumberField(TEXT("attack_duration_seconds")) >= 2.75);
    TestTrue(TEXT("cc_five_frame_joins enabled"), Form22->GetBoolField(TEXT("cc_five_frame_joins")));

    const auto Vfx = Form22->GetObjectField(TEXT("vfx"));
    const auto Controls = Vfx->GetObjectField(TEXT("controls"));
    const auto Actors = Vfx->GetArrayField(TEXT("actors"));

    TSharedPtr<FJsonObject> OrbActor;
    TSharedPtr<FJsonObject> OrbHaloActor;
    TMap<FString, TSharedPtr<FJsonObject>> BeamActors;
    for (const auto& Val : Actors)
    {
        const auto Obj = Val->AsObject();
        FString Label;
        Obj->TryGetStringField(TEXT("label"), Label);
        if (Label == TEXT("KFX_Orb")) OrbActor = Obj;
        else if (Label == TEXT("KFX_OrbHalo")) OrbHaloActor = Obj;
        else if (Label == TEXT("KFX_BeamCore") || Label == TEXT("KFX_BeamMid") || Label == TEXT("KFX_BeamOuter"))
        {
            BeamActors.Add(Label, Obj);
        }
    }

    if (!TestTrue(TEXT("KFX_Orb & KFX_OrbHalo found"), OrbActor.IsValid() && OrbHaloActor.IsValid()) ||
        !TestEqual(TEXT("All 3 KFX_Beam* layers found"), BeamActors.Num(), 3))
    {
        return false;
    }

    TestEqual(TEXT("KFX_Orb space == home"), OrbActor->GetStringField(TEXT("space")), FString(TEXT("home")));
    TestEqual(TEXT("KFX_OrbHalo space == home"), OrbHaloActor->GetStringField(TEXT("space")), FString(TEXT("home")));

    const auto OrbCtrl = Controls->GetArrayField(TEXT("Orb"));
    TestTrue(TEXT("Orb drains cleanly to 0 by f=129.0"), SampleCurve165(OrbCtrl, 129.0) <= 0.01);

    const auto OrbNT = OrbActor->GetObjectField(TEXT("tracks"))->GetObjectField(TEXT("native_transform"));
    for (const auto& Pair : BeamActors)
    {
        const auto& BA = Pair.Value;
        bool bBeamSpan = false;
        const TArray<TSharedPtr<FJsonValue>>* OriginArr = nullptr;
        TestTrue(FString::Printf(TEXT("%s has beam_span==true"), *Pair.Key),
                 BA->TryGetBoolField(TEXT("beam_span"), bBeamSpan) && bBeamSpan);
        TestTrue(FString::Printf(TEXT("%s has beam_origin[3]"), *Pair.Key),
                 BA->TryGetArrayField(TEXT("beam_origin"), OriginArr) && OriginArr && OriginArr->Num() == 3);

        const auto BNT = BA->GetObjectField(TEXT("tracks"))->GetObjectField(TEXT("native_transform"));
        for (const double TestF : {94.71, 110.0, 125.0})
        {
            const FVector OrbPos(
                SampleCurve165(OrbNT->GetArrayField(TEXT("Location.X")), TestF),
                SampleCurve165(OrbNT->GetArrayField(TEXT("Location.Y")), TestF),
                SampleCurve165(OrbNT->GetArrayField(TEXT("Location.Z")), TestF));
            const FVector BeamPos(
                SampleCurve165(BNT->GetArrayField(TEXT("Location.X")), TestF),
                SampleCurve165(BNT->GetArrayField(TEXT("Location.Y")), TestF),
                SampleCurve165(BNT->GetArrayField(TEXT("Location.Z")), TestF));
            const double GapCm = FVector::Dist(OrbPos, BeamPos);
            TestTrue(FString::Printf(TEXT("%s fused to KFX_Orb at f=%.2f (gap=%.3f cm < 0.25)"), *Pair.Key, TestF, GapCm),
                     GapCm < 0.25);

            const double BeamLenCm = SampleCurve165(BNT->GetArrayField(TEXT("Scale.X")), TestF) * 100.0;
            const double EndX = BeamPos.X + BeamLenCm;
            TestTrue(FString::Printf(TEXT("%s terminates cleanly inside enemy torso at f=%.2f (EndX=%.1f in [315,340])"),
                                     *Pair.Key, TestF, EndX),
                     EndX >= 315.0 && EndX <= 340.0);
        }
    }

    FString VfxSrc;
    const FString VfxPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Source/DragonSwords/DragonActionVfx.cpp"));
    TestTrue(TEXT("DragonActionVfx.cpp readable"), FFileHelper::LoadFileToString(VfxSrc, *VfxPath));
    TestTrue(TEXT("DragonActionVfx implements beam_span & beam_origin"),
             VfxSrc.Contains(TEXT("beam_span")) && VfxSrc.Contains(TEXT("beam_origin")));

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch165Karis022ImpactExplosionAndAssetsTest,
    "DragonSwords.Batch165.Karis022ImpactExplosionAndAssets",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch165Karis022ImpactExplosionAndAssetsTest::RunTest(const FString&)
{
    const auto Form22 = LoadJson165(TEXT("Remake/Data/Forms/form-22.json"));
    if (!TestTrue(TEXT("form-22.json loads"), Form22.IsValid()))
    {
        return false;
    }

    const auto Vfx = Form22->GetObjectField(TEXT("vfx"));
    const auto Controls = Vfx->GetObjectField(TEXT("controls"));
    for (const TCHAR* CtrlName : {
             TEXT("Blast"), TEXT("Dome"), TEXT("GRing"), TEXT("GRing2"),
             TEXT("Final"), TEXT("Sparks"), TEXT("Sparks2"), TEXT("HitShell")})
    {
        const TArray<TSharedPtr<FJsonValue>>* Curve = nullptr;
        const bool bFound = Controls->TryGetArrayField(CtrlName, Curve) && Curve != nullptr;
        const double Peak = bFound ? CurveMax165(*Curve) : 0.0;
        TestTrue(FString::Printf(TEXT("Control %s active (peak=%.2f >= 0.85)"), CtrlName, Peak), bFound && Peak >= 0.85);
    }

    const auto Overlays = Vfx->GetObjectField(TEXT("overlays"));
    const TSharedPtr<FJsonObject>* TargetOv = nullptr;
    if (TestTrue(TEXT("overlays.target present"), Overlays->TryGetObjectField(TEXT("target"), TargetOv) && TargetOv))
    {
        TestEqual(TEXT("overlays.target uses MI_Roland_HitOverlay"),
                  (*TargetOv)->GetStringField(TEXT("asset")),
                  FString(TEXT("/Game/Shared/ActionVFX/Roland023/MI_Roland_HitOverlay.MI_Roland_HitOverlay")));
    }

    const TSet<FString> RequiredActors = {
        TEXT("KFX_B165_BlastFlash"),
        TEXT("KFX_B165_Dome"),
        TEXT("KFX_B165_DomeHaze"),
        TEXT("KFX_B165_FinalFlash"),
        TEXT("KFX_B165_GroundRing1"),
        TEXT("KFX_B165_GroundRing2"),
        TEXT("KFX_B165_ImpactRing1"),
        TEXT("KFX_B165_ImpactRing2"),
        TEXT("Karis_NS_HitBlast"),
        TEXT("Karis_NS_HitLightning"),
        TEXT("Karis_NS_HitShockRing"),
        TEXT("Karis_NS_FinalBlast"),
        TEXT("Karis_NS_FinalLightning"),
        TEXT("Karis_NS_FinalShockRing"),
    };
    TSet<FString> FoundActors;
    for (const auto& Val : Vfx->GetArrayField(TEXT("actors")))
    {
        const auto Obj = Val->AsObject();
        FString Label;
        Obj->TryGetStringField(TEXT("label"), Label);
        if (RequiredActors.Contains(Label))
        {
            FoundActors.Add(Label);
            TestTrue(FString::Printf(TEXT("%s hit_only==true"), *Label), Obj->GetBoolField(TEXT("hit_only")));
            TestEqual(FString::Printf(TEXT("%s space==target"), *Label), Obj->GetStringField(TEXT("space")), FString(TEXT("target")));
        }
        FString Sys;
        if (Obj->TryGetStringField(TEXT("system"), Sys))
        {
            TestFalse(TEXT("No pink/zodiac NS_Hit_Big_Astral_NoLight in Karis Kamehameha"), Sys.Contains(TEXT("Astral")));
        }
    }
    for (const FString& Req : RequiredActors)
    {
        TestTrue(FString::Printf(TEXT("Required explosion actor %s exists"), *Req), FoundActors.Contains(Req));
    }

    TSet<FString> Deps;
    for (const auto& V : Vfx->GetArrayField(TEXT("dependencies")))
    {
        Deps.Add(V->AsString());
    }

    const TArray<FString> RequiredAssets = {
        TEXT("/Game/Shared/ActionVFX/Karis022/MI_Karis_BlastFlash.MI_Karis_BlastFlash"),
        TEXT("/Game/Shared/ActionVFX/Karis022/MI_Karis_Dome.MI_Karis_Dome"),
        TEXT("/Game/Shared/ActionVFX/Karis022/MI_Karis_DomeHaze.MI_Karis_DomeHaze"),
        TEXT("/Game/Shared/ActionVFX/Karis022/MI_Karis_GroundRing.MI_Karis_GroundRing"),
        TEXT("/Game/Shared/ActionVFX/Karis022/MI_Karis_HitStar.MI_Karis_HitStar"),
        TEXT("/Game/Shared/ActionVFX/Karis022/MI_Karis_Spark.MI_Karis_Spark"),
        TEXT("/Game/Shared/ActionVFX/Roland023/MI_Roland_HitOverlay.MI_Roland_HitOverlay"),
        TEXT("/Game/Shared/NiagaraSystem/145b2a99a608/NS_Lightning_Explosion_NoLight.NS_Lightning_Explosion_NoLight"),
        TEXT("/Game/Shared/NiagaraSystem/372e1fd1ba83/NS_Lightning_Chain_Guard_Blue_Hit_S50BlueHit.NS_Lightning_Chain_Guard_Blue_Hit_S50BlueHit"),
        TEXT("/Game/Shared/NiagaraSystem/0e8804548aca/NS_Lightning_Impact_01_NoLight_U7236.NS_Lightning_Impact_01_NoLight_U7236"),
        TEXT("/Game/Shared/NiagaraSystem/4681838e14ca/NS_FD2W_VIceRing_v01.NS_FD2W_VIceRing_v01"),
        TEXT("/Game/Shared/NiagaraSystem/14fc65467943/NS_Hit_Distortion_Once_NoLight_Off4251_U2797.NS_Hit_Distortion_Once_NoLight_Off4251_U2797"),
    };
    for (const FString& AssetPath : RequiredAssets)
    {
        TestTrue(FString::Printf(TEXT("Asset registered in vfx.dependencies: %s"), *AssetPath), Deps.Contains(AssetPath));
        UObject* Loaded = FSoftObjectPath(AssetPath).TryLoad();
        TestNotNull(FString::Printf(TEXT("Explosion asset loads: %s"), *AssetPath), Loaded);
    }

    return !HasAnyErrors();
}
#endif

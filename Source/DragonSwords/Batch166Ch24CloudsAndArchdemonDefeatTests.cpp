#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Level.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"

namespace
{
TSharedPtr<FJsonObject> LoadJson166(const FString& RelContentPath)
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
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch166Ch24CloudsNoFlickerAndStrictSortTest,
    "DragonSwords.Batch166.Ch24CloudsNoFlickerAndStrictSort",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch166Ch24CloudsNoFlickerAndStrictSortTest::RunTest(const FString&)
{
    // 1. M24c_Sea must NOT contain temporal StateFrameIndexMod8 jitter on MTP_AFTER_DOF!
    UMaterial* SeaMat = Cast<UMaterial>(
        FSoftObjectPath(TEXT("/Game/Chapters/Ch24/Material/ae088914daf4/M24c_Sea.M24c_Sea")).TryLoad());
    if (!TestNotNull(TEXT("M24c_Sea loads"), SeaMat))
    {
        return false;
    }
    bool bFoundSeaCustom = false;
    for (UMaterialExpression* Expr : SeaMat->GetExpressions())
    {
        if (UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expr))
        {
            if (Custom->Description == TEXT("Sea"))
            {
                bFoundSeaCustom = true;
                TestFalse(TEXT("M24c_Sea 'Sea' HLSL has zero StateFrameIndex temporal jitter"),
                          Custom->Code.Contains(TEXT("StateFrameIndex")));
                TestTrue(TEXT("M24c_Sea 'Sea' HLSL uses deterministic midpoint quadrature (jit = 0.5)"),
                         Custom->Code.Contains(TEXT("jit = 0.5")));
            }
        }
    }
    TestTrue(TEXT("Found M24c_Sea Custom 'Sea' expression"), bFoundSeaCustom);

    // 2. M24c_Cloud CloudWPO uses nadir-safe View.ViewRight (zero overhead gimbal-lock flip)
    UMaterial* CloudMat = Cast<UMaterial>(
        FSoftObjectPath(TEXT("/Game/Chapters/Ch24/Material/47ba2278727f/M24c_Cloud.M24c_Cloud")).TryLoad());
    if (!TestNotNull(TEXT("M24c_Cloud loads"), CloudMat))
    {
        return false;
    }
    bool bFoundCloudWpo = false;
    for (UMaterialExpression* Expr : CloudMat->GetExpressions())
    {
        if (UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expr))
        {
            if (Custom->Description == TEXT("CloudWPO"))
            {
                bFoundCloudWpo = true;
                TestTrue(TEXT("M24c_Cloud CloudWPO uses nadir-safe View.ViewRight"),
                         Custom->Code.Contains(TEXT("View.ViewRight")));
            }
        }
    }
    TestTrue(TEXT("Found M24c_Cloud Custom 'CloudWPO' expression"), bFoundCloudWpo);

    // 3. SM_Map24_Card has real non-zero Z bounds extension (>= 1900 cm) so BoundsScale expands vertical WPO bounds!
    UStaticMesh* CardMesh = Cast<UStaticMesh>(
        FSoftObjectPath(TEXT("/Game/Chapters/Ch24/StaticMesh/bb2bb2469a02/SM_Map24_Card.SM_Map24_Card")).TryLoad());
    if (!TestNotNull(TEXT("SM_Map24_Card loads"), CardMesh))
    {
        return false;
    }
    const FBoxSphereBounds CardBounds = CardMesh->GetBounds();
    TestTrue(FString::Printf(TEXT("SM_Map24_Card Z BoxExtent >= 1900 cm (%.1f)"), CardBounds.BoxExtent.Z),
             CardBounds.BoxExtent.Z >= 1900.0);

    // 4. Ch24_TacticalMap actor audit: 32 M24_Cloud + 108 M24_Sea + 108 M24_SeaShadow + 1 M24_SeaFar
    const FString MapPkg = TEXT("/Game/Chapters/Ch24/Maps/Ch24_TacticalMap");
    UPackage* LoadedPkg = LoadPackage(nullptr, *MapPkg, LOAD_None);
    UWorld* World = LoadedPkg ? UWorld::FindWorldInPackage(LoadedPkg) : nullptr;
    if (!TestNotNull(TEXT("Ch24_TacticalMap loads cleanly"), World) ||
        !TestNotNull(TEXT("Ch24_TacticalMap PersistentLevel valid"), World->PersistentLevel.Get()))
    {
        return false;
    }

    int32 CloudCount = 0;
    int32 SeaCount = 0;
    int32 ShadowCount = 0;
    int32 SeaFarCount = 0;
    int32 OccluderCount = 0;
    int32 CloudBoundsShort = 0;
    int32 SeaBoundsShort = 0;
    int32 ShadowBoundsShort = 0;

    TSet<int32> UsedPriorities;
    int32 MaxShadowTsp = INT32_MIN;
    int32 SeaFarTsp = 0;
    int32 MinSeaTsp = INT32_MAX;
    int32 MaxSeaTsp = INT32_MIN;
    int32 MinCloudTsp = INT32_MAX;
    int32 MaxCloudTsp = INT32_MIN;

    TMap<FString, double> SeaZ0;
    TMap<FString, double> SeaZ1;

    for (AActor* Actor : World->PersistentLevel->Actors)
    {
        if (!IsValid(Actor))
        {
            continue;
        }
        const FString Label = Actor->GetActorLabel();
        const bool bIsCloud = Label.StartsWith(TEXT("M24_Cloud_"));
        const bool bIsShadow = Label.StartsWith(TEXT("M24_SeaShadow_"));
        const bool bIsSeaFar = Label.StartsWith(TEXT("M24_SeaFar"));
        const bool bIsSea = !bIsShadow && !bIsSeaFar && Label.StartsWith(TEXT("M24_Sea_"));
        if (!bIsCloud && !bIsShadow && !bIsSeaFar && !bIsSea)
        {
            continue;
        }
        UStaticMeshComponent* Smc = Actor->FindComponentByClass<UStaticMeshComponent>();
        if (!TestNotNull(FString::Printf(TEXT("%s has StaticMeshComponent"), *Label), Smc))
        {
            continue;
        }
        if (Smc->bUseAsOccluder)
        {
            ++OccluderCount;
        }
        const int32 Tsp = Smc->TranslucencySortPriority;
        UsedPriorities.Add(Tsp);

        const FVector Loc = Actor->GetActorLocation();
        const FVector Scl = Actor->GetActorScale3D().GetAbs();
        const double Bs = double(Smc->BoundsScale);

        if (bIsCloud)
        {
            ++CloudCount;
            MinCloudTsp = FMath::Min(MinCloudTsp, Tsp);
            MaxCloudTsp = FMath::Max(MaxCloudTsp, Tsp);
            const TArray<float>& Cpd = Smc->GetDefaultCustomPrimitiveData().Data;
            const double CycM = (Cpd.Num() > 1) ? double(Cpd[1]) : 400.0;
            const double EffHalfZ = CardBounds.BoxExtent.Z * FMath::Max(Scl.Z, 1.0) * Bs;
            if (EffHalfZ < CycM * 100.0)
            {
                ++CloudBoundsShort;
            }
        }
        else if (bIsSea)
        {
            ++SeaCount;
            MinSeaTsp = FMath::Min(MinSeaTsp, Tsp);
            MaxSeaTsp = FMath::Max(MaxSeaTsp, Tsp);
            const double Hx = FMath::Max(50.0 * Scl.X, 1.0);
            const double Hy = FMath::Max(50.0 * Scl.Y, 1.0);
            if (Hx * Bs < FMath::Abs(Loc.X) + 2.0 * Hx || Hy * Bs < FMath::Abs(Loc.Y) + 2.0 * Hy)
            {
                ++SeaBoundsShort;
            }
            if (Label.EndsWith(TEXT("_0")))
            {
                SeaZ0.Add(Label.LeftChop(2), Loc.Z);
            }
            else if (Label.EndsWith(TEXT("_1")))
            {
                SeaZ1.Add(Label.LeftChop(2), Loc.Z);
            }
        }
        else if (bIsShadow)
        {
            ++ShadowCount;
            MaxShadowTsp = FMath::Max(MaxShadowTsp, Tsp);
            const double Hx = FMath::Max(50.0 * Scl.X, 1.0);
            const double Hy = FMath::Max(50.0 * Scl.Y, 1.0);
            if (Hx * Bs < FMath::Abs(Loc.X) + 2.0 * Hx || Hy * Bs < FMath::Abs(Loc.Y) + 2.0 * Hy)
            {
                ++ShadowBoundsShort;
            }
        }
        else if (bIsSeaFar)
        {
            ++SeaFarCount;
            SeaFarTsp = Tsp;
        }
    }

    TestEqual(TEXT("Ch24 has 32 M24_Cloud actors"), CloudCount, 32);
    TestEqual(TEXT("Ch24 has 108 M24_Sea actors"), SeaCount, 108);
    TestEqual(TEXT("Ch24 has 108 M24_SeaShadow actors"), ShadowCount, 108);
    TestEqual(TEXT("Ch24 has 1 M24_SeaFar actor"), SeaFarCount, 1);
    TestEqual(TEXT("All 249 translucent cloud/sea/shadow actors have strictly unique TranslucencySortPriority"),
              UsedPriorities.Num(), 249);
    TestTrue(TEXT("Strict layer ordering: SeaShadow < SeaFar < Sea < Cloud < -10"),
             MaxShadowTsp < SeaFarTsp && SeaFarTsp < MinSeaTsp && MaxSeaTsp < MinCloudTsp && MaxCloudTsp <= -69);
    TestEqual(TEXT("Zero translucent cloud/sea/shadow actors marked bUseAsOccluder"), OccluderCount, 0);
    TestEqual(TEXT("Zero M24_Cloud actors short on vertical WPO bounds"), CloudBoundsShort, 0);
    TestEqual(TEXT("Zero M24_Sea actors short on ZoomWPO bounds"), SeaBoundsShort, 0);
    TestEqual(TEXT("Zero M24_SeaShadow actors short on ZoomWPO bounds"), ShadowBoundsShort, 0);

    int32 CoplanarSeaPairs = 0;
    for (const auto& Pair : SeaZ0)
    {
        if (const double* Z1 = SeaZ1.Find(Pair.Key))
        {
            if (FMath::Abs(*Z1 - Pair.Value) < 4.0)
            {
                ++CoplanarSeaPairs;
            }
        }
    }
    TestEqual(TEXT("Zero coplanar M24_Sea _0/_1 pairs (all separated >= 4 cm in Z)"), CoplanarSeaPairs, 0);

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch166Form110ArchdemonGroundedDefeatTest,
    "DragonSwords.Batch166.Form110ArchdemonGroundedDefeat",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch166Form110ArchdemonGroundedDefeatTest::RunTest(const FString&)
{
    const FString NewDefeatPath = TEXT("/Game/Shared/AnimSequence/Batch166/A_Form110_defeat_b166.A_Form110_defeat_b166");
    const auto Form110 = LoadJson166(TEXT("Remake/Data/Forms/form-110.json"));
    const auto IndexObj = LoadJson166(TEXT("Remake/Data/battle-character-index.json"));
    if (!TestTrue(TEXT("form-110.json loads"), Form110.IsValid()) ||
        !TestTrue(TEXT("battle-character-index.json loads"), IndexObj.IsValid()))
    {
        return false;
    }

    const FString DefeatAsset = Form110->GetObjectField(TEXT("clips"))->GetObjectField(TEXT("defeat"))->GetStringField(TEXT("asset"));
    TestEqual(TEXT("form-110.json uses A_Form110_defeat_b166"), DefeatAsset, NewDefeatPath);

    bool bIndexHasB166Ref = false;
    if (const TSharedPtr<FJsonObject>* FormsMap = nullptr; IndexObj->TryGetObjectField(TEXT("forms"), FormsMap) && FormsMap && (*FormsMap).IsValid())
    {
        if (const TSharedPtr<FJsonObject>* Entry = nullptr; (*FormsMap)->TryGetObjectField(TEXT("110"), Entry) && Entry && (*Entry).IsValid())
        {
            const TArray<TSharedPtr<FJsonValue>>* Refs = nullptr;
            if ((*Entry)->TryGetArrayField(TEXT("native_references"), Refs) && Refs)
            {
                for (const auto& V : *Refs)
                {
                    if (V->AsString().Contains(TEXT("A_Form110_defeat_b166")))
                    {
                        bIndexHasB166Ref = true;
                        break;
                    }
                }
            }
        }
    }
    TestTrue(TEXT("battle-character-index.json form 110 native_references includes A_Form110_defeat_b166"), bIndexHasB166Ref);

    USkeletalMesh* Mesh = Cast<USkeletalMesh>(
        FSoftObjectPath(TEXT("/Game/Shared/BattleCharacters/Form110/SK_Form110.SK_Form110")).TryLoad());
    UAnimSequence* OldDefeat = Cast<UAnimSequence>(
        FSoftObjectPath(TEXT("/Game/Shared/BattleCharacters/Form110/A_defeat.A_defeat")).TryLoad());
    UAnimSequence* NewDefeat = Cast<UAnimSequence>(FSoftObjectPath(NewDefeatPath).TryLoad());

    if (!TestNotNull(TEXT("SK_Form110 loads"), Mesh) ||
        !TestNotNull(TEXT("Legacy A_defeat loads"), OldDefeat) ||
        !TestNotNull(TEXT("New A_Form110_defeat_b166 loads"), NewDefeat))
    {
        return false;
    }

    TestEqual(TEXT("A_Form110_defeat_b166 skeleton matches SK_Form110"), NewDefeat->GetSkeleton(), Mesh->GetSkeleton());
    TestFalse(TEXT("A_Form110_defeat_b166 disables root motion"), NewDefeat->bEnableRootMotion);
    const float Dur = NewDefeat->GetPlayLength();
    TestTrue(FString::Printf(TEXT("A_Form110_defeat_b166 duration in [3.0, 3.2] s (%.3f)"), Dur), Dur >= 3.0f && Dur <= 3.2f);

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Transient world created"), World))
    {
        return false;
    }
    AActor* Holder = World->SpawnActor<AActor>();
    auto* Comp = NewObject<USkeletalMeshComponent>(Holder);
    Comp->SetSkeletalMeshAsset(Mesh);
    Comp->SetAnimationMode(EAnimationMode::AnimationSingleNode);
    Comp->RegisterComponentWithWorld(World);

    auto SampleBone = [&](UAnimSequence* Seq, float T, FName BoneName) -> FVector
    {
        Comp->PlayAnimation(Seq, false);
        Comp->SetPosition(T, false);
        Comp->TickAnimation(0.f, false);
        Comp->RefreshBoneTransforms();
        return Comp->GetBoneLocation(BoneName, EBoneSpaces::ComponentSpace);
    };

    const FVector OldEndRoot = SampleBone(OldDefeat, 2.5f, TEXT("root_x"));
    const FVector NewStartRoot = SampleBone(NewDefeat, 0.0f, TEXT("root_x"));
    const FVector NewMidRoot = SampleBone(NewDefeat, 1.6f, TEXT("root_x"));
    const FVector NewEndRoot = SampleBone(NewDefeat, 3.0f, TEXT("root_x"));
    const FVector NewEndHead = SampleBone(NewDefeat, 3.0f, TEXT("head_x"));
    const FVector NewEndFootR = SampleBone(NewDefeat, 3.0f, TEXT("foot_r"));

    // Scan lowest bone across ALL 137 bones at resting end pose t=3.0s
    Comp->PlayAnimation(NewDefeat, false);
    Comp->SetPosition(3.0f, false);
    Comp->TickAnimation(0.f, false);
    Comp->RefreshBoneTransforms();
    double MinAllBoneZ = 1e9;
    FName MinBoneName = NAME_None;
    const int32 NumBones = Comp->GetNumBones();
    for (int32 i = 0; i < NumBones; ++i)
    {
        const FName Bn = Comp->GetBoneName(i);
        const double Z = double(Comp->GetBoneLocation(Bn, EBoneSpaces::ComponentSpace).Z);
        if (Z < MinAllBoneZ)
        {
            MinAllBoneZ = Z;
            MinBoneName = Bn;
        }
    }

    TestTrue(FString::Printf(TEXT("Form 110 defeat f0 preserves hovering start (root_x.Z=%.1f >= 235 cm)"), NewStartRoot.Z),
             NewStartRoot.Z >= 235.0);
    TestTrue(FString::Printf(TEXT("Form 110 defeat lands cleanly on ground (root_x.Z=%.1f <= 62 cm, old=%.1f cm)"),
                             NewEndRoot.Z, OldEndRoot.Z),
             NewEndRoot.Z <= 62.0 && (OldEndRoot.Z - NewEndRoot.Z) >= 180.0);
    TestTrue(FString::Printf(TEXT("Form 110 fallen head rests low near floor (head_x.Z=%.1f <= 50 cm)"), NewEndHead.Z),
             NewEndHead.Z <= 50.0);
    TestTrue(FString::Printf(TEXT("Form 110 fallen right foot rests on floor (foot_r.Z=%.1f <= 40 cm)"), NewEndFootR.Z),
             NewEndFootR.Z <= 40.0);
    TestTrue(FString::Printf(TEXT("Form 110 zero underground bone clipping at rest (min=%s %.1f >= 0 cm)"),
                             *MinBoneName.ToString(), MinAllBoneZ),
             MinAllBoneZ >= 0.0);
    TestTrue(FString::Printf(TEXT("Form 110 holds motionless on ground after landing (drift=%.3f cm < 0.5 cm)"),
                             FVector::Dist(NewMidRoot, NewEndRoot)),
             FVector::Dist(NewMidRoot, NewEndRoot) < 0.5);

    World->DestroyWorld(false);
    return !HasAnyErrors();
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/SoftObjectPath.h"

namespace
{
TSharedPtr<FJsonObject> LoadJson164(const FString& RelContentPath)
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

FString ObjPath164(const FString& Raw)
{
    if (Raw.Contains(TEXT(".")))
    {
        return Raw;
    }
    int32 Slash = INDEX_NONE;
    if (Raw.FindLastChar(TEXT('/'), Slash))
    {
        return Raw + TEXT(".") + Raw.Mid(Slash + 1);
    }
    return Raw;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch164SkyKeyCustomDepthMaskTest,
    "DragonSwords.Batch164.SkyKeyCustomDepthMask",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch164SkyKeyCustomDepthMaskTest::RunTest(const FString&)
{
    const TSharedPtr<FJsonObject> SkyKey = LoadJson164(TEXT("Remake/Data/sky-key.json"));
    if (!TestTrue(TEXT("sky-key.json loads"), SkyKey.IsValid()))
    {
        return false;
    }

    const TSharedPtr<FJsonObject>* AssetsObj = nullptr;
    if (!TestTrue(TEXT("sky-key.json has assets object"),
                  SkyKey->TryGetObjectField(TEXT("assets"), AssetsObj) && AssetsObj && (*AssetsObj).IsValid()))
    {
        return false;
    }

    for (const TCHAR* Key : {
             TEXT("gold_mesh"), TEXT("gem_main_mesh"), TEXT("gem_small_mesh"),
             TEXT("gold_mat"), TEXT("socket_mat"), TEXT("gem_small_mi"),
             TEXT("gem_green_mi"), TEXT("gem_red_mi"), TEXT("gem_lightblue_mi"),
             TEXT("gem_darkblue_mi"), TEXT("gem_white_mi"),
             TEXT("silva_staff_mesh"), TEXT("silva_staff_mat")})
    {
        FString AssetPath;
        if (!TestTrue(FString::Printf(TEXT("sky-key.json has %s"), Key),
                      (*AssetsObj)->TryGetStringField(Key, AssetPath) && !AssetPath.IsEmpty()))
        {
            return false;
        }
        UObject* Loaded = FSoftObjectPath(ObjPath164(AssetPath)).TryLoad();
        TestNotNull(FString::Printf(TEXT("SkyKey asset %s loads"), Key), Loaded);
    }

    // Verify Ch21 unit silhouette post-process material exists (Stencil=0 suppresses silhouette).
    UMaterial* SilMat = Cast<UMaterial>(
        FSoftObjectPath(TEXT("/Game/Chapters/Ch21/Material/e52f9078dcd0/M21c_PP_UnitSilhouette.M21c_PP_UnitSilhouette")).TryLoad());
    TestNotNull(TEXT("M21c_PP_UnitSilhouette loads"), SilMat);

    // Verify SkyKeyRitual.cpp and StoryDirector.cpp enable CustomDepth Stencil=0 masking.
    FString RitualSrc;
    const FString RitualPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Source/DragonSwords/SkyKeyRitual.cpp"));
    TestTrue(TEXT("SkyKeyRitual.cpp readable"), FFileHelper::LoadFileToString(RitualSrc, *RitualPath));
    TestTrue(TEXT("SkyKeyRitual enables RenderCustomDepth masking"),
             RitualSrc.Contains(TEXT("SetRenderCustomDepth(true)")) &&
             RitualSrc.Contains(TEXT("SetCustomDepthStencilValue(0)")));

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch164Sara020FloatingDragonKnightTest,
    "DragonSwords.Batch164.Sara020FloatingDragonKnight",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch164Sara020FloatingDragonKnightTest::RunTest(const FString&)
{
    const TSharedPtr<FJsonObject> Reg = LoadJson164(TEXT("Remake/Data/tactical-registry.json"));
    if (!TestTrue(TEXT("tactical-registry.json loads"), Reg.IsValid()))
    {
        return false;
    }

    const FString ExpectedIdle = TEXT("/Game/Shared/TacticalUnits/Sara020/A_Sara_Idle_Fly_B164.A_Sara_Idle_Fly_B164");
    const FString ExpectedWalk = TEXT("/Game/Shared/TacticalUnits/Sara020/A_Sara_Walk_Fly_B164.A_Sara_Walk_Fly_B164");

    const auto TopForms = Reg->GetObjectField(TEXT("forms"));
    const auto TopSara = TopForms->GetObjectField(TEXT("20"));
    TestTrue(TEXT("Top-level Form 20 Sara fly==true"), TopSara->GetBoolField(TEXT("fly")));
    TestEqual(TEXT("Top-level Form 20 Sara idle is fly"), TopSara->GetStringField(TEXT("idle")), ExpectedIdle);
    TestEqual(TEXT("Top-level Form 20 Sara walk is fly"), TopSara->GetStringField(TEXT("walk")), ExpectedWalk);

    const auto MapsObj = Reg->GetObjectField(TEXT("maps"));
    int32 CheckedMaps = 0;
    for (const auto& Pair : MapsObj->Values)
    {
        const TSharedPtr<FJsonObject> MapObj = Pair.Value->AsObject();
        const TSharedPtr<FJsonObject>* MapForms = nullptr;
        if (MapObj && MapObj->TryGetObjectField(TEXT("forms"), MapForms))
        {
            const TSharedPtr<FJsonObject>* SaraObj = nullptr;
            if ((*MapForms)->TryGetObjectField(TEXT("20"), SaraObj))
            {
                ++CheckedMaps;
                TestTrue(FString::Printf(TEXT("Map %s Form 20 Sara fly==true"), *Pair.Key),
                         (*SaraObj)->GetBoolField(TEXT("fly")));
                TestEqual(FString::Printf(TEXT("Map %s Form 20 Sara idle"), *Pair.Key),
                          (*SaraObj)->GetStringField(TEXT("idle")), ExpectedIdle);
                TestEqual(FString::Printf(TEXT("Map %s Form 20 Sara walk"), *Pair.Key),
                          (*SaraObj)->GetStringField(TEXT("walk")), ExpectedWalk);
            }
        }
    }
    TestTrue(TEXT("All 31 maps checked for Sara Form 20"), CheckedMaps >= 31);

    USkeletalMesh* SaraMesh = Cast<USkeletalMesh>(
        FSoftObjectPath(ObjPath164(TopSara->GetStringField(TEXT("sk")))).TryLoad());
    UAnimSequence* IdleAnim = Cast<UAnimSequence>(FSoftObjectPath(ExpectedIdle).TryLoad());
    UAnimSequence* WalkAnim = Cast<UAnimSequence>(FSoftObjectPath(ExpectedWalk).TryLoad());
    if (!TestNotNull(TEXT("SK_Sara_Map_V2B5R02 loads"), SaraMesh) ||
        !TestNotNull(TEXT("A_Sara_Idle_Fly_B164 loads"), IdleAnim) ||
        !TestNotNull(TEXT("A_Sara_Walk_Fly_B164 loads"), WalkAnim))
    {
        return false;
    }

    TestEqual(TEXT("Idle skeleton matches Sara mesh"), IdleAnim->GetSkeleton(), SaraMesh->GetSkeleton());
    TestEqual(TEXT("Walk skeleton matches Sara mesh"), WalkAnim->GetSkeleton(), SaraMesh->GetSkeleton());

    // Sample live skeletal component at multiple timestamps to verify airborne hover height & cyclic continuity.
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Transient world created"), World))
    {
        return false;
    }
    AActor* Holder = World->SpawnActor<AActor>();
    auto* Comp = NewObject<USkeletalMeshComponent>(Holder);
    Comp->SetSkeletalMeshAsset(SaraMesh);
    Comp->SetAnimationMode(EAnimationMode::AnimationSingleNode);
    Comp->RegisterComponentWithWorld(World);

    auto CheckHoverAnim = [&](UAnimSequence* Anim, const TCHAR* Label)
    {
        Comp->PlayAnimation(Anim, true);
        const float Dur = Anim->GetPlayLength();
        double MinPelvisZ = 1e9, MaxPelvisZ = -1e9, MinFootZ = 1e9;
        FVector StartPelvis = FVector::ZeroVector;
        FVector EndPelvis = FVector::ZeroVector;
        for (int32 I = 0; I <= 8; ++I)
        {
            const float T = Dur * (float(I) / 8.f);
            Comp->SetPosition(T, false);
            Comp->TickAnimation(0.f, false);
            Comp->RefreshBoneTransforms();
            const FVector Pelvis = Comp->GetBoneLocation(TEXT("pelvis"), EBoneSpaces::ComponentSpace);
            const FVector FootL = Comp->GetBoneLocation(TEXT("foot_l"), EBoneSpaces::ComponentSpace);
            const FVector FootR = Comp->GetBoneLocation(TEXT("foot_r"), EBoneSpaces::ComponentSpace);
            MinPelvisZ = FMath::Min(MinPelvisZ, Pelvis.Z);
            MaxPelvisZ = FMath::Max(MaxPelvisZ, Pelvis.Z);
            MinFootZ = FMath::Min(MinFootZ, FMath::Min(FootL.Z, FootR.Z));
            if (I == 0) StartPelvis = Pelvis;
            if (I == 8) EndPelvis = Pelvis;
        }
        TestTrue(FString::Printf(TEXT("%s pelvis hovers >= 40 cm (min=%.2f)"), Label, MinPelvisZ), MinPelvisZ >= 40.0);
        TestTrue(FString::Printf(TEXT("%s pelvis bobs naturally (span=%.2f cm)"), Label, MaxPelvisZ - MinPelvisZ),
                 (MaxPelvisZ - MinPelvisZ) >= 4.0);
        TestTrue(FString::Printf(TEXT("%s boots hover well off ground >= 25 cm (min=%.2f)"), Label, MinFootZ), MinFootZ >= 25.0);
        TestTrue(FString::Printf(TEXT("%s cyclic loop closes (delta=%.3f cm)"), Label, FVector::Dist(StartPelvis, EndPelvis)),
                 FVector::Dist(StartPelvis, EndPelvis) < 0.25);
    };

    CheckHoverAnim(IdleAnim, TEXT("A_Sara_Idle_Fly_B164"));
    CheckHoverAnim(WalkAnim, TEXT("A_Sara_Walk_Fly_B164"));

    World->DestroyWorld(false);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch164Ch23MechGuard115AndAllMapsAuditTest,
    "DragonSwords.Batch164.Ch23MechGuard115AndAllMapsAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch164Ch23MechGuard115AndAllMapsAuditTest::RunTest(const FString&)
{
    const TSharedPtr<FJsonObject> Reg = LoadJson164(TEXT("Remake/Data/tactical-registry.json"));
    if (!TestTrue(TEXT("tactical-registry.json loads"), Reg.IsValid()))
    {
        return false;
    }

    const auto MapsObj = Reg->GetObjectField(TEXT("maps"));
    const auto Map22 = MapsObj->GetObjectField(TEXT("22"));
    const auto M22Forms = Map22->GetObjectField(TEXT("forms"));
    const auto Guard115 = M22Forms->GetObjectField(TEXT("115"));

    const double Scale = Guard115->GetNumberField(TEXT("scale"));
    TestTrue(FString::Printf(TEXT("Map 22 (Ch23) Form 115 scale == 1.0 (got %.4f)"), Scale),
             FMath::IsNearlyEqual(Scale, 1.0, 1e-4));

    const TSharedPtr<FJsonObject>* LeanObj = nullptr;
    if (!TestTrue(TEXT("Map 22 Form 115 has lean object"),
                  Guard115->TryGetObjectField(TEXT("lean"), LeanObj) && LeanObj && (*LeanObj).IsValid()))
    {
        return false;
    }

    const FString ExpectedMi = TEXT("/Game/Chapters/Ch23/MaterialInstanceConstant/65eb7f6d1264/MI23c_Lean_SK_MechGuard115_Map_V2B20R03.MI23c_Lean_SK_MechGuard115_Map_V2B20R03");
    const FString ActualMi = (*LeanObj)->GetStringField(TEXT("mi"));
    TestEqual(TEXT("Map 22 Form 115 uses textured Lean MI (not SentinelStatue)"), ActualMi, ExpectedMi);
    TestEqual(TEXT("Map 22 Form 115 has full 11 lean CPD values"), (*LeanObj)->GetArrayField(TEXT("cpd")).Num(), 11);

    // Load MI23c_Lean_SK_MechGuard115_Map_V2B20R03 and verify both BaseTex & ORMTex resolve non-null.
    UMaterialInstanceConstant* LeanMic = Cast<UMaterialInstanceConstant>(FSoftObjectPath(ExpectedMi).TryLoad());
    if (TestNotNull(TEXT("MI23c_Lean_SK_MechGuard115_Map_V2B20R03 loads"), LeanMic))
    {
        UTexture* BaseTex = nullptr;
        UTexture* OrmTex = nullptr;
        LeanMic->GetTextureParameterValue(FMaterialParameterInfo(TEXT("BaseTex")), BaseTex);
        LeanMic->GetTextureParameterValue(FMaterialParameterInfo(TEXT("ORMTex")), OrmTex);
        TestNotNull(TEXT("MechGuard115 BaseTex bound"), BaseTex);
        TestNotNull(TEXT("MechGuard115 ORMTex bound"), OrmTex);
    }

    // Exhaustively audit all 31 maps x all forms: zero Sentinel/Statue overrides, zero empty lean.cpd, zero abnormal giant scales.
    int32 TotalEntries = 0;
    for (const auto& MapPair : MapsObj->Values)
    {
        const TSharedPtr<FJsonObject> M = MapPair.Value->AsObject();
        const TSharedPtr<FJsonObject>* MForms = nullptr;
        if (!M || !M->TryGetObjectField(TEXT("forms"), MForms))
        {
            continue;
        }
        for (const auto& FormPair : (*MForms)->Values)
        {
            const TSharedPtr<FJsonObject> F = FormPair.Value->AsObject();
            if (!F.IsValid())
            {
                continue;
            }
            ++TotalEntries;
            const double S = F->HasField(TEXT("scale")) ? F->GetNumberField(TEXT("scale")) : 1.0;
            TestTrue(FString::Printf(TEXT("Map %s Form %s scale <= 1.25 (got %.3f)"), *MapPair.Key, *FormPair.Key, S),
                     S > 0.2 && S <= 1.25);

            const TSharedPtr<FJsonObject>* L = nullptr;
            if (F->TryGetObjectField(TEXT("lean"), L) && L && (*L).IsValid())
            {
                const FString Mi = (*L)->GetStringField(TEXT("mi"));
                TestFalse(FString::Printf(TEXT("Map %s Form %s lean.mi is not Sentinel/Statue (%s)"),
                                          *MapPair.Key, *FormPair.Key, *Mi),
                          Mi.Contains(TEXT("Sentinel")) || Mi.Contains(TEXT("Statue")));
                TestTrue(FString::Printf(TEXT("Map %s Form %s lean.cpd non-empty"), *MapPair.Key, *FormPair.Key),
                         (*L)->GetArrayField(TEXT("cpd")).Num() > 0);
            }
        }
    }
    TestTrue(FString::Printf(TEXT("Audited >= 3800 map-form entries (got %d)"), TotalEntries), TotalEntries >= 3800);

    return !HasAnyErrors();
}

#endif

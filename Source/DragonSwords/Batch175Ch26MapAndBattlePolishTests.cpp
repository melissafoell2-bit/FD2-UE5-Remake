#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/ReflectionCaptureComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Level.h"
#include "Engine/PointLight.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/RectLight.h"
#include "Engine/SkyLight.h"
#include "Engine/SphereReflectionCapture.h"
#include "Engine/World.h"
#include "LevelSequence.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "MovieScene.h"
#include "MovieSceneBinding.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch175Ch26MapAndBattlePolishTest,
    "DragonSwords.Batch175.Ch26MapAndBattlePolish",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch175Ch26MapAndBattlePolishTest::RunTest(const FString&)
{
    // -------------------------------------------------------------------------
    // 1. Tactical Map Material Contracts (Grating, Towers, Steam Turbines, Lava)
    // -------------------------------------------------------------------------
    UMaterial* MDeck = LoadObject<UMaterial>(nullptr, TEXT("/Game/Chapters/Ch26/Material/f346cae71a42/M26c_Deck.M26c_Deck"));
    if (!TestNotNull(TEXT("M26c_Deck loads"), MDeck))
    {
        return false;
    }
    TestEqual(TEXT("M26c_Deck uses true cutout BLEND_Masked"), (int32)MDeck->GetBlendMode(), (int32)BLEND_Masked);
    TestTrue(TEXT("M26c_Deck is TwoSided"), MDeck->IsTwoSided());
    {
        float HoleW = 0.0f, GlowI = 99.0f, RoughMul = 99.0f;
        MDeck->GetScalarParameterValue(FMaterialParameterInfo(TEXT("HoleW")), HoleW);
        MDeck->GetScalarParameterValue(FMaterialParameterInfo(TEXT("GlowI")), GlowI);
        MDeck->GetScalarParameterValue(FMaterialParameterInfo(TEXT("RoughMul")), RoughMul);
        TestTrue(FString::Printf(TEXT("M26c_Deck slender wire grating HoleW>=0.70 (got %.2f)"), HoleW), HoleW >= 0.70f);
        TestTrue(FString::Printf(TEXT("M26c_Deck removes fake opaque hole glow GlowI<=0.12 (got %.2f)"), GlowI), GlowI <= 0.12f);
        TestTrue(FString::Printf(TEXT("M26c_Deck metallic wire RoughMul<=0.35 (got %.2f)"), RoughMul), RoughMul > 0.05f && RoughMul <= 0.35f);
    }

    auto CheckMI = [&](const TCHAR* Path, const TCHAR* Name, float MaxRough, bool bRequireNormal, const TCHAR* RejectTexSubstr)
    {
        UMaterialInstanceConstant* MI = LoadObject<UMaterialInstanceConstant>(nullptr, Path);
        if (!TestNotNull(FString::Printf(TEXT("%s loads"), Name), MI))
        {
            return;
        }
        float RoughMul = 99.0f;
        MI->GetScalarParameterValue(FMaterialParameterInfo(TEXT("RoughMul")), RoughMul);
        TestTrue(FString::Printf(TEXT("%s calibrated metallic RoughMul<=%.2f (got %.2f)"), Name, MaxRough, RoughMul),
            RoughMul > 0.05f && RoughMul <= MaxRough);
        if (bRequireNormal)
        {
            UTexture* Norm = nullptr;
            MI->GetTextureParameterValue(FMaterialParameterInfo(TEXT("NormalTex")), Norm);
            TestNotNull(FString::Printf(TEXT("%s binds NormalTex"), Name), Norm);
        }
        if (RejectTexSubstr)
        {
            UTexture* Base = nullptr;
            if (!MI->GetTextureParameterValue(FMaterialParameterInfo(TEXT("T_B")), Base))
            {
                MI->GetTextureParameterValue(FMaterialParameterInfo(TEXT("BaseTex")), Base);
            }
            if (TestNotNull(FString::Printf(TEXT("%s binds Base texture"), Name), Base))
            {
                TestFalse(FString::Printf(TEXT("%s does not use matte %s (%s)"), Name, RejectTexSubstr, *Base->GetName()),
                    Base->GetName().Contains(RejectTexSubstr));
            }
        }
    };

    CheckMI(TEXT("/Game/Chapters/Ch26/MaterialInstanceConstant/46595b541bb8/MI26c_SteelDark.MI26c_SteelDark"), TEXT("MI26c_SteelDark"), 0.35f, true, nullptr);
    CheckMI(TEXT("/Game/Chapters/Ch26/MaterialInstanceConstant/3f0cdd772ea0/MI26c_WSL.MI26c_WSL"), TEXT("MI26c_WSL"), 0.30f, true, TEXT("WSL_MetalC"));
    CheckMI(TEXT("/Game/Chapters/Ch26/MaterialInstanceConstant/0ba51da61ef0/MI26c_Crown.MI26c_Crown"), TEXT("MI26c_Crown"), 0.30f, true, TEXT("WSL_MetalC"));
    CheckMI(TEXT("/Game/Shared/MaterialInstanceConstant/477b8321965d/MI26_SteelWSL.MI26_SteelWSL"), TEXT("MI26_SteelWSL"), 0.30f, true, TEXT("WSL_MetalC"));
    CheckMI(TEXT("/Game/Chapters/Ch26/MaterialInstanceConstant/MI26_TurbineCrown_Bronze.MI26_TurbineCrown_Bronze"), TEXT("MI26_TurbineCrown_Bronze"), 0.28f, true, TEXT("WSL_MetalC"));

    // -------------------------------------------------------------------------
    // 2. Ch26_TacticalMap Actors (Reflections, Deck Shadows, Exit Blowout Fix)
    // -------------------------------------------------------------------------
    UPackage* MapPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch26/Maps/Ch26_TacticalMap"), LOAD_None);
    if (!TestNotNull(TEXT("Ch26_TacticalMap loads"), MapPkg))
    {
        return false;
    }
    UWorld* MapWorld = FindObject<UWorld>(MapPkg, TEXT("Ch26_TacticalMap"));
    if (!TestNotNull(TEXT("Ch26_TacticalMap UWorld valid"), MapWorld) || !TestNotNull(TEXT("Map PersistentLevel valid"), MapWorld->PersistentLevel.Get()))
    {
        return false;
    }
    int32 MapRefls = 0;
    bool bDeckNoShadow = false;
    bool bLampExitTamed = false;
    for (AActor* Actor : MapWorld->PersistentLevel->Actors)
    {
        if (!Actor) continue;
        const FString Lbl = Actor->GetActorLabel();
        if (Lbl == TEXT("M26_Deck"))
        {
            if (UStaticMeshComponent* SMC = Actor->FindComponentByClass<UStaticMeshComponent>())
            {
                bDeckNoShadow = !SMC->CastShadow;
            }
        }
        else if (Lbl == TEXT("M26_LampExit"))
        {
            if (APointLight* PL = Cast<APointLight>(Actor))
            {
                bLampExitTamed = PL->GetLightComponent() && PL->GetLightComponent()->Intensity <= 8.0f;
            }
        }
        else if (ASphereReflectionCapture* RC = Cast<ASphereReflectionCapture>(Actor))
        {
            if (UReflectionCaptureComponent* Comp = RC->GetCaptureComponent())
            {
                if (Comp->ReflectionSourceType == EReflectionSourceType::SpecifiedCubemap && Comp->Cubemap != nullptr)
                {
                    ++MapRefls;
                }
            }
        }
    }
    TestTrue(TEXT("M26_Deck CastShadow disabled so under-beams stay crisp"), bDeckNoShadow);
    TestTrue(TEXT("M26_LampExit blowout tamed <=8.0"), bLampExitTamed);
    TestTrue(FString::Printf(TEXT("Ch26_TacticalMap has >=6 SpecifiedCubemap SphereReflectionCaptures (got %d)"), MapRefls), MapRefls >= 6);

    // -------------------------------------------------------------------------
    // 3. battle-environments.json Chapter 26 Formation Alignment (Span ~700cm)
    // -------------------------------------------------------------------------
    const FString EnvPath = FPaths::ProjectContentDir() / TEXT("Remake/Data/battle-environments.json");
    FString EnvJson;
    if (!TestTrue(TEXT("Read battle-environments.json"), FFileHelper::LoadFileToString(EnvJson, *EnvPath)))
    {
        return false;
    }
    TSharedPtr<FJsonObject> EnvRoot;
    if (!TestTrue(TEXT("Parse battle-environments.json"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(EnvJson), EnvRoot)) || !EnvRoot.IsValid())
    {
        return false;
    }
    const TSharedPtr<FJsonObject> Ch26 = EnvRoot->GetObjectField(TEXT("chapters"))->GetObjectField(TEXT("26"));
    auto VerifyFormation = [&](const TArray<TSharedPtr<FJsonValue>>& Arr, const TCHAR* Context)
    {
        TestEqual(FString::Printf(TEXT("%s has 2 formation anchors"), Context), Arr.Num(), 2);
        if (Arr.Num() == 2)
        {
            auto ReadLoc = [](const TSharedPtr<FJsonObject>& O)
            {
                const auto& L = O->GetArrayField(TEXT("location"));
                return FVector(L[0]->AsNumber(), L[1]->AsNumber(), L[2]->AsNumber());
            };
            const FVector P0 = ReadLoc(Arr[0]->AsObject());
            const FVector P1 = ReadLoc(Arr[1]->AsObject());
            const double Span = FVector::Dist2D(P0, P1);
            TestTrue(FString::Printf(TEXT("%s fighter span aligned to Ch06-Ch25 (670..730cm, got %.1f)"), Context, Span),
                Span >= 670.0 && Span <= 730.0);
        }
    };
    VerifyFormation(Ch26->GetArrayField(TEXT("formation")), TEXT("Ch26 top-level"));
    const auto VariantObj = Ch26->GetObjectField(TEXT("variant_data"))->GetObjectField(TEXT("/Game/Chapters/Ch26/Battle/Maps/Ch26_Corridor"));
    VerifyFormation(VariantObj->GetArrayField(TEXT("formation")), TEXT("Ch26 variant_data"));

    // -------------------------------------------------------------------------
    // 4. Ch26_Corridor Battle Scene (0 DirLights, Zero-Overexposure Rig, 14 Bronze Crowns, 4 Refls)
    // -------------------------------------------------------------------------
    UPackage* BatPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch26/Battle/Maps/Ch26_Corridor"), LOAD_None);
    if (!TestNotNull(TEXT("Ch26_Corridor loads"), BatPkg))
    {
        return false;
    }
    UWorld* BatWorld = FindObject<UWorld>(BatPkg, TEXT("Ch26_Corridor"));
    if (!TestNotNull(TEXT("Ch26_Corridor UWorld valid"), BatWorld) || !TestNotNull(TEXT("Battle PersistentLevel valid"), BatWorld->PersistentLevel.Get()))
    {
        return false;
    }

    int32 BatDirLights = 0;
    int32 BatRefls = 0;
    int32 BronzeCrowns = 0;
    float CharRigTotalIntensity = 0.0f;
    int32 CharRigCount = 0;
    bool bPpvProtected = false;
    const TSet<FString> CharLightLabels = {
        TEXT("KEY_Fighters"), TEXT("FILL_Fighters"), TEXT("TOP_Fighters"), TEXT("RIM_Saul"), TEXT("RIM_Enemy")
    };

    for (AActor* Actor : BatWorld->PersistentLevel->Actors)
    {
        if (!Actor) continue;
        const FString Lbl = Actor->GetActorLabel();
        if (Cast<ADirectionalLight>(Actor))
        {
            ++BatDirLights;
        }
        else if (ARectLight* RL = Cast<ARectLight>(Actor))
        {
            if (CharLightLabels.Contains(Lbl) && RL->GetLightComponent())
            {
                ++CharRigCount;
                CharRigTotalIntensity += RL->GetLightComponent()->Intensity;
                TestTrue(FString::Printf(TEXT("%s isolated strictly to Channel 1"), *Lbl),
                    !RL->GetLightComponent()->LightingChannels.bChannel0 && RL->GetLightComponent()->LightingChannels.bChannel1);
            }
        }
        else if (ASphereReflectionCapture* RC = Cast<ASphereReflectionCapture>(Actor))
        {
            if (UReflectionCaptureComponent* Comp = RC->GetCaptureComponent())
            {
                if (Comp->ReflectionSourceType == EReflectionSourceType::SpecifiedCubemap && Comp->Cubemap != nullptr)
                {
                    ++BatRefls;
                }
            }
        }
        else if (APostProcessVolume* Ppv = Cast<APostProcessVolume>(Actor))
        {
            const FPostProcessSettings& S = Ppv->Settings;
            if (S.bOverride_BloomThreshold && S.BloomThreshold >= 1.0f && S.bOverride_ToneCurveAmount && S.ToneCurveAmount >= 0.45f)
            {
                bPpvProtected = true;
            }
        }
        else if (Lbl.StartsWith(TEXT("MC_Turbine_")) && Lbl.EndsWith(TEXT("_Crown")))
        {
            if (UStaticMeshComponent* SMC = Actor->FindComponentByClass<UStaticMeshComponent>())
            {
                UMaterialInterface* Mat = SMC->GetMaterial(0);
                if (Mat && Mat->GetName() == TEXT("MI26_TurbineCrown_Bronze"))
                {
                    ++BronzeCrowns;
                }
            }
        }
    }

    TestEqual(TEXT("Ch26_Corridor preserves 0 DirectionalLights (hard cave-fallback invariant)"), BatDirLights, 0);
    TestEqual(TEXT("Ch26_Corridor has all 5 Channel-1 character lights"), CharRigCount, 5);
    TestTrue(FString::Printf(TEXT("Ch26_Corridor Channel-1 total intensity calibrated <=400 (was 775, got %.1f)"), CharRigTotalIntensity),
        CharRigTotalIntensity > 100.0f && CharRigTotalIntensity <= 400.0f);
    TestTrue(TEXT("Ch26_Corridor PPV bloom_threshold>=1.0 & ACES tone_curve>=0.45"), bPpvProtected);
    TestEqual(TEXT("All 14 Ch26_Corridor turbine crowns use MI26_TurbineCrown_Bronze"), BronzeCrowns, 14);
    TestTrue(FString::Printf(TEXT("Ch26_Corridor has >=4 SpecifiedCubemap SphereReflectionCaptures (got %d)"), BatRefls), BatRefls >= 4);

    // Confirm SEQ_Ch26 keeps all 14 spinning turbine crown bindings intact
    ULevelSequence* Seq26 = LoadObject<ULevelSequence>(nullptr, TEXT("/Game/Shared/LevelSequence/d2e9501599a5/SEQ_Ch26.SEQ_Ch26"));
    if (TestNotNull(TEXT("SEQ_Ch26 loads"), Seq26) && TestNotNull(TEXT("SEQ_Ch26 MovieScene valid"), Seq26->GetMovieScene()))
    {
        UMovieScene* MS = Seq26->GetMovieScene();
        int32 CrownTracks = 0;
        for (const FMovieSceneBinding& B : MS->GetBindings())
        {
            const FMovieScenePossessable* Poss = MS->FindPossessable(B.GetObjectGuid());
            const FString BName = Poss ? Poss->GetName() : FString();
            if (BName.Contains(TEXT("MC_Turbine_")) && BName.EndsWith(TEXT("_Crown")) && B.GetTracks().Num() > 0)
            {
                ++CrownTracks;
            }
        }
        TestEqual(TEXT("SEQ_Ch26 retains all 14 animated turbine crown tracks"), CrownTracks, 14);
    }

    AddInfo(FString::Printf(
        TEXT("[Batch175] MapRefls=%d BatDir=%d CharRig=%.1f(%d) BronzeCrowns=%d BatRefls=%d"),
        MapRefls, BatDirLights, CharRigTotalIntensity, CharRigCount, BronzeCrowns, BatRefls));
    return true;
}
#endif

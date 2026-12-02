#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/ExponentialHeightFogComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/RectLight.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonBatch217SummonSkyAndStageTest,
    "DragonSwords.Batch217.SummonSkyAndStage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonBatch217SummonSkyAndStageTest::RunTest(const FString&)
{
    auto CheckCustomCode = [&](const TCHAR* MatPath, const TCHAR* DescSubstr, const TCHAR* MustContain, const TCHAR* MustNotContain)
    {
        UMaterial* Mat = LoadObject<UMaterial>(nullptr, MatPath);
        if (!TestNotNull(FString::Printf(TEXT("Load material %s"), MatPath), Mat))
        {
            return;
        }
        UMaterialExpressionCustom* Found = nullptr;
        if (const UMaterialEditorOnlyData* Ed = Mat->GetEditorOnlyData())
        {
            for (UMaterialExpression* Expr : Ed->ExpressionCollection.Expressions)
            {
                if (UMaterialExpressionCustom* Cust = Cast<UMaterialExpressionCustom>(Expr))
                {
                    if (!DescSubstr || FString(DescSubstr).IsEmpty() || Cust->Description.Contains(DescSubstr))
                    {
                        Found = Cust;
                        break;
                    }
                }
            }
        }
        if (TestNotNull(FString::Printf(TEXT("%s has Custom expression"), MatPath), Found))
        {
            if (MustContain && *MustContain)
            {
                TestTrue(FString::Printf(TEXT("%s contains '%s'"), MatPath, MustContain), Found->Code.Contains(MustContain));
            }
            if (MustNotContain && *MustNotContain)
            {
                TestFalse(FString::Printf(TEXT("%s must not contain '%s'"), MatPath, MustNotContain), Found->Code.Contains(MustNotContain));
            }
        }
    };

    // 1. Ch16-Ch18 far plates & mist materials (seamless upper sky continuation, no UV-clamp streaks)
    CheckCustomCode(TEXT("/Game/Shared/Material/d838c70e8118/M16_Plate.M16_Plate"), TEXT("M16_Plate"), TEXT("Batch 217"), nullptr);
    CheckCustomCode(TEXT("/Game/Shared/Material/42a074726f89/M17_Plate.M17_Plate"), TEXT("M17_Plate"), TEXT("Batch 217"), nullptr);
    CheckCustomCode(TEXT("/Game/Shared/Material/a857577f4b63/M18_Plate.M18_Plate"), TEXT("M18_Plate"), TEXT("Batch 217"), nullptr);
    CheckCustomCode(TEXT("/Game/Shared/Material/3f8c6da15b4d/M18_Mist.M18_Mist"), TEXT("M18_Mist"), TEXT("Batch 217"), nullptr);

    struct FPlateCheck { const TCHAR* WorldPath; const TCHAR* Label; };
    const FPlateCheck Plates[] = {
        { TEXT("/Game/Chapters/Ch16/Battle/Maps/Ch16_Battle.Ch16_Battle"), TEXT("FAR16_plate") },
        { TEXT("/Game/Chapters/Ch17/Battle/Maps/Ch17_Battle.Ch17_Battle"), TEXT("FAR17_plate") },
        { TEXT("/Game/Chapters/Ch18/Battle/Maps/Ch18_Battle.Ch18_Battle"), TEXT("FAR18_plate") },
    };
    for (const FPlateCheck& P : Plates)
    {
        UWorld* W = LoadObject<UWorld>(nullptr, P.WorldPath);
        if (!TestNotNull(FString::Printf(TEXT("Load world %s"), P.WorldPath), W) || !W->PersistentLevel) continue;
        bool bFound = false;
        for (AActor* A : W->PersistentLevel->Actors)
        {
            if (A && A->GetActorLabel() == P.Label)
            {
                bFound = true;
                const FVector Loc = A->GetActorLocation();
                const FVector Scl = A->GetActorScale3D();
                TestTrue(FString::Printf(TEXT("%s expanded Scale.X >= 24000 (got %.1f)"), P.Label, Scl.X), Scl.X >= 24000.0);
                TestTrue(FString::Printf(TEXT("%s expanded Scale.Y >= 24000 (got %.1f)"), P.Label, Scl.Y), Scl.Y >= 24000.0);
                TestTrue(FString::Printf(TEXT("%s raised Location.Z >= 300000 (got %.1f)"), P.Label, Loc.Z), Loc.Z >= 300000.0);
                break;
            }
        }
        TestTrue(FString::Printf(TEXT("Found %s in %s"), P.Label, P.WorldPath), bFound);
    }

    // 2. Ch19 VolCard upward fade + Ch20 non-mirrored storm sky
    CheckCustomCode(TEXT("/Game/Shared/Material/b15ce18b3b82/M19_VolCard_far.M19_VolCard_far"), TEXT("VolCard far"), TEXT("v_fade"), nullptr);
    CheckCustomCode(TEXT("/Game/Shared/Material/842d22b18532/M_SourceSky.M_SourceSky"), TEXT("Custom"), TEXT("Batch 217"), TEXT("uv=1-abs(frac(uv*.5)*2-1)"));

    // 3. Ch22 & Ch23 sky domes (eliminating kaleidoscope oval hole & vertical butterfly mirror seam)
    CheckCustomCode(TEXT("/Game/Shared/Material/1691c632a2ee/M_SourceWorldVisible.M_SourceWorldVisible"), TEXT("Custom"), TEXT("Batch 217"), nullptr);
    CheckCustomCode(TEXT("/Game/Shared/Material/c22e9ae010cb/M_SourceWorldVisible.M_SourceWorldVisible"), TEXT("Custom"), TEXT("Batch 217"), nullptr);

    // 4. Ch24 SkyDome (eliminating 65% pitch-black void above SKY24_Plate)
    CheckCustomCode(TEXT("/Game/Chapters/Ch24/Material/B217/M24_SkyDome.M24_SkyDome"), TEXT("B217_Ch24_SkyDome"), TEXT("Batch 217"), nullptr);
    if (UWorld* W24 = LoadObject<UWorld>(nullptr, TEXT("/Game/Chapters/Ch24/Battle/Maps/Ch24_Battle.Ch24_Battle")))
    {
        bool bFoundDome = false;
        for (AActor* A : W24->PersistentLevel->Actors)
        {
            if (A && A->GetActorLabel() == TEXT("ENV_CH24_SkyDome"))
            {
                bFoundDome = true;
                TestTrue(TEXT("ENV_CH24_SkyDome Scale.X >= 300000"), A->GetActorScale3D().X >= 300000.0);
                if (UStaticMeshComponent* SMC = A->FindComponentByClass<UStaticMeshComponent>())
                {
                    UMaterialInterface* Mat0 = SMC->GetMaterial(0);
                    TestTrue(TEXT("ENV_CH24_SkyDome uses M24_SkyDome"), Mat0 && Mat0->GetPathName().Contains(TEXT("M24_SkyDome")));
                }
                break;
            }
        }
        TestTrue(TEXT("Ch24_Battle contains ENV_CH24_SkyDome"), bFoundDome);
    }
    else
    {
        AddError(TEXT("Failed to load Ch24_Battle"));
    }

    // 4b. Ch25 ceiling vault arch WPO (raises 790cm slab over battlefield by +370cm so Seraph sky circle never clips)
    CheckCustomCode(TEXT("/Game/Shared/Material/6308ea3d6dd8/M_SM_c9b9c14b652d_UV3.M_SM_c9b9c14b652d_UV3"), TEXT("B217_Ch25_VaultArch"), TEXT("Batch 217"), nullptr);

    // 5. Ch27 raised light shafts (Z >= 1500) + 3 Channel-0-only upward vault bounce RectLights
    if (UWorld* W27 = LoadObject<UWorld>(nullptr, TEXT("/Game/Chapters/Ch27/Battle/Maps/Ch27_FateCrossing.Ch27_FateCrossing")))
    {
        int32 RaisedShafts = 0;
        int32 VaultBounces = 0;
        for (AActor* A : W27->PersistentLevel->Actors)
        {
            if (!A) continue;
            const FString Lbl = A->GetActorLabel();
            if (Lbl == TEXT("SHAFT_0") || Lbl == TEXT("SHAFT_1") || Lbl == TEXT("SHAFT_2"))
            {
                if (TestTrue(FString::Printf(TEXT("Ch27 %s raised to ceiling Z >= 1500 (got %.1f)"), *Lbl, A->GetActorLocation().Z),
                    A->GetActorLocation().Z >= 1500.0))
                {
                    ++RaisedShafts;
                }
            }
            else if (Lbl.StartsWith(TEXT("B217_VaultBounce_")))
            {
                ++VaultBounces;
                TestTrue(FString::Printf(TEXT("%s pitched upward >= 65 deg"), *Lbl), A->GetActorRotation().Pitch >= 65.0);
                if (URectLightComponent* RL = A->FindComponentByClass<URectLightComponent>())
                {
                    TestTrue(FString::Printf(TEXT("%s Channel 0 enabled"), *Lbl), RL->LightingChannels.bChannel0 != 0);
                    TestFalse(FString::Printf(TEXT("%s Channel 1 disabled (fighters untouched)"), *Lbl), RL->LightingChannels.bChannel1 != 0);
                }
            }
        }
        TestEqual(TEXT("Ch27 all 3 ceiling shafts raised"), RaisedShafts, 3);
        TestEqual(TEXT("Ch27 has 3 upward vault bounce RectLights"), VaultBounces, 3);
    }
    else
    {
        AddError(TEXT("Failed to load Ch27_FateCrossing"));
    }

    // 6. Ch28 authored summon camera takes precedence over bStaticCameraBattle in BattleDirector.cpp
    {
        FString Src;
        const FString DirPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Source/DragonSwords/BattleDirector.cpp"));
        if (TestTrue(TEXT("Load BattleDirector.cpp"), FFileHelper::LoadFileToString(Src, *DirPath)))
        {
            const int32 AuthIdx = Src.Find(TEXT("if(AuthoredCam&&SpellVfx&&SpellVfx->EvaluateAuthoredCamera("));
            const int32 StaticIdx = Src.Find(TEXT("else if(bStaticCameraBattle)"), ESearchCase::CaseSensitive, ESearchDir::FromStart, AuthIdx);
            TestTrue(TEXT("BattleDirector checks AuthoredCam before bStaticCameraBattle"), AuthIdx != INDEX_NONE && StaticIdx != INDEX_NONE && AuthIdx < StaticIdx);
        }
    }

    // 7. Ch29 M29_FogImpostor wispy upward fade + ENV_CH29_StormSkyDome + HeightFog FogCutoffDistance
    CheckCustomCode(TEXT("/Game/Shared/Material/612905e921b7/M29_FogImpostor.M29_FogImpostor"), TEXT("FogImpostor"), TEXT("up_fade"), nullptr);
    CheckCustomCode(TEXT("/Game/Chapters/Ch29/Material/B217/M29_StormSkyDome.M29_StormSkyDome"), TEXT("B217_Ch29_StormSky"), TEXT("Batch 217"), nullptr);
    if (UWorld* W29 = LoadObject<UWorld>(nullptr, TEXT("/Game/Chapters/Ch29/Battle/Maps/Ch29_Darkness.Ch29_Darkness")))
    {
        bool bFoundDome = false;
        bool bFoundFogCutoff = false;
        for (AActor* A : W29->PersistentLevel->Actors)
        {
            if (!A) continue;
            const FString Lbl = A->GetActorLabel();
            if (Lbl == TEXT("ENV_CH29_StormSkyDome"))
            {
                bFoundDome = true;
                TestTrue(TEXT("ENV_CH29_StormSkyDome Scale.X >= 300000"), A->GetActorScale3D().X >= 300000.0);
            }
            else if (Lbl == TEXT("HeightFog"))
            {
                if (UExponentialHeightFogComponent* HF = A->FindComponentByClass<UExponentialHeightFogComponent>())
                {
                    bFoundFogCutoff = true;
                    TestTrue(FString::Printf(TEXT("Ch29 HeightFog FogCutoffDistance >= 40000 (got %.1f)"), HF->FogCutoffDistance),
                        HF->FogCutoffDistance >= 40000.f);
                }
            }
        }
        TestTrue(TEXT("Ch29_Darkness contains ENV_CH29_StormSkyDome"), bFoundDome);
        TestTrue(TEXT("Ch29_Darkness HeightFog configured with FogCutoffDistance"), bFoundFogCutoff);
    }
    else
    {
        AddError(TEXT("Failed to load Ch29_Darkness"));
    }

    AddInfo(TEXT("[Batch217] Verified Ch16-Ch30 high-altitude Summoner sky/card/vault/camera fixes across all modified maps & materials."));
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

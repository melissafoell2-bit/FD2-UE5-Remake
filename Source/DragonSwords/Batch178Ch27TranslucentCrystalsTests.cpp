#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch178Ch27TranslucentCrystalsTest,
    "DragonSwords.Batch178.Ch27TranslucentCrystals",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch178Ch27TranslucentCrystalsTest::RunTest(const FString&)
{
    auto VerifyCrystalPair = [&](const TCHAR* Label, const TCHAR* MasterPath, const TCHAR* MiPath, float ExpectedFlipV) -> bool
    {
        UMaterial* Mat = LoadObject<UMaterial>(nullptr, MasterPath);
        if (!TestNotNull(FString::Printf(TEXT("%s master loads"), Label), Mat))
        {
            return false;
        }
        TestEqual(FString::Printf(TEXT("%s BlendMode == BLEND_Translucent"), Label), Mat->GetBlendMode(), BLEND_Translucent);
        TestTrue(FString::Printf(TEXT("%s ShadingModel includes MSM_ThinTranslucent"), Label),
            Mat->GetShadingModels().HasShadingModel(MSM_ThinTranslucent));
        TestEqual(FString::Printf(TEXT("%s TranslucencyLightingMode == TLM_SurfacePerPixelLighting"), Label),
            Mat->TranslucencyLightingMode.GetValue(), TLM_SurfacePerPixelLighting);
        TestEqual(FString::Printf(TEXT("%s RefractionMethod == RM_IndexOfRefraction"), Label),
            Mat->RefractionMethod.GetValue(), RM_IndexOfRefraction);
        TestFalse(FString::Printf(TEXT("%s uses world-space sharp facet normals (!bTangentSpaceNormal)"), Label),
            static_cast<bool>(Mat->bTangentSpaceNormal));

        UMaterialInstanceConstant* Mi = LoadObject<UMaterialInstanceConstant>(nullptr, MiPath);
        if (!TestNotNull(FString::Printf(TEXT("%s MI loads"), Label), Mi))
        {
            return false;
        }
        float FlipV = -1.0f, Ior = 0.0f, BaseOp = 1.0f, Intensity = 99.0f;
        Mi->GetScalarParameterValue(FMaterialParameterInfo(TEXT("FlipV")), FlipV);
        Mi->GetScalarParameterValue(FMaterialParameterInfo(TEXT("IOR")), Ior);
        Mi->GetScalarParameterValue(FMaterialParameterInfo(TEXT("BaseOpacity")), BaseOp);
        Mi->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Intensity")), Intensity);
        TestTrue(FString::Printf(TEXT("%s FlipV matches %.1f (got %.2f)"), Label, ExpectedFlipV, FlipV),
            FMath::IsNearlyEqual(FlipV, ExpectedFlipV, 0.01f));
        TestTrue(FString::Printf(TEXT("%s IOR >= 1.30 (got %.2f)"), Label, Ior), Ior >= 1.30f && Ior <= 1.65f);
        TestTrue(FString::Printf(TEXT("%s BaseOpacity <= 0.08 keeps optical clarity (got %.3f)"), Label, BaseOp),
            BaseOp >= 0.01f && BaseOp <= 0.08f);
        TestTrue(FString::Printf(TEXT("%s Intensity calibrated <= 2.5 (got %.2f)"), Label, Intensity),
            Intensity >= 0.8f && Intensity <= 2.5f);

        FLinearColor DeepTrans = FLinearColor::Black;
        FLinearColor PaleTrans = FLinearColor::Black;
        Mi->GetVectorParameterValue(FMaterialParameterInfo(TEXT("DeepTrans")), DeepTrans);
        Mi->GetVectorParameterValue(FMaterialParameterInfo(TEXT("PaleTrans")), PaleTrans);
        TestTrue(FString::Printf(TEXT("%s DeepTrans sapphire spectrum (B>G>R, got %.2f,%.2f,%.2f)"), Label, DeepTrans.R, DeepTrans.G, DeepTrans.B),
            DeepTrans.B >= 0.85f && DeepTrans.B > DeepTrans.G && DeepTrans.G > DeepTrans.R && DeepTrans.R <= 0.15f);
        TestTrue(FString::Printf(TEXT("%s PaleTrans aqua spectrum suppresses muddy yellow-red (got %.2f,%.2f,%.2f)"), Label, PaleTrans.R, PaleTrans.G, PaleTrans.B),
            PaleTrans.B >= 0.90f && PaleTrans.G >= 0.75f && PaleTrans.R <= 0.40f);
        return true;
    };

    VerifyCrystalPair(
        TEXT("Ch27 TacticalMap Crystal"),
        TEXT("/Game/Chapters/Ch27/Material/5ea4e23c93b0/M27c_Crystal.M27c_Crystal"),
        TEXT("/Game/Chapters/Ch27/MaterialInstanceConstant/c4c544b13487/MI27c_Crystal.MI27c_Crystal"),
        0.0f);

    VerifyCrystalPair(
        TEXT("Ch27 BattleMap Crystal"),
        TEXT("/Game/Shared/Material/0a3c3d9066c3/M27_Crystal.M27_Crystal"),
        TEXT("/Game/Shared/MaterialInstanceConstant/3d1d3b96d576/MI27_Crystal.MI27_Crystal"),
        1.0f);

    // Check Ch27_TacticalMap crystal shadow & cool cyan crystal point lights (guards against BGRA yellow bug)
    UPackage* MapPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch27/Maps/Ch27_TacticalMap"), LOAD_None);
    if (TestNotNull(TEXT("Ch27_TacticalMap loads"), MapPkg))
    {
        UWorld* W = UWorld::FindWorldInPackage(MapPkg);
        if (TestNotNull(TEXT("Ch27_TacticalMap world"), W) && TestNotNull(TEXT("Ch27_TacticalMap PersistentLevel"), W->PersistentLevel.Get()))
        {
            bool bMapCrysNoShadow = false;
            int32 CoolCyanLights = 0;
            for (AActor* A : W->PersistentLevel->Actors)
            {
                if (!A) continue;
                const FString Lbl = A->GetActorLabel();
                if (Lbl == TEXT("M27_Crystals"))
                {
                    if (AStaticMeshActor* SMA = Cast<AStaticMeshActor>(A))
                    {
                        bMapCrysNoShadow = !SMA->GetStaticMeshComponent()->CastShadow;
                    }
                }
                else if (Lbl == TEXT("B177_Map_LT_CrystalsSW") || Lbl == TEXT("B177_Map_LT_CrystalsSE"))
                {
                    if (APointLight* PL = Cast<APointLight>(A))
                    {
                        const FColor C = PL->PointLightComponent->LightColor;
                        if (C.B > C.R && C.G > C.R)
                        {
                            ++CoolCyanLights;
                        }
                    }
                }
            }
            TestTrue(TEXT("Ch27_TacticalMap M27_Crystals disables opaque cast_shadow"), bMapCrysNoShadow);
            TestEqual(TEXT("Ch27_TacticalMap crystal point lights are cool cyan (B>R, G>R)"), CoolCyanLights, 2);
        }
    }

    // Check Ch27_FateCrossing battle crystal disables harsh opaque shadow casting
    UPackage* BatPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch27/Battle/Maps/Ch27_FateCrossing"), LOAD_None);
    if (TestNotNull(TEXT("Ch27_FateCrossing loads"), BatPkg))
    {
        UWorld* W = UWorld::FindWorldInPackage(BatPkg);
        if (TestNotNull(TEXT("Ch27_FateCrossing world"), W) && TestNotNull(TEXT("Ch27_FateCrossing PersistentLevel"), W->PersistentLevel.Get()))
        {
            bool bBatCrysNoShadow = false;
            for (AActor* A : W->PersistentLevel->Actors)
            {
                if (!A) continue;
                if (A->GetActorLabel() == TEXT("SM27_Crystals"))
                {
                    if (AStaticMeshActor* SMA = Cast<AStaticMeshActor>(A))
                    {
                        bBatCrysNoShadow = !SMA->GetStaticMeshComponent()->CastShadow;
                    }
                }
            }
            TestTrue(TEXT("Ch27_FateCrossing SM27_Crystals disables opaque cast_shadow"), bBatCrysNoShadow);
        }
    }

    AddInfo(TEXT("[Batch178] Ch27 TacticalMap + BattleMap ThinTranslucent Refractive Crystals verified"));
    return !HasAnyErrors();
}
#endif

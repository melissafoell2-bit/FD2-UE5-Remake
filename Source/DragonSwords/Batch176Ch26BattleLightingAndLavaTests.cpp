#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Components/LightComponent.h"
#include "Components/ReflectionCaptureComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Level.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/RectLight.h"
#include "Engine/SkyLight.h"
#include "Engine/SphereReflectionCapture.h"
#include "Engine/SpotLight.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch176Ch26BattleLightingAndLavaTest,
    "DragonSwords.Batch176.Ch26BattleLightingAndLava",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch176Ch26BattleLightingAndLavaTest::RunTest(const FString&)
{
    // -------------------------------------------------------------------------
    // 1. MI26_Lava Color Parity with Ch26_TacticalMap & Fab LavaShader Quality
    // -------------------------------------------------------------------------
    UMaterialInstanceConstant* MiLava = LoadObject<UMaterialInstanceConstant>(
        nullptr, TEXT("/Game/Shared/MaterialInstanceConstant/c9a535c09284/MI26_Lava.MI26_Lava"));
    if (!TestNotNull(TEXT("MI26_Lava loads"), MiLava))
    {
        return false;
    }
    {
        float SssStr = 99.0f, LavaEmis = 0.0f, MoltenEmis = 0.0f, DispStr = 0.0f, RoughStr = 0.0f;
        FLinearColor LavaCol = FLinearColor::Black, UvTile = FLinearColor::Black, FlowTile = FLinearColor::Black;
        MiLava->GetScalarParameterValue(FMaterialParameterInfo(TEXT("SSS_Strength")), SssStr);
        MiLava->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Lava_Emission_Strength")), LavaEmis);
        MiLava->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Molten_Emission_Strength")), MoltenEmis);
        MiLava->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Displacement_Strength")), DispStr);
        MiLava->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Lava_Roughness_Strength")), RoughStr);
        MiLava->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Lava_Emission_Colour")), LavaCol);
        MiLava->GetVectorParameterValue(FMaterialParameterInfo(TEXT("UV_Tiling")), UvTile);
        MiLava->GetVectorParameterValue(FMaterialParameterInfo(TEXT("FlowMap_Tiling")), FlowTile);

        TestTrue(FString::Printf(TEXT("MI26_Lava disables magenta SSS_Strength<=0.01 (got %.3f)"), SssStr), SssStr <= 0.01f);
        TestTrue(FString::Printf(TEXT("MI26_Lava Lava_Emission_Strength calibrated in [10,26] (was 40, got %.2f)"), LavaEmis),
            LavaEmis >= 10.0f && LavaEmis <= 26.0f);
        TestTrue(FString::Printf(TEXT("MI26_Lava golden-orange Lava_Emission_Colour.G>=0.50 (got %.3f)"), LavaCol.G),
            LavaCol.R >= 0.95f && LavaCol.G >= 0.50f);
        TestTrue(FString::Printf(TEXT("MI26_Lava matte basalt crust Roughness_Strength>=3.0 (got %.2f)"), RoughStr), RoughStr >= 3.0f);
        TestTrue(FString::Printf(TEXT("MI26_Lava sharper UV_Tiling.X>=9.5 (was 7, got %.2f)"), UvTile.R), UvTile.R >= 9.5f);
        TestTrue(FString::Printf(TEXT("MI26_Lava localized FlowMap_Tiling.X>=2.0 (was 1, got %.2f)"), FlowTile.R), FlowTile.R >= 2.0f);
        TestTrue(FString::Printf(TEXT("MI26_Lava smooth low-relief Displacement_Strength in [0.20,1.60] (got %.2f)"), DispStr),
            DispStr >= 0.20f && DispStr <= 1.60f);
    }

    // -------------------------------------------------------------------------
    // 2. Battle Grating Normal/Bevel, Brushed Gunmetal Steel, Tamed Bubbles & Neon
    // -------------------------------------------------------------------------
    UMaterialInstanceConstant* MiGrate = LoadObject<UMaterialInstanceConstant>(
        nullptr, TEXT("/Game/Shared/MaterialInstanceConstant/f5ace37e891a/MI26_Grating.MI26_Grating"));
    if (TestNotNull(TEXT("MI26_Grating loads"), MiGrate))
    {
        UTexture* NormTex = nullptr;
        float RoughMul = 99.0f;
        MiGrate->GetTextureParameterValue(FMaterialParameterInfo(TEXT("NormalTex")), NormTex);
        MiGrate->GetScalarParameterValue(FMaterialParameterInfo(TEXT("RoughMul")), RoughMul);
        TestNotNull(TEXT("MI26_Grating binds forged-steel NormalTex"), NormTex);
        TestTrue(FString::Printf(TEXT("MI26_Grating calibrated metallic RoughMul<=0.45 (got %.2f)"), RoughMul),
            RoughMul > 0.10f && RoughMul <= 0.45f);
    }

    UMaterialInstanceConstant* MiForged = LoadObject<UMaterialInstanceConstant>(
        nullptr, TEXT("/Game/Shared/MaterialInstanceConstant/467109b508a0/MI26_SteelForged.MI26_SteelForged"));
    if (TestNotNull(TEXT("MI26_SteelForged loads"), MiForged))
    {
        UTexture* BaseTex = nullptr;
        MiForged->GetTextureParameterValue(FMaterialParameterInfo(TEXT("BaseTex")), BaseTex);
        if (TestNotNull(TEXT("MI26_SteelForged binds BaseTex"), BaseTex))
        {
            TestTrue(FString::Printf(TEXT("MI26_SteelForged uses brushed steel (got %s)"), *BaseTex->GetName()),
                BaseTex->GetName().Contains(TEXT("BrushedSteel")));
        }
    }

    UMaterialInstanceConstant* MiBubRing = LoadObject<UMaterialInstanceConstant>(
        nullptr, TEXT("/Game/Shared/MaterialInstanceConstant/9e818da90440/MI26_BubbleRing.MI26_BubbleRing"));
    if (TestNotNull(TEXT("MI26_BubbleRing loads"), MiBubRing))
    {
        float Emis = 99.0f;
        MiBubRing->GetScalarParameterValue(FMaterialParameterInfo(TEXT("EmisStrength")), Emis);
        TestTrue(FString::Printf(TEXT("MI26_BubbleRing halo tamed <=0.8 (was 3.0, got %.2f)"), Emis), Emis > 0.05f && Emis <= 0.8f);
    }

    UMaterialInstanceConstant* MiCyan = LoadObject<UMaterialInstanceConstant>(
        nullptr, TEXT("/Game/Shared/MaterialInstanceConstant/8ff067e39f69/MI26_NeonCyan.MI26_NeonCyan"));
    if (TestNotNull(TEXT("MI26_NeonCyan loads"), MiCyan))
    {
        float Inten = 99.0f;
        MiCyan->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Intensity")), Inten);
        TestTrue(FString::Printf(TEXT("MI26_NeonCyan tamed <=13.0 (was 18.0, got %.2f)"), Inten), Inten >= 4.0f && Inten <= 13.0f);
    }

    UMaterialInstanceConstant* MiScreen = LoadObject<UMaterialInstanceConstant>(
        nullptr, TEXT("/Game/Shared/MaterialInstanceConstant/e992bb2f5a2f/MI26_NeonScreen.MI26_NeonScreen"));
    if (TestNotNull(TEXT("MI26_NeonScreen loads"), MiScreen))
    {
        float Inten = 99.0f;
        MiScreen->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Intensity")), Inten);
        TestTrue(FString::Printf(TEXT("MI26_NeonScreen tamed <=3.0 (was 4.0, got %.2f)"), Inten), Inten >= 1.0f && Inten <= 3.0f);
    }

    // -------------------------------------------------------------------------
    // 3. Ch26_Corridor Aimed Lighting Integrity (Permanently Prevents Rotator Bug!)
    // -------------------------------------------------------------------------
    UPackage* BatPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch26/Battle/Maps/Ch26_Corridor"), LOAD_None);
    if (!TestNotNull(TEXT("Ch26_Corridor loads"), BatPkg))
    {
        return false;
    }
    UWorld* BatWorld = FindObject<UWorld>(BatPkg, TEXT("Ch26_Corridor"));
    if (!TestNotNull(TEXT("Ch26_Corridor UWorld valid"), BatWorld) || !TestNotNull(TEXT("PersistentLevel valid"), BatWorld->PersistentLevel.Get()))
    {
        return false;
    }

    const FVector StageCenter(20.0, -27.5, 108.0);
    const FVector LeftFighter(370.0, -21.0, 108.0);
    const FVector RightFighter(-330.0, -34.0, 108.0);
    const TMap<FString, FVector> AimTargets = {
        {TEXT("KEY_Fighters"), StageCenter},
        {TEXT("FILL_Fighters"), StageCenter},
        {TEXT("TOP_Fighters"), StageCenter},
        {TEXT("RIM_Saul"), FVector(370.0, -21.0, 118.0)},
        {TEXT("RIM_Enemy"), FVector(-330.0, -34.0, 118.0)},
        {TEXT("B176_CharMetalGlint_L"), LeftFighter},
        {TEXT("B176_CharMetalGlint_R"), RightFighter},
        {TEXT("B175_BattleDoorSteel"), FVector(0.0, 3128.0, 350.0)},
        {TEXT("B175_BattleTurbRim_L"), FVector(750.0, 740.0, 128.0)},
        {TEXT("B175_BattleTurbRim_R"), FVector(-750.0, 740.0, 128.0)},
        {TEXT("B175_BattleTurbWarm_L"), FVector(750.0, 740.0, 95.0)},
        {TEXT("B175_BattleTurbWarm_R"), FVector(-750.0, 740.0, 95.0)},
    };

    int32 DirLights = 0;
    int32 AimedVerified = 0;
    int32 GlintLightsFound = 0;
    bool bStageReflBoosted = false;
    bool bPpvFullAces = false;
    bool bDoorSpotTamed = false;

    for (AActor* Actor : BatWorld->PersistentLevel->Actors)
    {
        if (!Actor) continue;
        const FString Lbl = Actor->GetActorLabel();

        if (Cast<ADirectionalLight>(Actor))
        {
            ++DirLights;
        }

        if (const FVector* Target = AimTargets.Find(Lbl))
        {
            const FVector Fwd = Actor->GetActorForwardVector().GetSafeNormal();
            const FVector ToTarget = (*Target - Actor->GetActorLocation()).GetSafeNormal();
            const double Dot = FVector::DotProduct(Fwd, ToTarget);
            TestTrue(FString::Printf(TEXT("%s aims directly at target (dot>=0.95, got %.3f)"), *Lbl, Dot), Dot >= 0.95);
            ++AimedVerified;

            if (ULightComponent* LC = Actor->FindComponentByClass<ULightComponent>())
            {
                if (Lbl.StartsWith(TEXT("B176_CharMetalGlint_")))
                {
                    ++GlintLightsFound;
                    TestTrue(FString::Printf(TEXT("%s isolated strictly to Channel 1"), *Lbl),
                        !LC->LightingChannels.bChannel0 && LC->LightingChannels.bChannel1);
                    TestTrue(FString::Printf(TEXT("%s has full metallic SpecularScale>=0.95 (got %.2f)"), *Lbl, LC->SpecularScale),
                        LC->SpecularScale >= 0.95f);
                }
                else if (Lbl == TEXT("KEY_Fighters") || Lbl == TEXT("TOP_Fighters"))
                {
                    TestTrue(FString::Printf(TEXT("%s restores metallic SpecularScale>=1.0 (got %.2f)"), *Lbl, LC->SpecularScale),
                        LC->SpecularScale >= 1.0f);
                }
                else if (Lbl == TEXT("B175_BattleDoorSteel"))
                {
                    bDoorSpotTamed = LC->Intensity >= 15.0f && LC->Intensity <= 55.0f;
                }
            }
        }
        else if (Lbl == TEXT("B175_BattleRefl_Stage"))
        {
            if (ASphereReflectionCapture* RC = Cast<ASphereReflectionCapture>(Actor))
            {
                if (UReflectionCaptureComponent* Comp = RC->GetCaptureComponent())
                {
                    bStageReflBoosted = Comp->Brightness >= 1.15f;
                }
            }
        }
        else if (APostProcessVolume* Ppv = Cast<APostProcessVolume>(Actor))
        {
            const FPostProcessSettings& S = Ppv->Settings;
            if (S.bOverride_ToneCurveAmount && S.ToneCurveAmount >= 0.90f && S.bOverride_BloomThreshold && S.BloomThreshold >= 1.15f)
            {
                bPpvFullAces = true;
            }
        }
    }

    TestEqual(TEXT("Ch26_Corridor preserves 0 DirectionalLights"), DirLights, 0);
    TestEqual(TEXT("All 12 aimed Ch26 battle lights verified against targets"), AimedVerified, AimTargets.Num());
    TestEqual(TEXT("Both Channel-1 metallic glint SpotLights present"), GlintLightsFound, 2);
    TestTrue(TEXT("B175_BattleRefl_Stage brightness boosted >=1.15 for metallic armor pop"), bStageReflBoosted);
    TestTrue(TEXT("B175_BattleDoorSteel intensity calibrated in [15,55] (zero door hotspot)"), bDoorSpotTamed);
    TestTrue(TEXT("Ch26_Corridor PPV restores full ACES tone_curve>=0.90 (matches Tactical Map lava)"), bPpvFullAces);

    AddInfo(FString::Printf(
        TEXT("[Batch176] DirLights=%d AimedVerified=%d/%d Glints=%d StageReflBoost=%d DoorTamed=%d FullACES=%d"),
        DirLights, AimedVerified, AimTargets.Num(), GlintLightsFound, bStageReflBoosted ? 1 : 0, bDoorSpotTamed ? 1 : 0, bPpvFullAces ? 1 : 0));
    return true;
}
#endif

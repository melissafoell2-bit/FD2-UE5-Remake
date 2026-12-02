#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SphereReflectionCaptureComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Level.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/SphereReflectionCapture.h"
#include "Engine/SpotLight.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch161Ch19CharacterMetallicLightingAuditTest,
    "DragonSwords.Batch161.Ch19CharacterMetallicLightingAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch161Ch19CharacterMetallicLightingAuditTest::RunTest(const FString&)
{
    const FString MapPkg = TEXT("/Game/Chapters/Ch19/Battle/Maps/Ch19_Battle");
    UPackage* LoadedPkg = LoadPackage(nullptr, *MapPkg, LOAD_None);
    UWorld* World = LoadedPkg ? UWorld::FindWorldInPackage(LoadedPkg) : nullptr;
    if (!TestNotNull(TEXT("Ch19_Battle UWorld loads cleanly"), World) ||
        !TestNotNull(TEXT("Ch19_Battle PersistentLevel is valid"), World->PersistentLevel.Get()))
    {
        return false;
    }

    int32 FoundMoonDir = 0;
    int32 FoundStageSpots = 0;
    int32 FoundDiffuseSky = 0;
    int32 FoundGlossyCapture = 0;
    int32 FoundStandardPpv = 0;
    int32 HiddenBirdActors = 0;
    int32 TotalActiveDirLights = 0;
    int32 EnvChannel1Meshes = 0;

    TMap<FString, UDirectionalLightComponent*> CharSpecLights;
    const TArray<FString> ExpectedCharLabels = {
        TEXT("CH19_Char_MoonSpecKey"),
        TEXT("CH19_Char_MoonSpecRim"),
        TEXT("CH19_Char_MoonSpecFill"),
    };

    for (AActor* Actor : World->PersistentLevel->Actors)
    {
        if (!IsValid(Actor))
        {
            continue;
        }
        const FString Label = Actor->GetActorLabel();

        if (Actor->IsHidden())
        {
            ++HiddenBirdActors;
        }

        if (ADirectionalLight* Dir = Cast<ADirectionalLight>(Actor))
        {
            UDirectionalLightComponent* Comp = Cast<UDirectionalLightComponent>(Dir->GetLightComponent());
            if (Comp && Comp->Intensity > 0.05f && Comp->IsVisible())
            {
                ++TotalActiveDirLights;
            }
            if (ExpectedCharLabels.Contains(Label))
            {
                CharSpecLights.Add(Label, Comp);
            }
            else if (Label == TEXT("CH19 moon") && Comp)
            {
                ++FoundMoonDir;
                TestTrue(TEXT("CH19 moon stays on Channel 0 only"),
                         Comp->LightingChannels.bChannel0 && !Comp->LightingChannels.bChannel1 && !Comp->LightingChannels.bChannel2);
                TestTrue(TEXT("CH19 moon preserves original intensity (~3.2)"),
                         Comp->Intensity >= 2.5f && Comp->Intensity <= 4.0f);
            }
        }

        if (ASpotLight* Spot = Cast<ASpotLight>(Actor))
        {
            if (USpotLightComponent* SpotComp = Cast<USpotLightComponent>(Spot->GetLightComponent()))
            {
                if (Label.Contains(TEXT("CH19 stage key")) || Label.Contains(TEXT("CH19 Saul fill")))
                {
                    ++FoundStageSpots;
                    TestTrue(FString::Printf(TEXT("%s stays on Channel 0 only"), *Label),
                             SpotComp->LightingChannels.bChannel0 && !SpotComp->LightingChannels.bChannel1);
                }
            }
        }

        if (ASkyLight* Sky = Cast<ASkyLight>(Actor))
        {
            if (USkyLightComponent* SkyComp = Sky->GetLightComponent())
            {
                ++FoundDiffuseSky;
                TestTrue(TEXT("CH19 source diffuse world stays restrained (~0.17) for dark night forest"),
                         SkyComp->Intensity >= 0.10f && SkyComp->Intensity <= 0.30f);
            }
        }

        if (ASphereReflectionCapture* Cap = Cast<ASphereReflectionCapture>(Actor))
        {
            if (USphereReflectionCaptureComponent* CapComp = Cast<USphereReflectionCaptureComponent>(Cap->GetCaptureComponent()))
            {
                ++FoundGlossyCapture;
                TestTrue(TEXT("CH19 source glossy world brightness restored >= 0.70 for metallic IBL"),
                         CapComp->Brightness >= 0.70f && CapComp->Brightness <= 1.20f);
            }
        }

        if (APostProcessVolume* Ppv = Cast<APostProcessVolume>(Actor))
        {
            ++FoundStandardPpv;
            TestTrue(TEXT("Ch19_Battle PostProcessVolume overrides ReflectionMethod to ScreenSpace"),
                     Ppv->Settings.bOverride_ReflectionMethod &&
                     Ppv->Settings.ReflectionMethod == EReflectionMethod::ScreenSpace);
            TestTrue(TEXT("Ch19_Battle PostProcessVolume caps SSR MaxRoughness <= 0.60"),
                     Ppv->Settings.bOverride_ScreenSpaceReflectionMaxRoughness &&
                     Ppv->Settings.ScreenSpaceReflectionMaxRoughness >= 0.30f &&
                     Ppv->Settings.ScreenSpaceReflectionMaxRoughness <= 0.60f);
        }

        TInlineComponentArray<UStaticMeshComponent*> MeshComps(Actor);
        for (UStaticMeshComponent* Sm : MeshComps)
        {
            if (Sm && !Sm->IsVisualizationComponent() && Sm->LightingChannels.bChannel1)
            {
                ++EnvChannel1Meshes;
            }
        }
    }

    TestEqual(TEXT("Ch19_Battle has zero environment StaticMesh/HISM components on Channel 1"), EnvChannel1Meshes, 0);
    TestEqual(TEXT("Ch19_Battle preserves CH19 moon directional light"), FoundMoonDir, 1);
    TestEqual(TEXT("Ch19_Battle preserves both moon-pool SpotLights"), FoundStageSpots, 2);
    TestEqual(TEXT("Ch19_Battle preserves CH19 source diffuse world SkyLight"), FoundDiffuseSky, 1);
    TestEqual(TEXT("Ch19_Battle preserves CH19 source glossy world SphereReflectionCapture"), FoundGlossyCapture, 1);
    TestEqual(TEXT("Ch19_Battle preserves PostProcessVolume"), FoundStandardPpv, 1);
    TestTrue(TEXT("Ch19_Battle preserves >= 30 pre-hidden startled bird actors"), HiddenBirdActors >= 30);
    TestEqual(TEXT("Ch19_Battle exposes 4 active DirectionalLights (CH19 moon + 3 Channel-1 metallic rig lights) for DragonSpellEnvironment"),
              TotalActiveDirLights, 4);

    for (const FString& Label : ExpectedCharLabels)
    {
        UDirectionalLightComponent* const* FoundPtr = CharSpecLights.Find(Label);
        if (!TestTrue(FString::Printf(TEXT("Found %s DirectionalLightComponent"), *Label), FoundPtr != nullptr && *FoundPtr != nullptr))
        {
            continue;
        }
        const UDirectionalLightComponent* Comp = *FoundPtr;
        TestTrue(FString::Printf(TEXT("%s is Channel 1 ONLY [false, true, false]"), *Label),
                 !Comp->LightingChannels.bChannel0 && Comp->LightingChannels.bChannel1 && !Comp->LightingChannels.bChannel2);
        TestFalse(FString::Printf(TEXT("%s does not cast shadows"), *Label), Comp->CastShadows != 0);
        TestFalse(FString::Printf(TEXT("%s is not AtmosphereSunLight"), *Label), Comp->IsUsedAsAtmosphereSunLight());
        TestTrue(FString::Printf(TEXT("%s intensity in [1.5, 6.0]"), *Label),
                 Comp->Intensity >= 1.5f && Comp->Intensity <= 6.0f);
        TestTrue(FString::Printf(TEXT("%s SpecularScale >= 0.9"), *Label), Comp->SpecularScale >= 0.9f);
        TestTrue(FString::Printf(TEXT("%s DiffuseScale restrained in (0.0, 0.35]"), *Label),
                 Comp->DiffuseScale > 0.0f && Comp->DiffuseScale <= 0.35f);
        TestTrue(FString::Printf(TEXT("%s wide LightSourceAngle >= 8.0 deg"), *Label), Comp->LightSourceAngle >= 8.0f);
        TestEqual(FString::Printf(TEXT("%s VolumetricScatteringIntensity == 0"), *Label), Comp->VolumetricScatteringIntensity, 0.0f);
        TestEqual(FString::Printf(TEXT("%s IndirectLightingIntensity == 0"), *Label), Comp->IndirectLightingIntensity, 0.0f);
        TestTrue(FString::Printf(TEXT("%s uses cool moonlight tint (B >= G >= R)"), *Label),
                 Comp->LightColor.B >= Comp->LightColor.G && Comp->LightColor.G >= Comp->LightColor.R);
    }

    return true;
}
#endif

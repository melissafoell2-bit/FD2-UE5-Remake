#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Components/LightComponent.h"
#include "Components/ReflectionCaptureComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Level.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/RectLight.h"
#include "Engine/SkyLight.h"
#include "Engine/SphereReflectionCapture.h"
#include "Engine/SpotLight.h"
#include "Engine/World.h"
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "MovieScene.h"
#include "MovieSceneBinding.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrack.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch173Ch25CharacterLightingTest,
    "DragonSwords.Batch173.Ch25CharacterLightingNoOverexposure",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch173Ch25CharacterLightingTest::RunTest(const FString&)
{
    UPackage* MapPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch25/Battle/Maps/Ch25_Battle"), LOAD_None);
    if (!TestNotNull(TEXT("Ch25_Battle map package loads"), MapPkg))
    {
        return false;
    }
    UWorld* MapWorld = FindObject<UWorld>(MapPkg, TEXT("Ch25_Battle"));
    if (!TestNotNull(TEXT("Ch25_Battle UWorld found"), MapWorld) ||
        !TestNotNull(TEXT("PersistentLevel valid"), MapWorld->PersistentLevel.Get()))
    {
        return false;
    }

    int32 DirLights = 0;
    int32 StageKeyFound = 0;
    int32 GlossyReflChecked = 0;
    int32 SkyChecked = 0;
    int32 PpvChecked = 0;
    TSet<FString> FoundCharRig;
    const TSet<FString> ExpectedCharRig = {
        TEXT("CH25_Char_LavaRim"),
        TEXT("CH25_Char_SculptKey"),
        TEXT("CH25_Char_CoolFill"),
    };

    for (AActor* Actor : MapWorld->PersistentLevel->Actors)
    {
        if (!Actor)
        {
            continue;
        }
        if (Cast<ADirectionalLight>(Actor))
        {
            ++DirLights;
            continue;
        }
        if (ARectLight* Rect = Cast<ARectLight>(Actor))
        {
            if (Rect->GetActorLabel() == TEXT("CH25 stage key light"))
            {
                ++StageKeyFound;
                ULightComponent* LC = Rect->GetLightComponent();
                if (TestNotNull(TEXT("Stage key light component valid"), LC))
                {
                    TestTrue(FString::Printf(TEXT("Stage key intensity tamed <=140cd (got %.1f)"), LC->Intensity),
                        LC->Intensity > 50.0f && LC->Intensity <= 140.0f);
                    TestTrue(FString::Printf(TEXT("Stage key specular_scale tamed <=0.25 (got %.2f)"), LC->SpecularScale),
                        LC->SpecularScale <= 0.25f);
                    TestTrue(TEXT("Stage key keeps grounded shadows"), LC->CastShadows != 0);
                    TestTrue(TEXT("Stage key isolated to Channel 0"),
                        LC->LightingChannels.bChannel0 && !LC->LightingChannels.bChannel1 && !LC->LightingChannels.bChannel2);
                }
            }
            continue;
        }
        if (ASpotLight* Spot = Cast<ASpotLight>(Actor))
        {
            const FString Label = Spot->GetActorLabel();
            if (ExpectedCharRig.Contains(Label))
            {
                FoundCharRig.Add(Label);
                USpotLightComponent* SLC = Cast<USpotLightComponent>(Spot->GetLightComponent());
                if (TestNotNull(FString::Printf(TEXT("%s SpotLightComponent valid"), *Label), SLC))
                {
                    TestTrue(FString::Printf(TEXT("%s isolated strictly to Channel 1"), *Label),
                        !SLC->LightingChannels.bChannel0 && SLC->LightingChannels.bChannel1 && !SLC->LightingChannels.bChannel2);
                    TestFalse(FString::Printf(TEXT("%s does not cast harsh extra shadows"), *Label), SLC->CastShadows != 0);
                    TestTrue(FString::Printf(TEXT("%s local attenuation <=1600cm (stays off distant statue, got %.0f)"), *Label, SLC->AttenuationRadius),
                        SLC->AttenuationRadius > 500.0f && SLC->AttenuationRadius <= 1600.0f);
                    TestTrue(FString::Printf(TEXT("%s zero indirect bounce"), *Label),
                        FMath::IsNearlyZero(SLC->IndirectLightingIntensity, 1e-4f));
                    TestTrue(FString::Printf(TEXT("%s zero volumetric scattering"), *Label),
                        FMath::IsNearlyZero(SLC->VolumetricScatteringIntensity, 1e-4f));
                }
            }
            continue;
        }
        if (ASphereReflectionCapture* Refl = Cast<ASphereReflectionCapture>(Actor))
        {
            if (UReflectionCaptureComponent* RC = Refl->GetCaptureComponent())
            {
                ++GlossyReflChecked;
                TestTrue(FString::Printf(TEXT("Glossy SphereReflectionCapture brightness tamed <=0.55 (got %.2f)"), RC->Brightness),
                    RC->Brightness >= 0.25f && RC->Brightness <= 0.55f);
            }
            continue;
        }
        if (ASkyLight* Sky = Cast<ASkyLight>(Actor))
        {
            if (USkyLightComponent* SLC = Sky->GetLightComponent())
            {
                ++SkyChecked;
                TestTrue(FString::Printf(TEXT("SkyLight intensity balanced <=0.85 (got %.2f)"), SLC->Intensity),
                    SLC->Intensity >= 0.50f && SLC->Intensity <= 0.85f);
                TestTrue(TEXT("SkyLight retains cool-slate counter-tint (B > R)"),
                    SLC->LightColor.B > SLC->LightColor.R);
            }
            continue;
        }
        if (APostProcessVolume* Ppv = Cast<APostProcessVolume>(Actor))
        {
            ++PpvChecked;
            const FPostProcessSettings& S = Ppv->Settings;
            TestTrue(FString::Printf(TEXT("PPV ToneCurveAmount enables ACES highlight protection >=0.38 (got %.2f)"), S.ToneCurveAmount),
                S.bOverride_ToneCurveAmount && S.ToneCurveAmount >= 0.38f && S.ToneCurveAmount <= 0.70f);
        }
    }

    TestEqual(TEXT("Ch25_Battle keeps 0 DirectionalLights (preserves DragonSpellEnvironment cave fallback)"), DirLights, 0);
    TestEqual(TEXT("Found CH25 stage key light"), StageKeyFound, 1);
    TestEqual(TEXT("Found all 3 Channel-1 volcanic character SpotLights"), FoundCharRig.Num(), 3);
    TestTrue(TEXT("Verified glossy SphereReflectionCapture"), GlossyReflChecked >= 1);
    TestTrue(TEXT("Verified SkyLight_0"), SkyChecked >= 1);
    TestTrue(TEXT("Verified PostProcessVolume_0"), PpvChecked >= 1);

    // Verify SEQ_Ch25 synced CH25 stage key light Intensity <= 140cd (cannot snap back to 344.85!)
    ULevelSequence* Seq = LoadObject<ULevelSequence>(nullptr, TEXT("/Game/Shared/LevelSequence/5216b1f8bcfc/SEQ_Ch25.SEQ_Ch25"));
    if (!TestNotNull(TEXT("SEQ_Ch25 loads"), Seq) || !TestNotNull(TEXT("SEQ_Ch25 MovieScene valid"), Seq->GetMovieScene()))
    {
        return false;
    }
    UMovieScene* MovieScene = Seq->GetMovieScene();
    TMap<FGuid, FString> PossessableNames;
    for (int32 i = 0; i < MovieScene->GetPossessableCount(); ++i)
    {
        const FMovieScenePossessable& P = MovieScene->GetPossessable(i);
        PossessableNames.Add(P.GetGuid(), P.GetName());
    }

    int32 SeqStageKeySynced = 0;
    for (const FMovieSceneBinding& Binding : MovieScene->GetBindings())
    {
        const FMovieScenePossessable* SelfPoss = MovieScene->FindPossessable(Binding.GetObjectGuid());
        if (!SelfPoss || !SelfPoss->GetParent().IsValid())
        {
            continue;
        }
        const FString* ParentName = PossessableNames.Find(SelfPoss->GetParent());
        if (!ParentName || *ParentName != TEXT("CH25 stage key light"))
        {
            continue;
        }
        for (UMovieSceneTrack* Track : Binding.GetTracks())
        {
            if (Track && Track->GetClass()->GetName() == TEXT("MovieSceneFloatTrack"))
            {
                for (UMovieSceneSection* Sec : Track->GetAllSections())
                {
                    if (!Sec) { continue; }
                    TArrayView<FMovieSceneFloatChannel*> Chs = Sec->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>();
                    if (Chs.Num() >= 1 && Chs[0]->GetValues().Num() > 0)
                    {
                        float MaxVal = 0.0f;
                        for (const FMovieSceneFloatValue& V : Chs[0]->GetValues())
                        {
                            MaxVal = FMath::Max(MaxVal, V.Value);
                        }
                        TestTrue(FString::Printf(TEXT("SEQ CH25 stage key light synced <=140cd (max=%.1f)"), MaxVal),
                            MaxVal > 50.0f && MaxVal <= 140.0f);
                        ++SeqStageKeySynced;
                    }
                }
            }
        }
    }
    TestEqual(TEXT("SEQ_Ch25 synced CH25 stage key light Intensity track"), SeqStageKeySynced, 1);

    AddInfo(FString::Printf(
        TEXT("[Batch173] DirLights=%d StageKey=%d CharRig=%d/3 Glossy=%d Sky=%d PPV=%d SeqKeySynced=%d"),
        DirLights, StageKeyFound, FoundCharRig.Num(), GlossyReflChecked, SkyChecked, PpvChecked, SeqStageKeySynced));
    return true;
}
#endif

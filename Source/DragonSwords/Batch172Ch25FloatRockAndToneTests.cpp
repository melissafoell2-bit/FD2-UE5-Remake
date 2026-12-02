#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Components/LightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/Level.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/RectLight.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "MovieScene.h"
#include "MovieSceneBinding.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrack.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch172Ch25FloatRockAndToneTest,
    "DragonSwords.Batch172.Ch25FloatRocksNoUvInterpAndBalancedTone",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch172Ch25FloatRockAndToneTest::RunTest(const FString&)
{
    // 1. Load Ch25_Battle map package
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

    int32 GcTotal = 0;
    int32 GcRunning = 0;
    int32 GcLooping = 0;
    int32 GcNoInterp = 0;
    int32 GcNoExtrap = 0;

    int32 PoolGlowChecked = 0;
    int32 WallWashChecked = 0;
    int32 SourceLavaChecked = 0;
    int32 PpvChecked = 0;
    int32 SkyChecked = 0;

    for (AActor* Actor : MapWorld->PersistentLevel->Actors)
    {
        if (!Actor)
        {
            continue;
        }

        // 1a. All 15 GeometryCacheActors must keep bRunning=true, bLooping=true,
        // AND disable bInterpolateFrames / bExtrapolateFrames so per-vertex UV0 LUTs never corrupt!
        if (Actor->GetClass()->GetName() == TEXT("GeometryCacheActor"))
        {
            ++GcTotal;
            for (UActorComponent* Comp : Actor->GetComponents())
            {
                if (Comp && Comp->GetClass()->GetName() == TEXT("GeometryCacheComponent"))
                {
                    if (FBoolProperty* P = FindFProperty<FBoolProperty>(Comp->GetClass(), TEXT("bRunning")))
                    {
                        if (P->GetPropertyValue_InContainer(Comp)) { ++GcRunning; }
                    }
                    if (FBoolProperty* P = FindFProperty<FBoolProperty>(Comp->GetClass(), TEXT("bLooping")))
                    {
                        if (P->GetPropertyValue_InContainer(Comp)) { ++GcLooping; }
                    }
                    if (FBoolProperty* P = FindFProperty<FBoolProperty>(Comp->GetClass(), TEXT("bInterpolateFrames")))
                    {
                        if (!P->GetPropertyValue_InContainer(Comp)) { ++GcNoInterp; }
                    }
                    if (FBoolProperty* P = FindFProperty<FBoolProperty>(Comp->GetClass(), TEXT("bExtrapolateFrames")))
                    {
                        if (!P->GetPropertyValue_InContainer(Comp)) { ++GcNoExtrap; }
                    }
                }
            }
            continue;
        }

        // 1b. Calibrated Ch25_Battle lighting (no 1250K blood-red wall wash)
        if (ARectLight* RectLight = Cast<ARectLight>(Actor))
        {
            const FString Label = RectLight->GetActorLabel();
            ULightComponent* LC = RectLight->GetLightComponent();
            if (!LC)
            {
                continue;
            }
            if (Label.StartsWith(TEXT("C25 far wall wash")))
            {
                ++WallWashChecked;
                TestTrue(FString::Printf(TEXT("%s uses calibrated amber temperature (>=1950K, got %.0f)"), *Label, LC->Temperature),
                    LC->bUseTemperature && LC->Temperature >= 1950.0f);
                TestTrue(FString::Printf(TEXT("%s intensity dialed down (<=120, got %.1f)"), *Label, LC->Intensity),
                    LC->Intensity <= 120.0f);
            }
            else if (Label.StartsWith(TEXT("C25 pool glow")))
            {
                ++PoolGlowChecked;
                TestTrue(FString::Printf(TEXT("%s uses calibrated magma temperature (>=1950K, got %.0f)"), *Label, LC->Temperature),
                    LC->bUseTemperature && LC->Temperature >= 1950.0f);
            }
            else if (Label.StartsWith(TEXT("CH25 source lava")))
            {
                ++SourceLavaChecked;
                TestTrue(FString::Printf(TEXT("%s sRGB Green lifted out of scarlet (>=110, got %d)"), *Label, LC->LightColor.G),
                    LC->LightColor.G >= 110);
            }
            continue;
        }

        // 1c. SkyLight cool-neutral counter-tint for dark volcanic crevices
        if (ASkyLight* Sky = Cast<ASkyLight>(Actor))
        {
            if (USkyLightComponent* SLC = Sky->GetLightComponent())
            {
                ++SkyChecked;
                TestTrue(TEXT("Ch25 SkyLight applies cool counter-tint (B > R) for dark volcanic rock shadows"),
                    SLC->LightColor.B > SLC->LightColor.R);
            }
            continue;
        }

        // 1d. PostProcessVolume_0 calibrated (no 3900K pink-red cast, no 1.2/-1.0 full-screen red bloom fog)
        if (APostProcessVolume* Ppv = Cast<APostProcessVolume>(Actor))
        {
            ++PpvChecked;
            const FPostProcessSettings& S = Ppv->Settings;
            TestTrue(FString::Printf(TEXT("PPV WhiteTemp calibrated [4800, 5800] (got %.1f)"), S.WhiteTemp),
                S.bOverride_WhiteTemp && S.WhiteTemp >= 4800.0f && S.WhiteTemp <= 5800.0f);
            TestTrue(FString::Printf(TEXT("PPV BloomIntensity tamed <=0.65 (got %.2f)"), S.BloomIntensity),
                S.bOverride_BloomIntensity && S.BloomIntensity <= 0.65f);
            TestTrue(FString::Printf(TEXT("PPV BloomThreshold raised >=0.30 (got %.2f)"), S.BloomThreshold),
                S.bOverride_BloomThreshold && S.BloomThreshold >= 0.30f);
            TestTrue(FString::Printf(TEXT("PPV ColorSaturation.R restrained <=0.92 (got %.2f)"), S.ColorSaturation.X),
                S.bOverride_ColorSaturation && S.ColorSaturation.X <= 0.92);
        }
    }

    TestEqual(TEXT("Ch25_Battle has exactly 15 GeometryCacheActors"), GcTotal, 15);
    TestEqual(TEXT("All 15 GeometryCaches have bRunning=true"), GcRunning, 15);
    TestEqual(TEXT("All 15 GeometryCaches have bLooping=true"), GcLooping, 15);
    TestEqual(TEXT("All 15 GeometryCaches disable bInterpolateFrames (zero UV0 LUT rock flicker)"), GcNoInterp, 15);
    TestEqual(TEXT("All 15 GeometryCaches disable bExtrapolateFrames"), GcNoExtrap, 15);
    TestEqual(TEXT("Verified all 5 C25 far wall wash RectLights"), WallWashChecked, 5);
    TestEqual(TEXT("Verified all 16 C25 pool glow RectLights"), PoolGlowChecked, 16);
    TestEqual(TEXT("Verified all 27 CH25 source lava RectLights"), SourceLavaChecked, 27);
    TestTrue(TEXT("Verified SkyLight_0 in Ch25_Battle"), SkyChecked >= 1);
    TestTrue(TEXT("Verified PostProcessVolume_0 in Ch25_Battle"), PpvChecked >= 1);

    // 2. Verify SEQ_Ch25 synced Intensity & LightColor tracks (prevents runtime overwrite back to scarlet!)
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

    int32 SeqWallWashSynced = 0;
    int32 SeqLavaColorSynced = 0;

    for (const FMovieSceneBinding& Binding : MovieScene->GetBindings())
    {
        const FMovieScenePossessable* SelfPoss = MovieScene->FindPossessable(Binding.GetObjectGuid());
        FString ParentName;
        if (SelfPoss && SelfPoss->GetParent().IsValid())
        {
            if (const FString* Found = PossessableNames.Find(SelfPoss->GetParent()))
            {
                ParentName = *Found;
            }
        }
        if (ParentName.IsEmpty())
        {
            continue;
        }

        for (UMovieSceneTrack* Track : Binding.GetTracks())
        {
            if (!Track)
            {
                continue;
            }
            const FString TrackClass = Track->GetClass()->GetName();
            if (ParentName.StartsWith(TEXT("C25 far wall wash")) && TrackClass == TEXT("MovieSceneFloatTrack"))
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
                        TestTrue(FString::Printf(TEXT("SEQ %s Intensity synced <=120 (max=%.1f)"), *ParentName, MaxVal),
                            MaxVal <= 120.0f);
                        ++SeqWallWashSynced;
                    }
                }
            }
            else if (ParentName.StartsWith(TEXT("CH25 source lava")) && TrackClass == TEXT("MovieSceneColorTrack"))
            {
                for (UMovieSceneSection* Sec : Track->GetAllSections())
                {
                    if (!Sec) { continue; }
                    TArrayView<FMovieSceneFloatChannel*> Chs = Sec->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>();
                    if (Chs.Num() >= 2 && Chs[1]->GetValues().Num() > 0)
                    {
                        float MinG = 999.0f;
                        for (const FMovieSceneFloatValue& V : Chs[1]->GetValues())
                        {
                            MinG = FMath::Min(MinG, V.Value);
                        }
                        TestTrue(FString::Printf(TEXT("SEQ %s LightColor.G lifted >=0.14 (min=%.4f)"), *ParentName, MinG),
                            MinG >= 0.14f);
                        ++SeqLavaColorSynced;
                    }
                }
            }
        }
    }

    AddInfo(FString::Printf(
        TEXT("[Batch172] GC(total=%d,run=%d,loop=%d,noInterp=%d,noExtrap=%d) Lights(wall=%d,pool=%d,lava=%d) SEQ(wall=%d,lavaColor=%d)"),
        GcTotal, GcRunning, GcLooping, GcNoInterp, GcNoExtrap,
        WallWashChecked, PoolGlowChecked, SourceLavaChecked, SeqWallWashSynced, SeqLavaColorSynced));
    TestEqual(TEXT("SEQ_Ch25 synced all 5 C25 far wall wash Intensity tracks"), SeqWallWashSynced, 5);
    TestEqual(TEXT("SEQ_Ch25 synced all 27 CH25 source lava LightColor tracks"), SeqLavaColorSynced, 27);

    return true;
}
#endif

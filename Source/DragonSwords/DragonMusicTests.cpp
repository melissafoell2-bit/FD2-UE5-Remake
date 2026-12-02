#if WITH_DEV_AUTOMATION_TESTS
#include "DragonMusic.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Sound/SoundGenerator.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonMusicBoundaryTest,"DragonSwords.Audio.IntroLoopBoundary",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonMusicBoundaryTest::RunTest(const FString&)
{
    auto Pcm=MakeShared<FDragonMusicPcm,ESPMode::ThreadSafe>();Pcm->Intro={100,200,300,400};Pcm->Loop={500,600,700,800,900,1000};
    auto* Wave=NewObject<UDragonMusicWave>();Wave->SetPcm(Pcm);auto G=Wave->MakeGenerator();
    // Odd callback sizes deliberately split stereo frames and both boundaries.
    const int16 Expected[]={100,200,300,400,500,600,700,800,900,1000,500,600,700,800,900,1000,500,600};
    int32 At=0;for(int32 Count:{3,8,7}){float Out[8];G->OnGenerateAudio(Out,Count);for(int32 I=0;I<Count;++I)TestEqual(TEXT("Exact next source sample with no inserted silence"),Out[I],Expected[At++]/32768.f);}
    TestFalse(TEXT("Loop remains live"),G->IsFinished());
    auto Ending=MakeShared<FDragonMusicPcm,ESPMode::ThreadSafe>();Ending->Intro={123,-123,321,-321};
    Wave->SetPcm(Ending);G=Wave->MakeGenerator();float Out[6];G->OnGenerateAudio(Out,6);
    TestEqual(TEXT("Ending retains final sample"),Out[3],-321/32768.f);TestEqual(TEXT("Ending pads only after EOF"),Out[4],0.f);
    TestTrue(TEXT("Ending finishes once"),G->IsFinished());return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonMusicGapRestartTest,"DragonSwords.Audio.GapRestartBoundary",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonMusicGapRestartTest::RunTest(const FString&)
{
    auto Pcm=MakeShared<FDragonMusicPcm,ESPMode::ThreadSafe>();
    Pcm->Intro={110,-110,220,-220};
    Pcm->GapSamples=6;
    Pcm->bRepeatAfterGap=true;
    auto* Wave=NewObject<UDragonMusicWave>();Wave->SetPcm(Pcm);
    TestTrue(TEXT("Full track with repeat_after_gap stays indefinitely looping"),Wave->bLooping);
    auto G=Wave->MakeGenerator();
    const int16 Expected[]={110,-110,220,-220,0,0,0,0,0,0,110,-110,220,-220,0,0};
    int32 At=0;
    for(int32 Count:{3,5,5,3})
    {
        float Out[8];
        G->OnGenerateAudio(Out,Count);
        for(int32 I=0;I<Count;++I)
            TestEqual(TEXT("Full track emits exact PCM, exact gap silence, then exact restart"),Out[I],Expected[At++]/32768.f);
    }
    TestFalse(TEXT("Full track with repeat_after_gap remains live"),G->IsFinished());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonMusicFlacFallbackDecodeTest,"DragonSwords.Audio.LosslessFlacFallbackDecode",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonMusicFlacFallbackDecodeTest::RunTest(const FString&)
{
    TArray<int16> Decoded;FString Error;
    const FString RequestedWav=FPaths::ProjectContentDir()/TEXT("Remake/Audio/Music/ch01.wav");
    TestTrue(TEXT("Requesting .wav transparently decodes lossless .flac"),DragonReadMusicPcm(RequestedWav,Decoded,Error));
    TestTrue(TEXT("No decode error"),Error.IsEmpty());
    TestTrue(TEXT("Decoded stereo PCM samples non-empty and frame-aligned"),Decoded.Num()>0 && (Decoded.Num()%2)==0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonMusicDeferredCommitIdempotentTest,"DragonSwords.Audio.DeferredCommitAndIdempotentPlay",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonMusicDeferredCommitIdempotentTest::RunTest(const FString&)
{
    // Simulate async decode Commit() landing mid-LoadMap when GetWorld() is null,
    // followed by Tick() spawning Voice once the new world is registered,
    // followed by repeated Play("ch01") calls from story dialogues and battle returns.
    auto* OuterGI=NewObject<UGameInstance>();
    auto* Music=NewObject<UDragonMusic>(OuterGI);
    auto Pcm=MakeShared<FDragonMusicPcm,ESPMode::ThreadSafe>();
    Pcm->Intro.Init(1000,9600);
    Pcm->GapSamples=4800;
    Pcm->bRepeatAfterGap=true;

    // 1. Commit with no active world -> must defer cleanly with empty error.
    Music->TestSetOverrideWorld(nullptr);
    Music->TestCommitSync(TEXT("ch01"),Pcm,0.5f);
    {
        const auto D=Music->Diagnostics();
        TestEqual(TEXT("Current is ch01"),D->GetStringField(TEXT("current")),FString(TEXT("ch01")));
        TestEqual(TEXT("No sticky error during mid-LoadMap commit"),D->GetStringField(TEXT("error")),FString());
        TestEqual(TEXT("Commit count is 1"),int32(D->GetNumberField(TEXT("commit_count"))),1);
        if(!D->GetBoolField(TEXT("no_sound")))
        {
            TestTrue(TEXT("Pending spawn set when no world is ready"),D->GetBoolField(TEXT("pending_spawn")));
            TestEqual(TEXT("Voice spawn count still 0 before world is ready"),int32(D->GetNumberField(TEXT("voice_spawn_count"))),0);
        }
    }

    // 2. Repeated Play("ch01") while pending spawn must be a strict no-op (no re-decode).
    Music->Play(TEXT("ch01"));
    Music->Play(TEXT("ch01"));
    {
        const auto D=Music->Diagnostics();
        TestFalse(TEXT("Did not restart async loading while pending spawn"),D->GetBoolField(TEXT("loading")));
        TestEqual(TEXT("Commit count remains 1"),int32(D->GetNumberField(TEXT("commit_count"))),1);
    }

    // 3. Create a real world with audio playback and run Tick() -> Voice spawns cleanly.
    auto Init=UWorld::InitializationValues().InitializeScenes(false).AllowAudioPlayback(true)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).SetTransactional(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!World){AddError(TEXT("Unable to create test audio world"));return false;}
    ON_SCOPE_EXIT{Music->Stop(0.f);Music->TestSetOverrideWorld(nullptr);World->DestroyWorld(false);};

    Music->TestSetOverrideWorld(World);
    Music->TestTickOnce();
    const uint64 FirstVoiceId=Music->TestVoiceComponentId();
    {
        const auto D=Music->Diagnostics();
        TestEqual(TEXT("Error remains empty after deferred spawn"),D->GetStringField(TEXT("error")),FString());
        if(!D->GetBoolField(TEXT("no_sound")) && World->GetAudioDevice().IsValid())
        {
            TestFalse(TEXT("Pending spawn cleared once voice created"),D->GetBoolField(TEXT("pending_spawn")));
            TestTrue(TEXT("Voice is actively playing"),D->GetBoolField(TEXT("playing")));
            TestEqual(TEXT("Voice spawn count is 1"),int32(D->GetNumberField(TEXT("voice_spawn_count"))),1);
            TestTrue(TEXT("Voice component ID is non-zero"),FirstVoiceId!=0);
        }
    }

    // 4. Repeated Play("ch01") calls (simulating Ch01 dialogues & battle returns) must keep the exact same voice.
    for(int32 I=0;I<5;++I)
    {
        Music->Play(TEXT("ch01"));
        Music->TestTickOnce();
    }
    {
        const auto D=Music->Diagnostics();
        TestFalse(TEXT("Not reloading ch01"),D->GetBoolField(TEXT("loading")));
        TestEqual(TEXT("Commit count stays 1 across 5 Play(ch01) calls"),int32(D->GetNumberField(TEXT("commit_count"))),1);
        if(!D->GetBoolField(TEXT("no_sound")) && World->GetAudioDevice().IsValid())
        {
            TestEqual(TEXT("Voice spawn count stays 1"),int32(D->GetNumberField(TEXT("voice_spawn_count"))),1);
            TestEqual(TEXT("Exact same AudioComponent survives repeated Play(ch01)"),Music->TestVoiceComponentId(),FirstVoiceId);
        }
    }
    return true;
}
#endif

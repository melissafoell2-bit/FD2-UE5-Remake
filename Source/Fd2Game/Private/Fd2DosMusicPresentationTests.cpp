#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/FileHelper.h"
#include "Engine/World.h"
#include "AudioDeviceHandle.h"
#include "Audio.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundGenerator.h"
#include "Fd2DosAssets.h"
#include "Fd2DosAudio.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalMusicPresentationTest,"Fd2.Dos.OriginalSourceMusicPresentation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalMusicPresentationTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    auto Init=UWorld::InitializationValues().InitializeScenes(false).AllowAudioPlayback(true)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).SetTransactional(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!World){AddError(TEXT("Music test requires an actual native world"));return false;}
    UFd2DosAudio* Audio=NewObject<UFd2DosAudio>(World);
    ON_SCOPE_EXIT {Audio->Stop();World->DestroyWorld(false);};
    if(!World->GetAudioDevice().IsValid()){AddError(TEXT("No actual UE audio device; music acceptance not claimed"));return false;}
    Audio->Initialize(Assets.Root(),Assets.Manifest());Audio->SetVolume(.25f);
    //The source caller's controlled loop3 fixture must not become bool1.
    if(!Audio->PlaySourceMusic(World,18,3,127,2000,10.)){AddError(Audio->Diagnostics()->GetStringField(TEXT("error")));return false;}
    auto* Component=Audio->MusicComponent.Get();
    if(!Component || !Component->IsPlaying()){AddError(TEXT("Native source did not start"));return false;}
    TestEqual(TEXT("ordinary track begins at0"),Component->VolumeMultiplier,0.f);
    Audio->Tick(11.);TestEqual(TEXT("2000ms ramp halfway"),Component->VolumeMultiplier,.125f);
    Audio->Tick(12.);TestEqual(TEXT("source127 times separate master volume"),Component->VolumeMultiplier,.25f);

    //Read the raw WAV with the engine's independent RIFF parser, then check
    //the entire generator output across all three actual source repetitions.
    const auto* Entry=Audio->Entries.Find(TEXT("music/18"));TArray<uint8> Raw;FWaveModInfo Info;
    if(!Entry || !FFileHelper::LoadFileToArray(Raw,*FPaths::Combine(Assets.Root(),(*Entry)->GetStringField(TEXT("path")))) ||
       !Info.ReadWaveInfo(Raw.GetData(),Raw.Num(),&Error) || *Info.pBitsPerSample!=16)
    {AddError(TEXT("Actual source music PCM16 is unavailable: ")+Error);return false;}
    const int32 Count=Info.SampleDataSize/2;
    auto* Wave=Cast<UFd2DosPcmWave>(Audio->MusicWave.Get());if(!Wave)return false;
    FSoundGeneratorInitParams Params{};auto Generator=Wave->CreateSoundGenerator(Params);
    TArray<float> Samples;Samples.SetNumUninitialized(Count*3+2);
    Generator->OnGenerateAudio(Samples.GetData(),Count*2);
    TestFalse(TEXT("two iterations do not finish literal loop3"),Generator->IsFinished());
    Generator->OnGenerateAudio(Samples.GetData()+Count*2,Count+2);
    TestTrue(TEXT("third iteration reaches actual generator EOF"),Generator->IsFinished());
    bool Equal=true;
    for(int32 I=0;I<Count && Equal;++I)
    {
        const int16 Pcm=static_cast<int16>(static_cast<uint16>(Info.SampleDataStart[I*2])|static_cast<uint16>(Info.SampleDataStart[I*2+1])<<8);
        const float Expected=Pcm/32768.f;
        Equal=Samples[I]==Expected && Samples[I+Count]==Expected && Samples[I+2*Count]==Expected;
    }
    TestTrue(TEXT("every original PCM sample repeats three times without truncation"),Equal);
    TestEqual(TEXT("post-EOF padding0"),Samples[Count*3],0.f);TestEqual(TEXT("post-EOF padding1"),Samples[Count*3+1],0.f);

    Audio->FadeMusic(4000,13.);Audio->Tick(17.);
    TestEqual(TEXT("230BF fade reaches silence"),Component->VolumeMultiplier,0.f);
    TestTrue(TEXT("fade retains same native playing voice"),Audio->MusicComponent==Component && Component->IsPlaying());
    //A coarse tick at17 crossed a configuration commit at16.5. The old
    //fade then had1/8 gain, so halfway to1 is9/16 at the observed time17.
    Audio->SetSourceMusicVolume(127,1000,16.5);
    TestEqual(TEXT("subframe reversal evaluates the old envelope before its completed endpoint"),Component->VolumeMultiplier,.140625f);
    Audio->Tick(17.5);TestEqual(TEXT("1000ms setting ramp restores volume"),Component->VolumeMultiplier,.25f);
    Audio->SetSourceMusicVolume(0,1000,18.);Audio->Tick(18.5);
    TestEqual(TEXT("disable setting also ramps1000ms"),Component->VolumeMultiplier,.125f);
    TestTrue(TEXT("settings preserve sequence, loop and start count"),Audio->MusicComponent==Component && Audio->MusicLoopCount==3 && Audio->PlayCount==1);
    if(!Audio->PlaySourceMusic(World,16,1,127,0,20.))return false;
    TestEqual(TEXT("track16 begins immediately at127"),Audio->MusicComponent->VolumeMultiplier,.25f);
    TestTrue(TEXT("new sequence replaces old native component"),Audio->MusicComponent!=Component && Audio->PlayCount==2 && Audio->MusicLoopCount==1);
    AddInfo(TEXT("Actual native music component, whole PCM repeated3 times, finite EOF, source-clock fades and1000ms setting reversals checked. No hardware listening or MIDI-driver byte equality claimed."));
    return !HasAnyErrors();
}
#endif

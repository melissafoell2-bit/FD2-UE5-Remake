#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/FileHelper.h"
#include "Engine/World.h"
#include "AudioDeviceHandle.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundGenerator.h"
#include "Fd2DosAssets.h"
#include "Fd2DosAudio.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalRawPcmAudioTest,"Fd2.Dos.OriginalRawPcmAudio",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalRawPcmAudioTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    auto Init=UWorld::InitializationValues().InitializeScenes(false).AllowAudioPlayback(true)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).SetTransactional(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!World){AddError(TEXT("Unable to create the native raw PCM audio test world"));return false;}
    UFd2DosAudio* Audio=NewObject<UFd2DosAudio>(World);
    ON_SCOPE_EXIT {Audio->Stop();World->DestroyWorld(false);};
    if(!World->GetAudioDevice().IsValid()){AddError(TEXT("Actual UE audio device unavailable"));return false;}
    Audio->Initialize(Assets.Root(),Assets.Manifest());Audio->SetVolume(.25f);
    TArray<uint8> Bytes,Empty;for(int32 I=0;I<256;++I)Bytes.Add(static_cast<uint8>(I));
    if(!Audio->PlaySourceEffect(World,31,3,0,0) || !Audio->PlaySourceRawPcm(World,Bytes,0,1))
    {AddError(Audio->Diagnostics()->GetStringField(TEXT("error")));return false;}
    const auto Id0=Audio->SourceComponents[0]->GetAudioComponentID();
    const auto Id1=Audio->SourceComponents[1]->GetAudioComponentID();
    TestTrue(TEXT("Independent actual catalog and memory voices"),Id0>0 && Id1>0 && Id0!=Id1);
    TestEqual(TEXT("Catalog channel uses the same original3EC96 rate"),Audio->SourceWaves[0]->GetSampleRateForCurrentPlatform(),11025.f);
    TestEqual(TEXT("Original sample rate"),Audio->SourceWaves[1]->GetSampleRateForCurrentPlatform(),11025.f);
    TestEqual(TEXT("Original mono"),Audio->SourceWaves[1]->NumChannels,1);
    TestTrue(TEXT("Zero loop count remains infinite"),Audio->SourceWaves[1]->bLooping);
    const int32 Starts=Audio->EffectCount,Stops=Audio->SourceStops;
    Audio->SetEffectsEnabled(false);
    TestTrue(TEXT("Disabled raw stop does not reach selected voice"),Audio->PlaySourceRawPcm(World,Empty,1,1));
    TestTrue(TEXT("Disabled raw restart does not inspect parameters"),Audio->PlaySourceRawPcm(World,Bytes,-1,77));
    TestEqual(TEXT("Disabled raw channel0 survives"),Audio->SourceComponents[0]->GetAudioComponentID(),Id0);
    TestEqual(TEXT("Disabled raw channel1 survives"),Audio->SourceComponents[1]->GetAudioComponentID(),Id1);
    TestEqual(TEXT("Disabled raw requests cause no starts"),Audio->EffectCount,Starts);
    TestEqual(TEXT("Disabled raw requests cause no stops"),Audio->SourceStops,Stops);
    Audio->SetEffectsEnabled(true);
    TestTrue(TEXT("Zero length resets channel1"),Audio->PlaySourceRawPcm(World,Empty,1,1));
    TestNull(TEXT("Zero length has no component"),Audio->SourceComponents[1].Get());
    TestNull(TEXT("Zero length has no procedural wave"),Audio->SourceWaves[1].Get());
    TestEqual(TEXT("Zero length does not start an empty voice"),Audio->EffectCount,Starts);
    TestEqual(TEXT("Zero length performs one source stop"),Audio->SourceStops,Stops+1);
    TestEqual(TEXT("Channel0 identity is unchanged"),Audio->SourceComponents[0]->GetAudioComponentID(),Id0);
    TestTrue(TEXT("Channel0 keeps playing"),Audio->SourceComponents[0]->IsPlaying());
    TestTrue(TEXT("Finite raw voice starts"),Audio->PlaySourceRawPcm(World,Bytes,2,1));
    UFd2DosPcmWave* Wave=Cast<UFd2DosPcmWave>(Audio->SourceWaves[1]);
    if(!Wave){AddError(TEXT("Raw source did not create the finite PCM generator wave"));return false;}
    TestFalse(TEXT("Finite voice is not infinite"),Wave->bLooping);
    TestEqual(TEXT("Duration retains original rate and repeats"),Wave->Duration,512.f/11025.f);
    FSoundGeneratorInitParams Params{};auto Generator=Wave->CreateSoundGenerator(Params);
    TArray<float> Samples;Samples.SetNumUninitialized(514);
    TestFalse(TEXT("Finite generator begins before EOF"),Generator->IsFinished());
    TestEqual(TEXT("Generator fills requested mixer block"),Generator->OnGenerateAudio(Samples.GetData(),Samples.Num()),514);
    for(int32 I=0;I<512;++I)
        TestEqual(FString::Printf(TEXT("Unsigned sample and repeat %d"),I),Samples[I],static_cast<float>((I%256)-128)/128.f);
    TestEqual(TEXT("Finite EOF pads remainder sample0"),Samples[512],0.f);
    TestEqual(TEXT("Finite EOF pads remainder sample1"),Samples[513],0.f);
    TestTrue(TEXT("Finite EOF reports completion to mixer"),Generator->IsFinished());
    TestEqual(TEXT("Raw finite start still preserves channel0"),Audio->SourceComponents[0]->GetAudioComponentID(),Id0);
    TestTrue(TEXT("Zero length also resets channel0"),Audio->PlaySourceRawPcm(World,Empty,1,0));
    TestNull(TEXT("Channel0 has no empty voice"),Audio->SourceComponents[0].Get());
    // Exercise the actual catalog path against the independent original
    // FDOTHER31 offset table. An unchanged PCM hash alone cannot catch a
    // wrong WAV sample rate, which halves every sample's playing duration.
    TArray<uint8> Bank;
    if(!FFileHelper::LoadFileToArray(Bank,*(Assets.Root()/TEXT("source_chunks/fdother/031.bin"))) || Bank.Num()<22)
    {AddError(TEXT("Original catalog PCM reference FDOTHER31 is unavailable"));return false;}
    const auto Offset=[&](int32 At){return static_cast<uint32>(Bank[At]) | static_cast<uint32>(Bank[At+1])<<8 |
        static_cast<uint32>(Bank[At+2])<<16 | static_cast<uint32>(Bank[At+3])<<24;};
    const uint32 Begin=Offset(14),End=Offset(18); // sub2: table[2]..table[3]
    if(Begin>=End || End>static_cast<uint32>(Bank.Num()))
    {AddError(TEXT("Original catalog PCM reference sub2 extent is invalid"));return false;}
    if(!Audio->PlaySourceEffect(World,31,2,2,0))
    {AddError(Audio->Diagnostics()->GetStringField(TEXT("error")));return false;}
    auto* Catalog=Cast<UFd2DosPcmWave>(Audio->SourceWaves[0]);
    if(!Catalog){AddError(TEXT("Actual catalog sound has no PCM generator"));return false;}
    const int32 SourceCount=static_cast<int32>(End-Begin);
    TestEqual(TEXT("Catalog source rate from3EC96"),Catalog->GetSampleRateForCurrentPlatform(),11025.f);
    TestEqual(TEXT("Catalog finite duration retains original rate and loop2"),Catalog->Duration,SourceCount*2.f/11025.f);
    auto CatalogGenerator=Catalog->CreateSoundGenerator(Params);
    TArray<float> CatalogSamples;CatalogSamples.SetNumUninitialized(SourceCount*2+2);
    CatalogGenerator->OnGenerateAudio(CatalogSamples.GetData(),CatalogSamples.Num());
    bool PcmEqual=true;
    for(int32 I=0;I<SourceCount*2 && PcmEqual;++I)
        PcmEqual=CatalogSamples[I]==(static_cast<int32>(Bank[Begin+I%SourceCount])-128)/128.f;
    TestTrue(TEXT("Catalog two repeats equal all original FDOTHER31/sub2 PCM bytes"),PcmEqual);
    TestTrue(TEXT("Catalog finite generator reaches actual EOF"),CatalogGenerator->IsFinished());
    TestEqual(TEXT("Catalog EOF padding0"),CatalogSamples[SourceCount*2],0.f);
    TestEqual(TEXT("Catalog EOF padding1"),CatalogSamples[SourceCount*2+1],0.f);
    AddInfo(TEXT("Actual UE raw and catalog PCM voices, source11025Hz rate, per-channel stop, source gate, unsigned8 conversion, two repeats and mixer EOF verified. No hardware listening or original mixer gain equality claimed."));
    return !HasAnyErrors();
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Engine/World.h"
#include "AudioDeviceHandle.h"
#include "Fd2DosAssets.h"
#include "Fd2DosAudio.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalAudioToggleTest,"Fd2.Dos.OriginalAudioToggle",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalAudioToggleTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    auto Init=UWorld::InitializationValues().InitializeScenes(false).AllowAudioPlayback(true)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).SetTransactional(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!World){AddError(TEXT("Unable to create the native audio test world"));return false;}
    UFd2DosAudio* Audio=NewObject<UFd2DosAudio>(World);
    ON_SCOPE_EXIT { Audio->Stop();World->DestroyWorld(false); };
    if(!World->GetAudioDevice().IsValid()){AddError(TEXT("Actual UE audio device is unavailable; no audio acceptance claimed"));return false;}
    Audio->Initialize(Assets.Root(),Assets.Manifest());Audio->SetVolume(.25f);
    if(!Audio->PlaySourceEffect(World,31,3,0,0) || !Audio->PlaySourceEffect(World,31,4,0,1))
    {AddError(Audio->Diagnostics()->GetStringField(TEXT("error")));return false;}
    auto Channel=[](const TSharedRef<FJsonObject>& State,int32 N){return State->GetArrayField(TEXT("source_sample_channels"))[N]->AsObject();};
    const auto Before=Audio->Diagnostics();const double Id0=Channel(Before,0)->GetNumberField(TEXT("component_id"));
    const double Id1=Channel(Before,1)->GetNumberField(TEXT("component_id"));
    TestTrue(TEXT("Two actual native sources exist"),Id0>0 && Id1>0 && Id0!=Id1);
    Audio->SetEffectsEnabled(false);
    // Closed gates precede stop and lookup, including an invalid bank/key.
    TestTrue(TEXT("Muted stop-only is suppressed"),Audio->PlaySourceEffect(World,31,-1,1,0));
    TestTrue(TEXT("Muted missing bank is never loaded"),Audio->PlaySourceEffect(World,999999,0,1,1));
    TestTrue(TEXT("Muted direct key is never loaded"),Audio->PlaySourceEffectKey(World,TEXT("missing-review-sound"),1,0));
    const auto Muted=Audio->Diagnostics();
    for(int32 N=0;N<2;++N)
    {
        const auto B=Channel(Before,N),M=Channel(Muted,N);
        TestEqual(TEXT("Toggle preserves native source identity"),M->GetNumberField(TEXT("component_id")),B->GetNumberField(TEXT("component_id")));
        TestTrue(TEXT("Toggle preserves playing source"),M->GetBoolField(TEXT("playing")));
        TestEqual(TEXT("Toggle preserves native gain"),M->GetNumberField(TEXT("gain")),.25);
    }
    TestEqual(TEXT("No muted device starts"),Muted->GetNumberField(TEXT("effect_source_starts")),Before->GetNumberField(TEXT("effect_source_starts")));
    TestEqual(TEXT("No muted device stops"),Muted->GetNumberField(TEXT("source_stops")),Before->GetNumberField(TEXT("source_stops")));
    Audio->SetVolume(.125f);
    const auto VolumeChanged=Audio->Diagnostics();
    TestEqual(TEXT("Explicit volume still affects retained voice"),Channel(VolumeChanged,0)->GetNumberField(TEXT("gain")),.125);
    Audio->SetEffectsEnabled(true);
    TestTrue(TEXT("Re-enabled stop reaches channel0"),Audio->PlaySourceEffect(World,31,-1,1,0));
    const auto Stopped=Audio->Diagnostics();
    TestFalse(TEXT("Channel0 stops"),Channel(Stopped,0)->GetBoolField(TEXT("playing")));
    TestEqual(TEXT("Channel1 stays the same native source"),Channel(Stopped,1)->GetNumberField(TEXT("component_id")),Id1);
    TestTrue(TEXT("Channel1 keeps playing"),Channel(Stopped,1)->GetBoolField(TEXT("playing")));
    AddInfo(TEXT("Actual UE sample components: two-channel start, future-call toggle, suppressed stop/lookup, retained gain, explicit volume and channel0-only stop verified. No hardware-listening claim."));
    return !HasAnyErrors();
}
#endif

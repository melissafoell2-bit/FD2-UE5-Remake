#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "Misc/App.h"
#include "Misc/ScopeLock.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "Audio.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioDeviceHandle.h"
#include "ActiveSound.h"
#include "AudioThread.h"
#include "AudioMixerDevice.h"
#include "AudioMixerPlatformNonRealtime.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "ISubmixBufferListener.h"
#include "Engine/World.h"
#include "Sound/SoundSubmix.h"
#include "UObject/StrongObjectPtr.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Fd2DosAssets.h"
#include "Fd2DosAudio.h"

namespace Fd2Output32
{
FString Json(const TSharedRef<FJsonObject>& Value)
{FString Text;FJsonSerializer::Serialize(Value,TJsonWriterFactory<>::Create(&Text));return Text;}
FString Hash(const void* Bytes,int32 Count)
{uint8 Value[20];FSHA1::HashBuffer(Bytes,Count,Value);return BytesToHex(Value,20).ToLower();}
uint32 Read32(const uint8* B){return uint32(B[0])|(uint32(B[1])<<8)|(uint32(B[2])<<16)|(uint32(B[3])<<24);}
struct FBlock {int32 At=0,Count=0;double Clock=0.;};

// The only producer is UE's callback after rendering this explicitly named
// submix. This never invokes the PCM generator or mutates AudioData.
class FTap final : public ISubmixBufferListener
{
public:
    explicit FTap(const USoundSubmix* Expected,const FString& Label):Owner(Expected),Name(Label){}
    const FString& GetListenerName() const override{return Name;}
    void OnNewSubmixBuffer(const USoundSubmix* Submix,float* Data,int32 Count,int32 Channels,int32 Rate,double Clock) override
    {
        FScopeLock Lock(&Mutex);if(Stopped)return;
        if(Submix!=Owner || Channels<1 || Channels>8 || Rate<8000 || Rate>192000 || Count<=0 || Count%Channels ||
           (NumChannels && (Channels!=NumChannels || Rate!=SampleRate)) || Samples.Num()+Count>16*Rate*Channels)
        {Error=TEXT("Submix identity/format changed or bounded capture limit exceeded");Stopped=true;return;}
        if(!Blocks.IsEmpty() && Clock<Blocks.Last().Clock)
        {Error=TEXT("Actual audio render clock moved backwards");Stopped=true;return;}
        for(int32 I=0;I<Count;++I)if(!FMath::IsFinite(Data[I]))
        {Error=TEXT("Actual submix supplied non-finite PCM");Stopped=true;return;}
        if(!NumChannels){Samples.Reserve(16*Rate*Channels);Blocks.Reserve(2048);}
        NumChannels=Channels;SampleRate=Rate;
        Blocks.Add({Samples.Num(),Count,Clock});Samples.Append(Data,Count);
    }
    int32 Count() const{FScopeLock Lock(&Mutex);return Samples.Num();}
    double SecondsSince(int32 Mark) const
    {FScopeLock Lock(&Mutex);return NumChannels?double(Samples.Num()-Mark)/(NumChannels*SampleRate):0.;}
    FString Failure() const{FScopeLock Lock(&Mutex);return Error;}
    void Freeze(){FScopeLock Lock(&Mutex);Stopped=true;}
    TSharedRef<FJsonObject> Save(const FString& Directory) const
    {
        FScopeLock Lock(&Mutex);auto O=MakeShared<FJsonObject>();
        O->SetStringField(TEXT("backend"),TEXT("ue_audio_mixer_explicit_submix_buffer_listener"));
        O->SetStringField(TEXT("submix"),Name);O->SetNumberField(TEXT("channels"),NumChannels);
        O->SetNumberField(TEXT("sample_rate"),SampleRate);O->SetNumberField(TEXT("samples"),Samples.Num());
        O->SetNumberField(TEXT("frames"),NumChannels?Samples.Num()/NumChannels:0);
        O->SetStringField(TEXT("error"),Error);O->SetStringField(TEXT("float_format"),TEXT("little-endian IEEE float32 interleaved"));
        const FString RawPath=Directory/(Name+TEXT(".f32")),WavPath=Directory/(Name+TEXT(".wav"));
        TArray<uint8> Raw;Raw.Append(reinterpret_cast<const uint8*>(Samples.GetData()),Samples.Num()*sizeof(float));
        bool Saved=FFileHelper::SaveArrayToFile(Raw,*RawPath);
        TArray<int16> Pcm;Pcm.Reserve(Samples.Num());
        for(float Sample:Samples)Pcm.Add(static_cast<int16>(FMath::Clamp(FMath::RoundToInt(Sample*32768.f),-32768,32767)));
        TArray<uint8> Wav;
        if(NumChannels && SampleRate)SerializeWaveFile(Wav,reinterpret_cast<const uint8*>(Pcm.GetData()),Pcm.Num()*sizeof(int16),NumChannels,SampleRate);
        Saved=Saved && !Wav.IsEmpty() && FFileHelper::SaveArrayToFile(Wav,*WavPath);
        O->SetBoolField(TEXT("files_saved"),Saved);O->SetStringField(TEXT("float_path"),RawPath);O->SetStringField(TEXT("wav_path"),WavPath);
        O->SetStringField(TEXT("float_sha1"),Hash(Raw.GetData(),Raw.Num()));O->SetStringField(TEXT("wav_sha1"),Hash(Wav.GetData(),Wav.Num()));
        O->SetStringField(TEXT("wav_conversion"),TEXT("PCM16 convenience copy; raw f32 is the original callback data"));
        TArray<TSharedPtr<FJsonValue>> B;
        for(const auto& Block:Blocks){auto V=MakeShared<FJsonObject>();V->SetNumberField(TEXT("sample_offset"),Block.At);
            V->SetNumberField(TEXT("samples"),Block.Count);V->SetNumberField(TEXT("audio_clock"),Block.Clock);B.Add(MakeShared<FJsonValueObject>(V));}
        O->SetArrayField(TEXT("blocks"),B);return O;
    }
    double Rms(int32 Begin,int32 End) const
    {
        FScopeLock Lock(&Mutex);Begin=FMath::Clamp(Begin,0,Samples.Num());End=FMath::Clamp(End,Begin,Samples.Num());
        double Sum=0.;for(int32 I=Begin;I<End;++I)Sum+=double(Samples[I])*Samples[I];
        return End>Begin?FMath::Sqrt(Sum/(End-Begin)):0.;
    }
    double ActiveDuration(int32 Begin,int32 End) const
    {
        FScopeLock Lock(&Mutex);if(!NumChannels)return 0.;
        Begin=FMath::Clamp(Begin,0,Samples.Num());End=FMath::Clamp(End,Begin,Samples.Num());int32 First=-1,Last=-1;
        for(int32 I=Begin;I<End;++I)if(FMath::Abs(Samples[I])>1.e-5f){if(First<0)First=I/NumChannels;Last=I/NumChannels;}
        return First<0?0.:double(Last-First+1)/SampleRate;
    }
    double PeriodCorrelation(int32 Begin,int32 End,double PeriodSeconds) const
    {
        FScopeLock Lock(&Mutex);if(!NumChannels)return 0.;
        Begin=FMath::Clamp(Begin,0,Samples.Num())/NumChannels;End=FMath::Clamp(End,0,Samples.Num())/NumChannels;
        const int32 Expected=FMath::RoundToInt(PeriodSeconds*SampleRate);double Best=-1.;
        for(int32 Lag=FMath::Max(1,Expected-2);Lag<=Expected+2;++Lag)
        {double Dot=0.,A=0.,B=0.;for(int32 I=Begin;I+Lag<End;++I)for(int32 C=0;C<NumChannels;++C)
            {const double X=Samples[I*NumChannels+C],Y=Samples[(I+Lag)*NumChannels+C];Dot+=X*Y;A+=X*X;B+=Y*Y;}
         if(A>1.e-12 && B>1.e-12)Best=FMath::Max(Best,Dot/FMath::Sqrt(A*B));}
        return Best;
    }
private:
    const USoundSubmix* Owner=nullptr;FString Name;
    mutable FCriticalSection Mutex;TArray<float> Samples;TArray<FBlock> Blocks;
    int32 NumChannels=0,SampleRate=0;bool Stopped=false;FString Error;
};

constexpr int32 Steps=10;
const TCHAR* Names[Steps]={TEXT("silence"),TEXT("finite_two_A"),TEXT("loop_A"),TEXT("gate_off_keeps_A"),TEXT("both_A_B"),
    TEXT("stop0_keeps_B"),TEXT("stop1_silence"),TEXT("restart_A_B"),TEXT("stop1_keeps_A"),TEXT("stop0_silence")};
const double Durations[Steps]={.3,.65,.75,.75,1.45,1.45,.4,1.45,.75,.4};

class FProbe final : public IAutomationLatentCommand
{
public:
    explicit FProbe(FAutomationTestBase* InTest):Test(InTest){}
    ~FProbe(){Cleanup();}
    bool Update() override
    {
        if(!Started)
        {Started=true;StartedWall=FPlatformTime::Seconds();if(!Begin()){Finish();return true;}return false;}
        if(FPlatformTime::Seconds()-StartedWall>25.)
        {Fail(TEXT("No bounded real mixer completion; output unavailable or callbacks not advancing"));Finish();return true;}
        for(const auto& T:Taps)if(T.IsValid() && !T->Failure().IsEmpty()){Fail(T->Failure());Finish();return true;}
        if(!RenderMixer()){Finish();return true;}
        if(!Taps[0]->Count() || !Taps[1]->Count() || !Taps[2]->Count())return false;
        if(Step<0){if(!Next()){Finish();return true;}return false;}
        for(int32 I=0;I<3;++I)if(Taps[I]->SecondsSince(Marks[I])<Durations[Step])return false;
        EndStep();if(!Next()){Finish();return true;}return false;
    }
private:
    void Fail(const FString& Message){Failed=true;Test->AddError(Message);Report->SetStringField(TEXT("error"),Message);}
    bool Begin()
    {
        FString Error;
        if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){Fail(Error);return false;}
        const auto& RawEntries=Assets.Data()->GetObjectField(TEXT("source_chunks"))->GetArrayField(TEXT("fdother"));
        FString Relative;for(const auto& Row:RawEntries)if(Row->AsObject()->GetIntegerField(TEXT("id"))==31)Relative=Row->AsObject()->GetStringField(TEXT("path"));
        TArray<uint8> Bank;
        if(Relative.IsEmpty() || !FFileHelper::LoadFileToArray(Bank,*(Assets.Root()/Relative)) || Bank.Num()<22)
        {Fail(TEXT("Original FDOTHER31 payload is unavailable"));return false;}
        const char* Expected[2]={"54ea7096e2ee46c9e2097e2499ff01c0e0557f73","5d1c38f245b39f82a4fefc3095c782f1902e38a2"};
        for(int32 I=0;I<2;++I)
        {const int32 Sub=I+2;const uint32 A=Read32(Bank.GetData()+6+4*Sub),B=Read32(Bank.GetData()+10+4*Sub);
         if(B<A || B>static_cast<uint32>(Bank.Num())){Fail(TEXT("Original sample offsets leave bank31"));return false;}
         Inputs[I].Append(Bank.GetData()+A,B-A);
         if(Hash(Inputs[I].GetData(),Inputs[I].Num())!=ANSI_TO_TCHAR(Expected[I])){Fail(TEXT("Original sample payload hash changed"));return false;}}
        Directory=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Checks/audio-output35")/FGuid::NewGuid().ToString(EGuidFormats::Digits));
        if(!IFileManager::Get().MakeDirectory(*Directory,true)){Fail(TEXT("Cannot create fresh audio-output directory"));return false;}
        Report->SetStringField(TEXT("directory"),Directory);
        auto* Manager=FAudioDeviceManager::Get();
        if(!Manager){Fail(TEXT("A real UE AudioMixer manager is required"));return false;}
        bool ExistingNrt=false;
        Manager->IterateOverAllDevices([&](Audio::FDeviceId,FAudioDevice* D){ExistingNrt|=D->IsNonRealtime();});
        if(ExistingNrt){Fail(TEXT("Another non-realtime renderer is active; do not change its automatic rendering environment"));return false;}
        if(!FModuleManager::LoadModulePtr<IModuleInterface>(TEXT("NonRealtimeAudioRenderer")))
        {Fail(TEXT("The installed UE NonRealtimeAudioRenderer module is required"));return false;}
        AutoRender=IConsoleManager::Get().FindConsoleVariable(TEXT("au.nrt.RenderEveryTick"));
        AppVolumeCvar=IConsoleManager::Get().FindConsoleVariable(TEXT("au.DisableAppVolume"));
        if(!AutoRender || !AppVolumeCvar){Fail(TEXT("Original mixer environment CVars are unavailable"));return false;}
        AutoRenderBefore=AutoRender->GetString();AutoRenderFlagsBefore=AutoRender->GetFlags();
        AppVolumeBefore=AppVolumeCvar->GetString();AppVolumeFlagsBefore=AppVolumeCvar->GetFlags();
        if((AutoRenderFlagsBefore&ECVF_SetByMask)>ECVF_SetByTemp)
        {Fail(TEXT("An explicit console setting outranks the scoped NRT test override"));return false;}
        AutoRenderTag=FName(*(TEXT("Fd2AudioOutput35_")+FGuid::NewGuid().ToString(EGuidFormats::Digits)));
        // Temp is UE's tagged ARRAY priority. Unset removes only this unique
        // entry and reveals the exact existing value/priority/tag history.
        AutoRender->Set(0,ECVF_SetByTemp,AutoRenderTag);AutoRenderChanged=true;
        if(AutoRender->GetInt()!=0 || (AutoRender->GetFlags()&ECVF_SetByMask)!=ECVF_SetByTemp)
        {Fail(TEXT("Cannot isolate manual non-realtime rendering with a scoped CVar entry"));return false;}
        // Do not create/play on the editor hardware device, select a device, or
        // change focus. This world receives a separately owned CPU AudioMixer.
        auto Init=UWorld::InitializationValues().InitializeScenes(false).AllowAudioPlayback(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).SetTransactional(false);
        World.Reset(UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init));
        if(!World.IsValid()){Fail(TEXT("Cannot create the isolated mixer test world"));return false;}
        FAudioDeviceParams Params;Params.AssociatedWorld=World.Get();Params.Scope=EAudioDeviceScope::Unique;
        Params.bIsNonRealtime=true;Params.BufferSizeOverride=256;
        //The stock NRT platform captures this read-only value at InitializeHardware.
        //Its automatic consumer is needed again during private-device Teardown.
        NrtInitializationDelta=FApp::GetDeltaTime();
        if(!FMath::IsFinite(NrtInitializationDelta) || NrtInitializationDelta<=0.)
        {Fail(TEXT("NRT initialization needs a positive engine delta for its stock teardown consumer"));return false;}
        Report->SetNumberField(TEXT("nrt_initialization_delta_seconds"),NrtInitializationDelta);
        Device=Manager->RequestAudioDevice(Params);
        if(!Device.IsValid() || !Device->IsNonRealtime() || Device->DeviceID==Manager->GetMainAudioDeviceID())
        {Fail(TEXT("A distinct non-realtime AudioMixer device is required"));return false;}
        World->SetAudioDevice(Device);World->bAllowAudioPlayback=true;
        Mixer=FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(World.Get());
        if(!Mixer || !Mixer->GetAudioMixerPlatform() || !Mixer->GetAudioMixerPlatform()->IsNonRealtime() ||
           Mixer->GetAudioMixerPlatform()->GetPlatformApi()!=TEXT("NonRealtime"))
        {Fail(TEXT("Test device is not the verified hardware-free non-realtime platform"));return false;}
        Platform=static_cast<Audio::FMixerPlatformNonRealtime*>(Mixer->GetAudioMixerPlatform());
        Device->SetDeviceMuted(false); // This private device only; never SetActiveDevice/SetSoloDevice.
        Audio.Reset(NewObject<UFd2DosAudio>(World.Get()));Audio->Initialize(Assets.Root(),Assets.Manifest());Audio->SetVolume(.25f);
        Report->SetStringField(TEXT("scope"),TEXT("Actual UE non-realtime AudioMixer submix callbacks through the original UFd2DosAudio PCM sources. Preview gain bypasses background primary volume for these test voices only. No hardware, system or microphone route."));
        Report->SetStringField(TEXT("audio_platform"),Mixer->GetAudioMixerPlatform()->GetPlatformApi());
        Report->SetBoolField(TEXT("unique_nonrealtime_device"),true);
        Report->SetBoolField(TEXT("hardware_output_connected"),false);
        Report->SetNumberField(TEXT("editor_main_device_id"),Manager->GetMainAudioDeviceID());
        Report->SetStringField(TEXT("gain_environment"),TEXT("FActiveSound.bIsPreviewSound on this test's new components only; FMixerSource::UpdateVolume skips PrimaryVolume. UFd2 volume and all PCM/gate/loop assertions unchanged."));
        Report->SetNumberField(TEXT("device_id"),Device->DeviceID);Report->SetNumberField(TEXT("device_sample_rate"),Device->GetSampleRate());
        Report->SetNumberField(TEXT("application_volume"),FApp::GetVolumeMultiplier());
        Report->SetNumberField(TEXT("unfocused_volume"),FApp::GetUnfocusedVolumeMultiplier());
        // Finish the UObject graph before audio-thread registration reads its links.
        for(int32 I=0;I<3;++I)
        {Mixes[I].Reset(NewObject<USoundSubmix>(GetTransientPackage(),NAME_None,RF_Transient));
         Mixes[I]->bAutoDisable=false; // Silent tail must still render; no sample/gain/device change.
         if(I>0)Mixes[I]->SetParentSubmix(Mixes[0].Get(),false);
         const FString Name=I==0?TEXT("mixed"):FString::Printf(TEXT("channel%d"),I-1);
         Taps[I]=MakeShared<FTap,ESPMode::ThreadSafe>(Mixes[I].Get(),Name);}
        for(int32 I=0;I<3;++I)
        {Device->RegisterSoundSubmix(Mixes[I].Get(),true);
         Device->RegisterSubmixBufferListener(Taps[I].ToSharedRef(),*Mixes[I].Get());}
        if(!Audio->SetDevelopmentSourceSubmix(0,Mixes[1].Get()) || !Audio->SetDevelopmentSourceSubmix(1,Mixes[2].Get()))
        {Fail(TEXT("Cannot route idle dedicated test channels"));return false;}
        Report->SetStringField(TEXT("sample_rate_contract"),TEXT("Existing PlaySourceRawPcm original unsigned8 mono11025; WAV catalog metadata is not used"));
        Report->SetNumberField(TEXT("A_samples"),Inputs[0].Num());Report->SetNumberField(TEXT("B_samples"),Inputs[1].Num());
        for(int32 I=0;I<2;++I)if(!FFileHelper::SaveArrayToFile(Inputs[I],*(Directory/(I?TEXT("input-B.u8"):TEXT("input-A.u8")))))
        {Fail(TEXT("Original input evidence could not be saved"));return false;}
        Report->SetStringField(TEXT("A_sha1"),Hash(Inputs[0].GetData(),Inputs[0].Num()));
        Report->SetStringField(TEXT("B_sha1"),Hash(Inputs[1].GetData(),Inputs[1].Num()));
        Test->AddInfo(TEXT("Actual mixer output evidence directory: ")+Directory);return true;
    }
    bool Next()
    {
        if(++Step==Steps)return false;
        for(int32 I=0;I<3;++I)Marks[I]=Taps[I]->Count();
        auto Raw=[&](int32 Which,int32 Loops,int32 Channel){return Audio->PlaySourceRawPcm(World.Get(),Inputs[Which],Loops,Channel);};
        bool Ok=true;TArray<uint8> Empty;
        switch(Step)
        {
        case 1:Ok=Raw(0,2,0);break;
        case 2:Ok=Raw(0,0,0);break;
        case 3:Audio->SetEffectsEnabled(false);Ok=Raw(1,0,1) && Audio->PlaySourceEffect(World.Get(),31,-1,1,0);break;
        case 4:Audio->SetEffectsEnabled(true);Ok=Raw(1,0,1);break;
        case 5:Ok=Audio->PlaySourceEffect(World.Get(),31,-1,1,0);break;
        case 6:Ok=Audio->PlaySourceRawPcm(World.Get(),Empty,1,1);break;
        case 7:Ok=Raw(0,0,0) && Raw(1,0,1);break;
        case 8:Ok=Audio->PlaySourceEffect(World.Get(),31,-1,1,1);break;
        case 9:Ok=Audio->PlaySourceRawPcm(World.Get(),Empty,1,0);break;
        }
        if(!Ok){Fail(Audio->Diagnostics()->GetStringField(TEXT("error")));return false;}
        // Same spawned game voices and buffers. Only the documented editor
        // preview gain branch is selected before their first mixer Update.
        //Diagnostics owns the array. Keep its shared object alive through the
        //entire range loop; C++20 does not extend this temporary owner lifetime.
        const auto Diagnostics=Audio->Diagnostics();
        for(const auto& Entry:Diagnostics->GetArrayField(TEXT("source_sample_channels")))
        {
            const uint64 Id=static_cast<uint64>(Entry->AsObject()->GetNumberField(TEXT("component_id")));
            if(!Id || PreviewComponents.Contains(Id))continue;
            PreviewComponents.Add(Id);
            Device->SendCommandToActiveSounds(Id,[this](FActiveSound& Sound){Sound.bIsPreviewSound=true;++PreviewVoices;});
        }
        FlushAudioThread();
        if(PreviewVoices!=PreviewComponents.Num())
        {Fail(TEXT("The isolated preview gain edit did not reach every real ActiveSound"));return false;}
        return true;
    }
    void FlushAudioThread()
    {FAudioCommandFence Fence;Fence.BeginFence();Fence.Wait();}
    bool RenderMixer()
    {
        if(!Mixer || !Platform || !AutoRender || AutoRender->GetInt()!=0)
        {Fail(TEXT("Isolated non-realtime mixer environment changed during capture"));return false;}
        const double Before=FPlatformTime::Seconds();
        Mixer->Update(true);FlushAudioThread();
        const double AfterUpdate=FPlatformTime::Seconds();
        //Official MRQ: Update -> RenderAudio. NRT has no concurrent renderer;
        //pre-render Flush waits on an event that only this call can trigger.
        Platform->RenderAudio(.02);RenderedSeconds+=.02;++RenderCalls;
        const double AfterRender=FPlatformTime::Seconds();
        UpdateFenceSeconds+=AfterUpdate-Before;RenderWorkSeconds+=AfterRender-AfterUpdate;
        MaxPumpSeconds=FMath::Max(MaxPumpSeconds,AfterRender-Before);
        Report->SetBoolField(TEXT("last_private_device_muted"),Device->IsAudioDeviceMuted());
        Report->SetNumberField(TEXT("last_primary_volume"),Device->GetPrimaryVolume());
        return true;
    }
    void EndStep()
    {
        auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("name"),Names[Step]);
        TArray<TSharedPtr<FJsonValue>> Ranges;double Values[3]={};
        for(int32 I=0;I<3;++I)
        {const int32 End=Taps[I]->Count(),Late=Marks[I]+(End-Marks[I])*2/3;Values[I]=Taps[I]->Rms(Late,End);
         auto V=MakeShared<FJsonObject>();V->SetNumberField(TEXT("begin_sample"),Marks[I]);V->SetNumberField(TEXT("end_sample"),End);
         V->SetNumberField(TEXT("late_begin_sample"),Late);V->SetNumberField(TEXT("late_rms"),Values[I]);Ranges.Add(MakeShared<FJsonValueObject>(V));}
        Row->SetArrayField(TEXT("ranges_mixed_ch0_ch1"),Ranges);Row->SetObjectField(TEXT("voice_diagnostics_not_the_acceptance"),Audio->Diagnostics());
        const bool Want0=Step==2 || Step==3 || Step==4 || Step==7 || Step==8;
        const bool Want1=Step==4 || Step==5 || Step==7;
        const bool Want[3]={Want0||Want1,Want0,Want1};
        for(int32 I=0;I<3;++I)
        {const bool Match=Want[I]?Values[I]>1.e-5:Values[I]<1.e-7;
         if(!Match)Fail(FString::Printf(TEXT("%s actual submix%d RMS %.9g contradicts expected %s"),Names[Step],I,Values[I],Want[I]?TEXT("PCM"):TEXT("silence")));}
        if(Step==1)
        {const double Duration=Taps[1]->ActiveDuration(Marks[1],Taps[1]->Count()),Expected=2.*Inputs[0].Num()/11025.;
         Row->SetNumberField(TEXT("observed_nonzero_duration"),Duration);Row->SetNumberField(TEXT("expected_two_loops_seconds"),Expected);
         if(FMath::Abs(Duration-Expected)>.020)Fail(FString::Printf(TEXT("Finite2 actual duration %.6f differs from original11025 duration %.6f"),Duration,Expected));}
        if(Step==2 || Step==3 || Step==8)
        {const int32 End=Taps[1]->Count(),Begin=Marks[1]+(End-Marks[1])/3;
         const double Correlation=Taps[1]->PeriodCorrelation(Begin,End,Inputs[0].Num()/11025.);
         Row->SetNumberField(TEXT("A_original_period_correlation"),Correlation);
         if(Correlation<.97)Fail(FString::Printf(TEXT("%s actual PCM is not the original11025Hz repeated period (%.6f)"),Names[Step],Correlation));}
        if(Step==4 || Step==5 || Step==7)
        {const int32 End=Taps[2]->Count(),Begin=Marks[2]+(End-Marks[2])/3;
         const double Correlation=Taps[2]->PeriodCorrelation(Begin,End,Inputs[1].Num()/11025.);
         Row->SetNumberField(TEXT("B_original_period_correlation"),Correlation);
         if(Correlation<.97)Fail(FString::Printf(TEXT("%s channel1 PCM lacks B's original period (%.6f)"),Names[Step],Correlation));}
        Observations.Add(MakeShared<FJsonValueObject>(Row));
    }
    void Finish()
    {
        for(auto& Tap:Taps)if(Tap.IsValid())Tap->Freeze();
        if(!Directory.IsEmpty())
        {TArray<TSharedPtr<FJsonValue>> Captures;
         for(const auto& Tap:Taps)if(Tap.IsValid()){auto Saved=Tap->Save(Directory);if(!Saved->GetBoolField(TEXT("files_saved")))Fail(TEXT("Actual callback files could not be saved"));Captures.Add(MakeShared<FJsonValueObject>(Saved));}
         Report->SetArrayField(TEXT("captures"),Captures);Report->SetArrayField(TEXT("steps"),Observations);
         Report->SetNumberField(TEXT("manual_render_seconds"),RenderedSeconds);
         Report->SetNumberField(TEXT("manual_render_calls"),RenderCalls);
         Report->SetNumberField(TEXT("update_fence_wall_seconds"),UpdateFenceSeconds);
         Report->SetNumberField(TEXT("render_work_wall_seconds"),RenderWorkSeconds);
         Report->SetNumberField(TEXT("max_manual_pump_wall_seconds"),MaxPumpSeconds);
         Report->SetStringField(TEXT("manual_pump_order"),TEXT("Mixer.Update(true) -> audio command fence -> NRT.RenderAudio(0.02); no pre-render flush"));
         Report->SetNumberField(TEXT("preview_voices_applied"),PreviewVoices);
         Cleanup(); // The receipt below includes actual restoration, including failures.
         Report->SetBoolField(TEXT("ok"),!Failed && Step==Steps);Report->SetBoolField(TEXT("hardware_listening_accepted"),false);
         Report->SetBoolField(TEXT("system_or_microphone_captured"),false);
         if(!FFileHelper::SaveStringToFile(Json(Report),*(Directory/TEXT("report.json"))))
             Fail(TEXT("Actual callback report could not be saved"));}
        Cleanup();
    }
    void Cleanup()
    {
        if(Cleaned)return;Cleaned=true;
        if(Audio.IsValid())Audio->Stop();
        if(Device.IsValid())for(int32 I=2;I>=0;--I)if(Mixes[I].IsValid())
        {if(Taps[I].IsValid()){Taps[I]->Freeze();Device->UnregisterSubmixBufferListener(Taps[I].ToSharedRef(),*Mixes[I].Get());}
         Device->UnregisterSoundSubmix(Mixes[I].Get(),false);}
        //Captures are frozen and strong source/submix/listener owners are still
        //alive. Enable the stock consumer only on our existing tagged override:
        //UpdateHardware now renders before Flush, including in device Teardown.
        //Do not restore/remove the tag until that device has been destroyed.
        if(Mixer && Platform && AutoRenderChanged)
        {
            AutoRender->Set(1,ECVF_SetByTemp,AutoRenderTag);
            if(AutoRender->GetInt()!=1)
                Fail(TEXT("Owned NRT cleanup override did not enable its stock consumer"));
            Report->SetStringField(TEXT("cleanup_pump_mode"),TEXT("Frozen taps; owned RenderEveryTick tag=1 through UpdateHardware/Teardown, then exact tag removal"));
            Mixer->Update(true);
        }
        FlushAudioThread();if(Mixer)Mixer->FlushAudioRenderingCommands(true);
        for(auto& T:Taps)T.Reset();for(auto& M:Mixes)M.Reset();Audio.Reset();
        if(World.IsValid())World->SetAudioDevice(FAudioDeviceHandle());
        Device=FAudioDeviceHandle();Mixer=nullptr;Platform=nullptr;
        if(World.IsValid()){World->DestroyWorld(false);World.Reset();}
        if(AutoRenderChanged)
        {
            AutoRender->Unset(ECVF_SetByTemp,AutoRenderTag);
            const bool Restored=AutoRender->GetString()==AutoRenderBefore && AutoRender->GetFlags()==AutoRenderFlagsBefore;
            Report->SetStringField(TEXT("nrt_auto_render_before"),AutoRenderBefore);
            Report->SetStringField(TEXT("nrt_auto_render_after"),AutoRender->GetString());
            Report->SetNumberField(TEXT("nrt_auto_render_flags_before"),static_cast<uint32>(AutoRenderFlagsBefore));
            Report->SetNumberField(TEXT("nrt_auto_render_flags_after"),static_cast<uint32>(AutoRender->GetFlags()));
            Report->SetStringField(TEXT("nrt_auto_render_temporary_tag"),AutoRenderTag.ToString());
            Report->SetStringField(TEXT("nrt_auto_render_restore_method"),TEXT("Unset(ECVF_SetByTemp, uniqueTag); existing history entries untouched"));
            Report->SetBoolField(TEXT("nrt_auto_render_restored"),Restored);
            const bool AppUntouched=AppVolumeCvar && AppVolumeCvar->GetString()==AppVolumeBefore && AppVolumeCvar->GetFlags()==AppVolumeFlagsBefore;
            Report->SetStringField(TEXT("disable_app_volume_before"),AppVolumeBefore);
            Report->SetStringField(TEXT("disable_app_volume_after"),AppVolumeCvar?AppVolumeCvar->GetString():FString());
            Report->SetNumberField(TEXT("disable_app_volume_flags_before"),static_cast<uint32>(AppVolumeFlagsBefore));
            Report->SetNumberField(TEXT("disable_app_volume_flags_after"),AppVolumeCvar?static_cast<uint32>(AppVolumeCvar->GetFlags()):0);
            Report->SetBoolField(TEXT("disable_app_volume_unchanged"),AppUntouched);
            Report->SetBoolField(TEXT("persistent_settings_written"),false);
            Report->SetBoolField(TEXT("focus_or_system_device_changed"),false);
            if(!Restored || !AppUntouched)Fail(TEXT("The isolated audio test environment did not restore its original CVar state"));
            AutoRenderChanged=false;
        }
    }
    FAutomationTestBase* Test=nullptr;FFd2DosAssets Assets;
    TStrongObjectPtr<UWorld> World;TStrongObjectPtr<UFd2DosAudio> Audio;TStrongObjectPtr<USoundSubmix> Mixes[3];
    FAudioDeviceHandle Device;TSharedPtr<FTap,ESPMode::ThreadSafe> Taps[3];TArray<uint8> Inputs[2];
    TSharedRef<FJsonObject> Report=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Observations;
    FString Directory;int32 Step=-1,Marks[3]={};bool Started=false,Failed=false;double StartedWall=0.;
    Audio::FMixerDevice* Mixer=nullptr;Audio::FMixerPlatformNonRealtime* Platform=nullptr;
    IConsoleVariable* AutoRender=nullptr;IConsoleVariable* AppVolumeCvar=nullptr;
    FString AutoRenderBefore,AppVolumeBefore;EConsoleVariableFlags AutoRenderFlagsBefore=ECVF_Default,AppVolumeFlagsBefore=ECVF_Default;
    bool AutoRenderChanged=false,Cleaned=false;double RenderedSeconds=0.;
    double NrtInitializationDelta=0.,UpdateFenceSeconds=0.,RenderWorkSeconds=0.,MaxPumpSeconds=0.;int32 RenderCalls=0;
    FName AutoRenderTag=NAME_None;TSet<uint64> PreviewComponents;int32 PreviewVoices=0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2ActualAudioMixerOutputTest,"Fd2.Dos.ActualAudioMixerOutput",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2ActualAudioMixerOutputTest::RunTest(const FString&)
{
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<Fd2Output32::FProbe>(this));
    return true;
}
#endif

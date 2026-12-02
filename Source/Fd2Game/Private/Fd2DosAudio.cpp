#include "Fd2DosAudio.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Sound/SoundWaveProcedural.h"
#include "Sound/SoundGenerator.h"
#if !UE_BUILD_SHIPPING
#include "Sound/SoundSubmix.h"
#endif

namespace
{
uint16 Read16(const uint8* P) { return P[0] | static_cast<uint16>(P[1])<<8; }
uint32 Read32(const uint8* P) { return Read16(P) | static_cast<uint32>(Read16(P+2))<<16; }
class FFd2PcmGenerator final : public ISoundGenerator
{
public:
    FFd2PcmGenerator(TSharedPtr<const TArray<uint8>,ESPMode::ThreadSafe> Data,int32 Loops,int32 Channels)
        : Pcm(MoveTemp(Data)),RemainingLoops(Loops),ChannelCount(Channels) {}
    int32 OnGenerateAudio(float* Out,int32 Count) override
    {
        FMemory::Memzero(Out,Count*sizeof(float));
        if(!Pcm || Pcm->IsEmpty()) return Count;
        const int32 Samples=Pcm->Num()/2;
        for(int32 I=0;I<Count;++I)
        {
            if(Cursor==Samples) { if(RemainingLoops==1) break; if(RemainingLoops>1)--RemainingLoops; Cursor=0; }
            Out[I]=static_cast<int16>(Read16(Pcm->GetData()+Cursor*2))/32768.f; ++Cursor;
        }
        return Count;
    }
    bool IsFinished() const override { return !Pcm || Pcm->IsEmpty() || (RemainingLoops==1 && Cursor>=Pcm->Num()/2); }
    int32 GetNumChannels() const override { return ChannelCount; }
private:
    TSharedPtr<const TArray<uint8>,ESPMode::ThreadSafe> Pcm;
    int32 RemainingLoops=1;
    int32 Cursor=0,ChannelCount=1;
};
bool Decode(const TArray<uint8>& Bytes,TArray<uint8>& Pcm,int32& Rate,int32& Channels)
{
    if(Bytes.Num()<12 || FMemory::Memcmp(Bytes.GetData(),"RIFF",4) || FMemory::Memcmp(Bytes.GetData()+8,"WAVE",4)) return false;
    uint16 Format=0,Bits=0; int64 Offset=12; const uint8* Data=nullptr; int32 Size=0;
    while(Offset+8<=Bytes.Num())
    {
        const uint8* Header=Bytes.GetData()+Offset; const uint32 Length=Read32(Header+4); Offset+=8;
        if(Length>Bytes.Num()-Offset) return false;
        const uint8* Body=Bytes.GetData()+Offset;
        if(!FMemory::Memcmp(Header,"fmt ",4) && Length>=16)
        { Format=Read16(Body); Channels=Read16(Body+2); Rate=Read32(Body+4); Bits=Read16(Body+14); }
        else if(!FMemory::Memcmp(Header,"data",4)) { Data=Body; Size=Length; }
        Offset+=Length+(Length&1);
    }
    if(Format!=1 || !Data || Size<=0 || Channels<1 || Channels>2 || Rate<4000 || Rate>192000 || (Bits!=8 && Bits!=16) || Size%(Channels*(Bits/8))) return false;
    if(Bits==16) Pcm.Append(Data,Size);
    else
    {
        Pcm.SetNumUninitialized(Size*2);
        for(int32 I=0;I<Size;++I)
        { const int16 Sample=(static_cast<int32>(Data[I])-128)*256; Pcm[I*2]=Sample&255; Pcm[I*2+1]=(static_cast<uint16>(Sample)>>8)&255; }
    }
    return true;
}
}

void UFd2DosPcmWave::SetPcm(TArray<uint8>&& Bytes,int32 LoopCount)
{ Pcm=MakeShared<TArray<uint8>,ESPMode::ThreadSafe>(MoveTemp(Bytes)); RepeatCount=LoopCount; }
ISoundGeneratorPtr UFd2DosPcmWave::CreateSoundGenerator(const FSoundGeneratorInitParams& Params)
{ return MakeShared<FFd2PcmGenerator,ESPMode::ThreadSafe>(Pcm,RepeatCount,NumChannels); }

void UFd2DosAudio::Initialize(const FString& Root,const TSharedPtr<FJsonObject>& Catalog)
{
    RootDirectory=Root; Entries.Empty(); EffectRefs.Empty();
    SourceComponents.SetNum(2); SourceWaves.SetNum(2); SourceKeys.SetNum(2);
    const TArray<TSharedPtr<FJsonValue>>* Audio=nullptr;
    if(!Catalog || !Catalog->TryGetArrayField(TEXT("audio"),Audio)) { LastError=TEXT("Missing audio catalog"); return; }
    for(const auto& V:*Audio)
    {
        auto O=V->AsObject(); if(!O) continue; FString Key; if(!O->TryGetStringField(TEXT("key"),Key)) continue;
        Entries.Add(Key,O); const TArray<TSharedPtr<FJsonValue>>* Refs=nullptr;
        if(O->TryGetArrayField(TEXT("refs"),Refs)) for(const auto& Ref:*Refs)
        { auto R=Ref->AsObject(); if(R) EffectRefs.Add(FIntPoint(R->GetIntegerField(TEXT("chunk")),R->GetIntegerField(TEXT("sub"))),Key); }
    }
}
USoundWaveProcedural* UFd2DosAudio::LoadWave(const FString& Key,int32 LoopCount,bool Music)
{
    const auto* O=Entries.Find(Key); FString Path;
    if(!O || !(*O)->TryGetStringField(TEXT("path"),Path)) { LastError=TEXT("Unknown sound: ")+Key; return nullptr; }
    TArray<uint8> Bytes,Pcm; int32 Rate=0,Channels=0;
    if(!FFileHelper::LoadFileToArray(Bytes,*FPaths::Combine(RootDirectory,Path)) || !Decode(Bytes,Pcm,Rate,Channels))
    { LastError=TEXT("Invalid PCM WAVE: ")+Key; return nullptr; }
    auto* Wave=NewObject<UFd2DosPcmWave>(this);
    Wave->SetSampleRate(Rate); Wave->NumChannels=Channels; Wave->bLooping=LoopCount==0;
    Wave->Duration=LoopCount==0 ? INDEFINITELY_LOOPING_DURATION : static_cast<float>(Pcm.Num())*LoopCount/(Rate*Channels*2);
    Wave->SoundGroup=Music ? SOUNDGROUP_Music : SOUNDGROUP_Effects;
    Wave->VirtualizationMode=EVirtualizationMode::PlayWhenSilent;
    // USoundWaveProcedural pads an exhausted queue forever. The generator gives
    // the mixer a real EOF after the final source sample, without a wall timer.
    Wave->SetPcm(MoveTemp(Pcm),LoopCount); LastError.Empty(); return Wave;
}
bool UFd2DosAudio::PlayMusic(UObject* Context,int32 Span,bool Loop)
{
    if(Span==MusicSpan && IsValid(MusicComponent) && MusicComponent->IsPlaying()) return true;
    if(Span>=0)return PlaySourceMusic(Context,Span,Loop?0:1,127,0,MusicClockSeconds);
    if(MusicComponent) { MusicComponent->Stop(); MusicComponent->DestroyComponent(); }
    MusicComponent=nullptr;MusicWave=nullptr;MusicSpan=Span;
    MusicFadeActive=false;MusicGain=MusicFadeFromGain=MusicFadeToGain=1.f;MusicFadeDurationSeconds=0.;
    return true;
}
bool UFd2DosAudio::PlaySourceMusic(UObject* Context,int32 Span,int32 LoopCount,int32 TargetVolume,int32 FadeMilliseconds,double SourceSeconds)
{
    if(Span<0 || LoopCount<0 || TargetVolume<0 || TargetVolume>127 || FadeMilliseconds<0 ||
       !FMath::IsFinite(SourceSeconds) || SourceSeconds<0.)
    {LastError=TEXT("Invalid original music presentation request");return false;}
    // A request here is a new388A7 sequence, even if the previous voice has
    // the same PCM key. The original230BF gate belongs to Story alone.
    if(MusicComponent) { MusicComponent->Stop(); MusicComponent->DestroyComponent(); }
    MusicComponent=nullptr;MusicWave=nullptr;MusicSpan=Span;MusicLoopCount=LoopCount;
    MusicFadeActive=false;MusicGain=MusicFadeFromGain=MusicFadeToGain=FadeMilliseconds>0?0.f:TargetVolume/127.f;
    MusicFadeDurationSeconds=0.;
    SetSourceMusicVolume(TargetVolume,FadeMilliseconds,SourceSeconds);
    const FString Key=FString::Printf(TEXT("music/%d"),Span);
    if(!Entries.Contains(Key)) {LastError.Empty();return true;} // Original FDMUS separators are silence.
    MusicWave=LoadWave(Key,LoopCount,true);if(!MusicWave)return false;
    MusicComponent=UGameplayStatics::SpawnSound2D(Context,MusicWave,MusicEnabled?Volume*MusicGain:0.f,1,0,nullptr,false,false);
    if(!MusicComponent) {LastError=TEXT("Audio device did not create a source");return false;}
    ++PlayCount;return true;
}
void UFd2DosAudio::UpdateMusicGain()
{
    //Retain the previous envelope even after its observed completion: a
    //subframe source callback can still begin before that endpoint.
    const double Elapsed=FMath::Max(0.,MusicClockSeconds-MusicFadeStartedSeconds);
    const double Fraction=MusicFadeDurationSeconds>0.?FMath::Clamp(Elapsed/MusicFadeDurationSeconds,0.,1.):1.;
    MusicGain=FMath::Lerp(MusicFadeFromGain,MusicFadeToGain,static_cast<float>(Fraction));
    MusicFadeActive=Fraction<1.;
    if(MusicComponent)MusicComponent->SetVolumeMultiplier(MusicEnabled?Volume*MusicGain:0.f);
}
void UFd2DosAudio::SetSourceMusicVolume(int32 TargetVolume,int32 Milliseconds,double SourceSeconds)
{
    // A native caller can cross its boundary inside a coarse engine tick.
    // Evaluate the old envelope at that instant before applying the new one.
    const double ObservedSeconds=MusicClockSeconds;
    MusicClockSeconds=SourceSeconds;UpdateMusicGain();MusicFadeFromGain=MusicGain;
    MusicFadeToGain=FMath::Clamp(TargetVolume,0,127)/127.f;
    MusicFadeStartedSeconds=SourceSeconds;MusicFadeDurationSeconds=FMath::Max(0,Milliseconds)/1000.;
    MusicFadeActive=true;MusicClockSeconds=FMath::Max(ObservedSeconds,SourceSeconds);UpdateMusicGain();
}
void UFd2DosAudio::FadeMusic(int32 Milliseconds,double SourceSeconds)
{
    if(!IsValid(MusicComponent) || !MusicComponent->IsPlaying())return;
    SetSourceMusicVolume(0,Milliseconds,SourceSeconds);
    //3886C retains the voice and PCM position at volume0. A later source
    //new-sequence request owns replacement; UE FadeOut would stop it early.
}
bool UFd2DosAudio::PlayEffect(UObject* Context,int32 Chunk,int32 Sub)
{
    Tick(); if(!EffectsEnabled) return true; const FString* Key=EffectRefs.Find(FIntPoint(Chunk,Sub));
    if(!Key) { LastError=FString::Printf(TEXT("Unknown source sound cue %d/%d"),Chunk,Sub); return false; }
    return PlayEffectKey(Context,*Key);
}
bool UFd2DosAudio::PlayEffectKey(UObject* Context,const FString& Key)
{
    Tick(); if(!EffectsEnabled) return true;
    auto* Wave=LoadWave(Key,1,false); if(!Wave) return false;
    auto* Component=UGameplayStatics::SpawnSound2D(Context,Wave,Volume,1,0,nullptr,false,true);
    if(!Component) { LastError=TEXT("Audio device did not create an effect source"); return false; }
    EffectWaves.Add(Wave); EffectComponents.Add(Component); ++EffectCount; return true;
}
bool UFd2DosAudio::PlaySourceEffect(UObject* Context,int32 Chunk,int32 Sub,int32 LoopCount,int32 Channel)
{
    if(!EffectsEnabled) return true; // source231F9 precedes stop and sample lookup
    if(Sub<0) { StopSourceEffect(Channel);return true; }
    const FString* Key=EffectRefs.Find(FIntPoint(Chunk,Sub));
    if(!Key) { LastError=FString::Printf(TEXT("Unknown source sound cue %d/%d"),Chunk,Sub);return false; }
    return PlaySourceEffectKey(Context,*Key,LoopCount,Channel);
}
bool UFd2DosAudio::PlaySourceEffectKey(UObject* Context,const FString& Key,int32 LoopCount,int32 Channel)
{
    if(Channel<0 || Channel>=2 || LoopCount<0) { LastError=TEXT("Invalid DOS sample channel or loop count");return false; }
    if(!EffectsEnabled) return true;
    Tick();
    if(IsValid(SourceComponents[Channel])) ++SourceReplacements;
    StopSourceEffect(Channel);
    auto* Wave=LoadWave(Key,LoopCount,false); if(!Wave) return false;
#if !UE_BUILD_SHIPPING
    Wave->SoundSubmixObject=DevelopmentSourceSubmixes[Channel].Get();
#endif
    auto* Component=UGameplayStatics::SpawnSound2D(Context,Wave,EffectsEnabled?Volume:0.f,1,0,nullptr,false,false);
    if(!Component) { LastError=TEXT("Audio device did not create a DOS sample source");return false; }
    SourceWaves[Channel]=Wave;SourceComponents[Channel]=Component;SourceKeys[Channel]=Key;++EffectCount;return true;
}
bool UFd2DosAudio::PlaySourceRawPcm(UObject* Context,const TArray<uint8>& Bytes,int32 LoopCount,int32 Channel)
{
    //231DE/2328D test the source gate before even a stop or memory lookup.
    if(!EffectsEnabled)return true;
    if(Channel<0 || Channel>=2 || LoopCount<0)
    {LastError=TEXT("Invalid DOS raw sample channel or loop count");return false;}
    const bool Replacing=IsValid(SourceComponents[Channel]);
    StopSourceEffect(Channel);
    //36EE0 ->3EE38 rejects length0 after resetting the selected source.
    //Do not create an empty procedural voice or disturb the other channel.
    if(Bytes.IsEmpty()){LastError.Empty();return true;}
    if(Bytes.Num()>MAX_int32/2)
    {LastError=TEXT("DOS raw sample exceeds native PCM allocation range");return false;}
    TArray<uint8> Pcm;Pcm.SetNumUninitialized(Bytes.Num()*2);
    for(int32 I=0;I<Bytes.Num();++I)
    {
        const int16 Sample=(static_cast<int32>(Bytes[I])-128)*256;
        Pcm[I*2]=Sample&255;Pcm[I*2+1]=(static_cast<uint16>(Sample)>>8)&255;
    }
    //Original3EC28 defaults: format0 unsigned8, mono, rate0x2B11.
    auto* Wave=NewObject<UFd2DosPcmWave>(this);
    Wave->SetSampleRate(11025);Wave->NumChannels=1;Wave->bLooping=LoopCount==0;
    Wave->Duration=LoopCount==0?INDEFINITELY_LOOPING_DURATION:static_cast<float>(Bytes.Num())*LoopCount/11025.f;
    Wave->SoundGroup=SOUNDGROUP_Effects;Wave->VirtualizationMode=EVirtualizationMode::PlayWhenSilent;
    Wave->SetPcm(MoveTemp(Pcm),LoopCount);
#if !UE_BUILD_SHIPPING
    Wave->SoundSubmixObject=DevelopmentSourceSubmixes[Channel].Get();
#endif
    auto* Component=UGameplayStatics::SpawnSound2D(Context,Wave,Volume,1,0,nullptr,false,false);
    if(!Component){LastError=TEXT("Audio device did not create a DOS raw sample source");return false;}
    SourceWaves[Channel]=Wave;SourceComponents[Channel]=Component;
    SourceKeys[Channel]=FString::Printf(TEXT("source-memory/%d"),Bytes.Num());
    if(Replacing)++SourceReplacements;
    ++EffectCount;LastError.Empty();return true;
}
#if !UE_BUILD_SHIPPING
bool UFd2DosAudio::SetDevelopmentSourceSubmix(int32 Channel,USoundSubmixBase* Submix)
{
    if(Channel<0 || Channel>=2 || (SourceComponents.IsValidIndex(Channel) && IsValid(SourceComponents[Channel])))return false;
    DevelopmentSourceSubmixes[Channel]=Submix;return true;
}
#endif
void UFd2DosAudio::StopSourceEffect(int32 Channel)
{
    if(!SourceComponents.IsValidIndex(Channel)) return;
    if(IsValid(SourceComponents[Channel])) { SourceComponents[Channel]->Stop();SourceComponents[Channel]->DestroyComponent();++SourceStops; }
    SourceComponents[Channel]=nullptr;SourceWaves[Channel]=nullptr;SourceKeys[Channel].Empty();
}
void UFd2DosAudio::SetVolume(float Value)
{
    Volume=FMath::Clamp(Value,0.f,1.f); if(MusicComponent) MusicComponent->SetVolumeMultiplier(MusicEnabled ? Volume*MusicGain : 0.f);
    for(const auto& C:EffectComponents) if(IsValid(C.Get())) C->SetVolumeMultiplier(Volume);
    for(const auto& C:SourceComponents) if(IsValid(C.Get())) C->SetVolumeMultiplier(Volume);
}
void UFd2DosAudio::SetMusicEnabled(bool Enabled) { MusicEnabled=Enabled; SetVolume(Volume); }
// Original14B17/14B23 changes the next231DE/2328D gate only. A playing
//sample keeps its gain and position; even a stop request is gated when off.
void UFd2DosAudio::SetEffectsEnabled(bool Enabled) { EffectsEnabled=Enabled; }
void UFd2DosAudio::Tick(double SourceSeconds)
{
    if(SourceSeconds>=0.)MusicClockSeconds=SourceSeconds;
    UpdateMusicGain();
    for(int32 I=EffectComponents.Num()-1;I>=0;--I) if(!IsValid(EffectComponents[I]) || !EffectComponents[I]->IsPlaying())
    { EffectComponents.RemoveAt(I); EffectWaves.RemoveAt(I); }
    for(int32 I=0;I<SourceComponents.Num();++I) if(IsValid(SourceComponents[I]) && !SourceComponents[I]->IsPlaying()) StopSourceEffect(I);
}
bool UFd2DosAudio::IsMusicPlaying() const
{ return IsValid(MusicComponent) && MusicComponent->IsPlaying(); }
void UFd2DosAudio::Stop()
{
    if(MusicComponent) { MusicComponent->Stop(); MusicComponent->DestroyComponent(); }
    MusicComponent=nullptr; MusicWave=nullptr; MusicSpan=-1;
    MusicFadeActive=false;MusicGain=MusicFadeFromGain=MusicFadeToGain=1.f;MusicFadeDurationSeconds=0.;
    for(const auto& C:EffectComponents) if(IsValid(C.Get())) C->Stop(); EffectComponents.Empty(); EffectWaves.Empty();
    for(int32 I=0;I<SourceComponents.Num();++I) StopSourceEffect(I);
}
TSharedRef<FJsonObject> UFd2DosAudio::Diagnostics() const
{
    auto O=MakeShared<FJsonObject>(); O->SetNumberField(TEXT("music_span"),MusicSpan);
    O->SetBoolField(TEXT("music_playing"),IsValid(MusicComponent) && MusicComponent->IsPlaying());
    O->SetNumberField(TEXT("music_gain"),MusicGain);
    O->SetNumberField(TEXT("music_loop_count"),MusicLoopCount);
    O->SetNumberField(TEXT("music_target_gain"),MusicFadeToGain);
    O->SetBoolField(TEXT("music_fade_active"),MusicFadeActive);
    O->SetNumberField(TEXT("music_fade_source_seconds"),MusicFadeStartedSeconds);
    O->SetNumberField(TEXT("music_fade_duration_seconds"),MusicFadeDurationSeconds);
    O->SetNumberField(TEXT("music_source_starts"),PlayCount); O->SetNumberField(TEXT("effect_source_starts"),EffectCount);
    O->SetNumberField(TEXT("active_effects"),EffectComponents.Num()); O->SetNumberField(TEXT("volume"),Volume); O->SetStringField(TEXT("error"),LastError);
    O->SetBoolField(TEXT("music_enabled"),MusicEnabled); O->SetBoolField(TEXT("effects_enabled"),EffectsEnabled);
    TArray<TSharedPtr<FJsonValue>> Channels;
    for(int32 I=0;I<SourceComponents.Num();++I)
    { auto C=MakeShared<FJsonObject>();C->SetNumberField(TEXT("channel"),I);C->SetStringField(TEXT("key"),SourceKeys[I]);
      C->SetNumberField(TEXT("component_id"),IsValid(SourceComponents[I])?SourceComponents[I]->GetAudioComponentID():0);
      C->SetNumberField(TEXT("gain"),IsValid(SourceComponents[I])?SourceComponents[I]->VolumeMultiplier:0.f);C->SetBoolField(TEXT("playing"),IsValid(SourceComponents[I])&&SourceComponents[I]->IsPlaying());Channels.Add(MakeShared<FJsonValueObject>(C)); }
    O->SetArrayField(TEXT("source_sample_channels"),Channels);O->SetNumberField(TEXT("source_replacements"),SourceReplacements);O->SetNumberField(TEXT("source_stops"),SourceStops);
    return O;
}

#pragma once
#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Dom/JsonObject.h"
#include "Sound/SoundWaveProcedural.h"
#include "Fd2DosAudio.generated.h"

class UAudioComponent; class USoundSubmixBase;

UCLASS()
class FD2GAME_API UFd2DosPcmWave : public USoundWaveProcedural
{
    GENERATED_BODY()
public:
    void SetPcm(TArray<uint8>&& Bytes,int32 LoopCount);
    ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& Params) override;
private:
    TSharedPtr<const TArray<uint8>,ESPMode::ThreadSafe> Pcm;
    int32 RepeatCount=1;
};

UCLASS()
class FD2GAME_API UFd2DosAudio : public UObject
{
    GENERATED_BODY()
public:
    void Initialize(const FString& Root,const TSharedPtr<FJsonObject>& Catalog);
    bool PlayMusic(UObject* Context,int32 Span,bool Loop=true);
    // Story has already executed230BF's same-track gate and resource call.
    bool PlaySourceMusic(UObject* Context,int32 Span,int32 LoopCount,int32 TargetVolume,int32 FadeMilliseconds,double SourceSeconds);
    void SetSourceMusicVolume(int32 TargetVolume,int32 Milliseconds,double SourceSeconds);
    void FadeMusic(int32 Milliseconds,double SourceSeconds); //230BF(-1,1) ->3886C(0,4000)
    bool PlayEffect(UObject* Context,int32 Chunk,int32 Sub);
    bool PlayEffectKey(UObject* Context,const FString& Key);
    bool PlaySourceEffect(UObject* Context,int32 Chunk,int32 Sub,int32 LoopCount=1,int32 Channel=0);
    bool PlaySourceEffectKey(UObject* Context,const FString& Key,int32 LoopCount=1,int32 Channel=0);
    bool PlaySourceRawPcm(UObject* Context,const TArray<uint8>& Bytes,int32 LoopCount=1,int32 Channel=0);
    void StopSourceEffect(int32 Channel=0);
#if !UE_BUILD_SHIPPING
    // Non-owning optional test routing; must be assigned while that channel is idle.
    // Default null preserves ordinary routing. Does not move any active voice.
    bool SetDevelopmentSourceSubmix(int32 Channel,USoundSubmixBase* Submix);
#endif
    void SetVolume(float Value);
    void SetMusicEnabled(bool Enabled);
    void SetEffectsEnabled(bool Enabled);
    void Tick(double SourceSeconds=-1.);
    bool IsMusicPlaying() const;
    void Stop();
    TSharedRef<FJsonObject> Diagnostics() const;
private:
    friend class FFd2OriginalRawPcmAudioTest;
    friend class FFd2OriginalMusicPresentationTest;
    USoundWaveProcedural* LoadWave(const FString& Key,int32 LoopCount,bool Music);
    FString RootDirectory,LastError;
    TMap<FString,TSharedPtr<FJsonObject>> Entries;
    TMap<FIntPoint,FString> EffectRefs;
    int32 MusicSpan=-1,MusicLoopCount=0,PlayCount=0,EffectCount=0;
    float Volume=0.3f;
    float MusicGain=1.f,MusicFadeFromGain=1.f,MusicFadeToGain=1.f;
    double MusicClockSeconds=0.,MusicFadeStartedSeconds=0.,MusicFadeDurationSeconds=0.;
    bool MusicFadeActive=false;
    void UpdateMusicGain();
    bool MusicEnabled=true,EffectsEnabled=true;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> MusicComponent;
    UPROPERTY(Transient) TObjectPtr<USoundWaveProcedural> MusicWave;
    UPROPERTY(Transient) TArray<TObjectPtr<UAudioComponent>> EffectComponents;
    UPROPERTY(Transient) TArray<TObjectPtr<USoundWaveProcedural>> EffectWaves;
    UPROPERTY(Transient) TArray<TObjectPtr<UAudioComponent>> SourceComponents;
    UPROPERTY(Transient) TArray<TObjectPtr<USoundWaveProcedural>> SourceWaves;
    TArray<FString> SourceKeys;
#if !UE_BUILD_SHIPPING
    TWeakObjectPtr<USoundSubmixBase> DevelopmentSourceSubmixes[2];
#endif
    int32 SourceReplacements=0,SourceStops=0;
};

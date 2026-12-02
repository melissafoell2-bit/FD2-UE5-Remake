#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Sound/SoundWaveProcedural.h"
#include "DragonMusic.generated.h"

struct FDragonMusicPcm
{
    TArray<int16> Intro,Loop;
    int32 Rate=48000,Channels=2;
    int32 GapSamples=0;
    bool bRepeatAfterGap=false;
};

bool DragonDecodeMusicBytes(TConstArrayView<uint8> Bytes,TArray<int16>& OutPcm,FString& OutError);
bool DragonReadMusicPcm(const FString& RequestedPath,TArray<int16>& OutPcm,FString& OutError);

// One immutable decoded track, shared with the mixer; looping never waits for a
// game-thread OnAudioFinished callback and never reinserts the introduction.
UCLASS()
class UDragonMusicWave : public USoundWaveProcedural
{
    GENERATED_BODY()
public:
    void SetPcm(TSharedPtr<const FDragonMusicPcm,ESPMode::ThreadSafe> InPcm);
    ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& Params)override;
    ISoundGeneratorPtr MakeGenerator()const;
private:
    TSharedPtr<const FDragonMusicPcm,ESPMode::ThreadSafe> Pcm;
};

UCLASS()
class UDragonMusic : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection)override;
    virtual void Deinitialize()override;
    void Play(const FString& Key,float FadeSeconds=.65f);
    void Stop(float FadeSeconds=.4f);
    TSharedRef<class FJsonObject> Diagnostics()const;
#if WITH_DEV_AUTOMATION_TESTS
    void TestCommitSync(const FString& Key,TSharedPtr<const FDragonMusicPcm,ESPMode::ThreadSafe> Pcm,float FadeSeconds=.65f);
    void TestTickOnce(float Dt=0.016f){Tick(Dt);}
    void TestSetOverrideWorld(class UWorld* InWorld){TestOverrideWorld=InWorld;}
    uint64 TestVoiceComponentId()const;
#endif
private:
    float EffectiveVolume()const;
    class UWorld* GetReadyAudioWorld()const;
    bool SpawnVoiceInWorld(class UWorld* World,float FadeSeconds);
    bool Tick(float Dt);
    void Commit(const FString& Key,int32 Generation,TSharedPtr<const FDragonMusicPcm,ESPMode::ThreadSafe> Pcm,const FString& Error,float FadeSeconds);
    TSharedPtr<class FJsonObject> Manifest;
    FString Requested,Current,LastError;
    int32 RequestGeneration=0;
    bool bLoading=false,bMutedDevice=false,bPendingVoiceSpawn=false;
    float PendingFadeSeconds=0.f;
    float RuntimeGainLinear=0.50118723f;
    int64 ResidentPcmBytes=0;
    int32 CommitCount=0,VoiceSpawnCount=0;
    UPROPERTY() TObjectPtr<UDragonMusicWave> Wave;
    UPROPERTY() TObjectPtr<class USoundClass> MusicSoundClass;
    UPROPERTY() TObjectPtr<class UAudioComponent> Voice;
    UPROPERTY() TArray<TObjectPtr<class UAudioComponent>> FadingVoices;
    FTSTicker::FDelegateHandle TickHandle;
#if WITH_DEV_AUTOMATION_TESTS
    TWeakObjectPtr<class UWorld> TestOverrideWorld;
#endif
};

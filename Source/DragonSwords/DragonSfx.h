#pragma once
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Containers/Ticker.h"
#include "BattleApproachMotion.h"
#include "DragonSfx.generated.h"

struct FDragonHealingMapTimeline;
struct FDragonRewindMapTimeline;
struct FDragonBuffMapTimeline;
struct FDragonStatusMapTimeline;
struct FDragonForbidMapTimeline;
struct FDragonFireMapTimeline;
struct FDragonRockMapTimeline;
struct FDragonBlazeMapTimeline;
struct FDragonSonicMapTimeline;
struct FDragonSeraphMapTimeline;
struct FDragonFairyMapTimeline;
struct FDragonOdinMapTimeline;
struct FDragonGargoyleMapTimeline;
class UAudioComponent;
class USoundBase;
class USoundClass;
class USoundSubmix;
class USubmixEffectDynamicsProcessorPreset;

struct FDragonSfxCue
{
    int32 Key=0;
    FString Tag,Asset;
    double Start=0,Anchor=0,Gate=-1,GateSeconds=0,Cut=-1,CutSeconds=0,Duration=0;
    float Gain=1,Pan=0,Pitch=1;
    bool bHitOnly=false,bHasGate=false,bHasCut=false;
    double End()const;
    static FDragonSfxCue Read(const TSharedPtr<FJsonObject>& Data);
    // Move the acoustic anchor without stretching the source sample or pitch.
    void MoveAnchor(double Target);
};

// Retimes accepted sound templates for the committed recipient roster.
bool DragonHealingMapCues(const FDragonHealingMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);
bool DragonRewindMapCues(const FDragonRewindMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);

bool DragonBuffMapCues(const FDragonBuffMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);

bool DragonStatusMapCues(const FDragonStatusMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);

bool DragonForbidMapCues(const FDragonForbidMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);

bool DragonFireMapCues(const FDragonFireMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);
bool DragonRockMapCues(const FDragonRockMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);
bool DragonBlazeMapCues(const FDragonBlazeMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);
bool DragonSonicMapCues(const FDragonSonicMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);
bool DragonSeraphMapCues(const FDragonSeraphMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);
bool DragonFairyMapCues(const FDragonFairyMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);
bool DragonOdinMapCues(const FDragonOdinMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);
bool DragonGargoyleMapCues(const FDragonGargoyleMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error);

struct FDragonSfxChannel
{
    TArray<FDragonSfxCue> Cues;
    TSet<int32> Fired;
    double Time=0;
    bool bMirror=false,bHit=true;
};

USTRUCT()
struct FDragonSfxVoice
{
    GENERATED_BODY()
    UPROPERTY() TObjectPtr<UAudioComponent> Component;
    FString Channel;
    int32 Key=0;
    float Gain=1;
    double End=0;
};

struct FDragonSfxAction
{
    FString AudioKey;
    FDragonApproachMotion ApproachMotion;
    double Approach=0,Attack=0,Hold=0,Retreat=0,RunRamp=.25,RunSpeed=1,RunPlayRate=1,RunDistance=0;
    TArray<double> Contacts;
};

// Presentation-only audio. No combat VM, damage function or rule RNG is called.
UCLASS()
class UDragonSfx : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection)override;
    virtual void Deinitialize()override;
    bool AppendFormAssets(int32 Form,TArray<FSoftObjectPath>& Out,FString& Error)const;
    bool AppendActionAssets(int32 Form,const FString& Key,TArray<FSoftObjectPath>& Out,FString& Error)const;
    bool AppendSpellAssets(int32 Spell,TArray<FSoftObjectPath>& Out,FString& Error)const;
    bool BeginAction(int32 Form,const FDragonSfxAction& Action,bool bEnemy,bool bHit,FString& Error);
    bool BeginSpell(int32 Spell,bool bEnemy,FString& Error,bool bSameCamp=false);
    bool SelectSpellOutcome(int32 Spell,bool bHit,FString& Error);
    bool AppendMapSpellAssets(int32 Spell,TArray<FSoftObjectPath>& Out,FString& Error)const;
    bool AppendMapUnitDeathAssets(TArray<FSoftObjectPath>& Out,FString& Error)const;
    void PlayMapUnitDeath(int32 Slot,float ScreenPan);
    void StopMapUnitDeaths();
    bool BeginMapSpell(int32 Spell,FString& Error,const TArray<FVector2D>& Deaths={},const TMap<FString,int32>& HealingRecipients={},float CasterPan=0,const FDragonHealingMapTimeline* Healing=nullptr,const FDragonRewindMapTimeline* Rewind=nullptr,const FDragonBuffMapTimeline* Buff=nullptr,const FDragonStatusMapTimeline* Status=nullptr,const FDragonForbidMapTimeline* Forbid=nullptr,const FDragonFireMapTimeline* DragonFire=nullptr,const FDragonRockMapTimeline* Rock=nullptr,const FDragonBlazeMapTimeline* Blaze=nullptr,const FDragonSonicMapTimeline* Sonic=nullptr,const FDragonSeraphMapTimeline* Seraph=nullptr,const FDragonFairyMapTimeline* Fairy=nullptr,const FDragonOdinMapTimeline* Odin=nullptr,const FDragonGargoyleMapTimeline* Gargoyle=nullptr);
    bool BeginTeleport(FString& Error);
    void BeginMapLaserBeam(float FireTime,float FirstImpactTime,float BeamOffTime,float CasterPan,float TargetPan);
    void Reaction(int32 Side,int32 Form,const FString& Clip,double Seconds,bool AllowEvade=true,bool ForceRestart=false);
    // Finish only cues strictly before an authored interruption boundary.
    void FinishReactionInterval(int32 Side,double EndSeconds);
    void Idle(int32 Side,int32 Form,bool bIdle,double BodySeconds);
    void Update(const FString& Channel,double Seconds,bool bHit=true);
    void Stop(const FString& Channel);
    void SetPresentationPaused(const FString& Prefix,bool Paused);
    void StopBattle();
    void PlayUI(const FString& Name,float PreviewGain=-1);
    TSharedRef<FJsonObject> Diagnostics()const;
    bool Capture(bool Start,const FString& Directory);
private:
    friend class FDragonReactionInterruptionTest;
    friend class FDragonWiebeckMinigunAudioTest;
    TSharedPtr<FJsonObject> FormData(int32 Form)const;
    TSharedPtr<FJsonObject> ActionData(int32 Form,const FString& Key)const;
    void Begin(const FString& Channel,TArray<FDragonSfxCue> Cues,bool bMirror,bool bHit);
    void Play(const FString& Channel,const FDragonSfxCue& Cue,double Time,bool bMirror);
    void PrepareMix();
    bool Tick(float Delta);
    TSharedPtr<FJsonObject> Registry,UiRegistry;
    TMap<FString,FDragonSfxChannel> Channels;
    TSet<FString> PausedPresentationPrefixes;
    TMap<int32,FString> ReactionClips;
    TMap<int32,double> ReactionTimes;
    TMap<int32,int64> IdleLaps;
    TMap<int32,double> IdleTimes;
    TMap<int32,int32> IdleIterations;
    UPROPERTY() TArray<FDragonSfxVoice> Voices;
    UPROPERTY() TMap<FString,TObjectPtr<USoundBase>> UiSounds;
    UPROPERTY() TArray<TObjectPtr<USoundBase>> MapLaserSounds;
    UPROPERTY() TObjectPtr<USoundClass> UiClass;
    UPROPERTY() TObjectPtr<USoundSubmix> Submix;
    UPROPERTY() TObjectPtr<USubmixEffectDynamicsProcessorPreset> Limiter;
    TArray<TSharedPtr<FJsonValue>> History;
    TArray<TSharedPtr<FJsonValue>> UiHistory;
    FTSTicker::FDelegateHandle TickHandle;
    int32 Started=0,SkippedMiss=0,Missing=0;
    int32 UiStarted=0,UiMissing=0;
    bool bMixReady=false,bRecording=false,bNoSound=false;
};

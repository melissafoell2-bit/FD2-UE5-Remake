#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BattleActionClock.h"
#include "BattleCameraPolicy.h"
#include "AttackVariantPolicy.h"
#include "BattleApproachMotion.h"
#include "BattleDirector.generated.h"

class ASkeletalMeshActor;
class AStaticMeshActor;
class ALevelSequenceActor;
class USkeletalMeshComponent;
class ACineCameraActor;
class ULevel;
class ULevelSequencePlayer;
class UDragonActionVfx;
class UDragonSpellVfx;
class UDragonUnitStatusVfxComponent;
class UDragonUiResources;
class SWidget;

struct FDragonCompanionPart
{
    FString Id;
    TSharedPtr<FJsonObject> Art;
    TWeakObjectPtr<USkeletalMeshComponent> Mesh;
    FString Clip;
};

struct FDragonBattleUnit
{
    int32 Slot=-1,Form=-1,ScreenSide=0;
    TSharedPtr<FJsonObject> Data,Art;
    TWeakObjectPtr<ASkeletalMeshActor> Actor;
    TArray<FDragonCompanionPart> CompanionParts;
    FVector Home=FVector::ZeroVector;
    FRotator Facing=FRotator::ZeroRotator;
    FString Clip;
    double ClipSeconds=0;
    double HpBefore=0,Hp=0,HitAt=-100,ReactionAt=-100,ReactionCarryAt=-100;
    int32 Damage=0,Healing=0;
    FString Reaction;
    FVector ReactionCarryWorld=FVector::ZeroVector;
    bool bInitialParalyzed=false,bInitialForbid=false;
};

struct FDragonCh25ParallaxCard
{
    TWeakObjectPtr<AStaticMeshActor> Actor;
    FVector AuthoredLocation=FVector::ZeroVector;
    FVector AuthoredScale=FVector::OneVector;
    double AnchorWorldY=2600.;
};

// Consumes source diagnostics and returns only a presentation-adjusted delta.
// It never rolls damage, changes HP, schedules counters, or consumes rule RNG.
UCLASS()
class ABattleDirector : public AActor
{
    GENERATED_BODY()
public:
    ABattleDirector();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    bool AdvancePresentation(float& RuleDelta,const TSharedPtr<FJsonObject>& State);
    TSharedRef<FJsonObject> Diagnostics()const;
    static void ResolveHudLabels(const UDragonUiResources* UI,const TSharedPtr<FJsonObject>& Data,FString& OutName,FString& OutJob);
    static void ResolveBattleSide(bool bSupportCast,bool bSingleActorCast,int32 Slot,int32 ActorSlot,int32 PartnerSlot,int32 Camp,int32 ActorCamp,int32 PartnerCamp,int32& OutSide,int32& OutScreenSide);
    static bool ComputeParallaxCardTransform(const FVector& AuthoredCamLocation,const FVector& LiveCamLocation,const FVector& AuthoredCardLocation,const FVector& AuthoredCardScale,double AnchorWorldY,FVector& OutLocation,FVector& OutScale);
    static void AppendExtremeBodyFramingPoints(const USkeletalMeshComponent* BodyMesh,const FRotationMatrix& Basis,double Padding,TArray<FVector>& OutPoints,TArray<FVector>* OutActingPoints);
    bool SupportCast()const{return bSupportCast;}
    bool SingleActorCast()const{return bSelfCast||bCasterOnlyCast;}
    bool FieldCastPlaybackFinished()const{return bFieldCast&&bCastSourceFinished&&CastTime>=CastEnd;}
    bool ItemLaserPlaybackFinished()const{return bItemLaserBattle&&bItemLaserInitialized&&ItemLaserTime>=ItemLaserEnd;}
    FDragonBattleUnit Sides[2];
    double Clock=0,Fade=1;
    FString Error;
private:
    bool BeginAction(const TSharedPtr<FJsonObject>& State);
    void Animate(FDragonBattleUnit& Unit,const FString& Clip,double Seconds,bool Loop=false,bool AllowJoin=true);
    void UpdateReaction(int32 Side,bool AllowEvadeSound=true,bool HoldLastPose=false);
    FVector SampleReactionWorldOffset(const FDragonBattleUnit& Unit,double AtClock)const;
    bool BeginUnitReaction(FDragonBattleUnit& Unit,const FString& NewReaction,double ImpactClock);
    void UpdateBodyPresentation();
    bool IsSideParalyzed(int32 Side,bool* OutSpellOwnsVisual=nullptr)const;
    bool IsSideForbid(int32 Side,bool* OutSpellOwnsVisual=nullptr)const;
    void PoseParalyzedBattleUnit(FDragonBattleUnit& Unit);
    void SyncBattleStatusVfx(double Dt);
    void UpdateHeavyVolumeQuality(bool Active);
    void TriggerImpactSequencesOnce();
    void ApplyBridgeSway(int32 SideIdx);
    void InitCh25ParallaxCards();
    void SyncCh25ParallaxCards();
    void SyncCh30VoidFiendFeathers();
    void UpdateAction(const TSharedPtr<FJsonObject>& State);
    bool AdvanceCast(float& RuleDelta,const TSharedPtr<FJsonObject>& State,double Dt);
    bool AdvanceItemLaser(float& RuleDelta,const TSharedPtr<FJsonObject>& State,double Dt);
    bool ComputeStageBase(FDragonCameraBase& OutStageBase,const FDragonCameraMove& AnchorMove,bool bTrackLiveCombatants,float* OutStageRootMargin=nullptr,float* OutStageBodyMarginX=nullptr,const FVector* InitialLocationOverride=nullptr);
    bool ResolveActionStageBase(FDragonCameraBase& OutStageBase,double CurrentTime,double LastHitTime,double ReturnEndTime,bool bTrackLiveCombatants,float* OutStageRootMargin=nullptr,float* OutStageBodyMarginX=nullptr);
    TArray<FVector> BodyFramingPoints,EffectFramingPoints,CompanionFramingPoints,ActingFramingPoints,AllFramingPoints;
    FVector AttackRoot(double ClipSeconds)const;
    UDragonActionVfx* ActiveActionVfx()const;
    double AttackBodyTime(double Seconds)const;
    FDragonApproachMotion ApproachMotion;
    bool bRootUsesPresentation=false;
    bool bHoldUsesAttackRoot=false;
    bool bReturnEntryPreblended=false;
    bool bAttackSourceHit=true;
    TArray<FVector2D> AttackTilt;
    TArray<FVector2D> RetreatTilt;
    TArray<FVector4> TargetRootCurve;
    FString ReturnVfxClip;
    TSharedPtr<SWidget> Hud;
    TWeakObjectPtr<ACineCameraActor> Camera;
    TWeakObjectPtr<ULevel> StreamedBattleLevel;
    bool bStreamedBattleSublevel=false;
    TArray<TWeakObjectPtr<ALevelSequenceActor>> OwnedSequenceActors;
    UPROPERTY() TArray<TObjectPtr<ULevelSequencePlayer>> EnvironmentPlayers;
    UPROPERTY() TArray<TObjectPtr<ULevelSequencePlayer>> ImpactPlayers;
    bool bImpactSequencesTriggered=false;
    FString ActiveBridgeSwayMap;
    bool bBridgeSwayActive=false;
    FVector LastBridgeSwayDelta[2]={FVector::ZeroVector,FVector::ZeroVector};
    TArray<FDragonCh25ParallaxCard> Ch25ParallaxCards;
    UPROPERTY() TArray<TObjectPtr<UDragonActionVfx>> ActionVfx;
    UPROPERTY() TArray<TObjectPtr<UDragonActionVfx>> VariantVfx;
    UPROPERTY() TArray<TObjectPtr<UDragonActionVfx>> BodyVfx;
    TMap<FString,int32> VariantVfxIndices[2];
    FDragonAttackChoice ActionChoice;
    TArray<FVector2D> AttackBodyClock;
    UPROPERTY() TObjectPtr<UDragonSpellVfx> SpellVfx;
    UPROPERTY() TObjectPtr<UDragonActionVfx> SkillVfx;
    UPROPERTY() TObjectPtr<UDragonUnitStatusVfxComponent> StatusVfx;
    TArray<FVector4> CastRootCurve;
    TArray<double> CastVisualHits;
    int32 CastVisualContacts=0;
    TSharedPtr<FJsonObject> CastProfile,SpellDefinition;
    FDragonBattleActionClock ActionClock;
    FDragonBattleCameraPolicy CameraPolicy;
    FDragonCameraBase CameraBase;
    void ApplyActionBloom(UDragonActionVfx* Vfx);
    bool bActionBloomSaved=false,bPreviousBloomOverride=false;
    float PreviousBloom=0;
    FDragonCameraMove CameraMove;
    EDragonCameraGroup CameraGroup=EDragonCameraGroup::Still;
    bool bBattleDynamicCameraUsed=false;
    bool bStaticCameraBattle=false;
    int32 BattleActionCount=0,BattleDynamicCameraCount=0;
    FVector IdleStageLocation=FVector::ZeroVector,StageEnvelopeLocation=FVector::ZeroVector,StageEnvelopePeakLocation=FVector::ZeroVector;
    double StageEnvelopeReleaseStart=-1.;
    double ActionTime=0,Approach=0,Attack=0,Recovery=0,AttackRate=1,RunRamp=.25,RunSpeed=536.4,RunPlayRate=1;
    int64 Serial=-1;
    int32 Acting=0,LastContacts=0;
    TArray<double> Contacts;
    TArray<FVector2D> RetreatProgress;
    TArray<FVector2D> RetreatLateral;
    TArray<FVector4> AttackRootCurve;
    double RecoveryHold=0,RetreatDuration=0;
    double AttackStart=0;
    bool bAttackEntryPreblended=false;
    FString ReturnClip=TEXT("retreat");
    FVector AttackPosition=FVector::ZeroVector;
    FVector AttackEndPosition=FVector::ZeroVector;
    bool bReady=false;
    bool bCast=false,bCastInitialized=false,bCastSourceFinished=false,bCastShown=false,bCastHit=true;
    bool bCastNumberShown=false;
    bool bFieldCast=false,bSupportCast=false,bSelfCast=false,bCasterOnlyCast=false;
    bool bItemLaserBattle=false,bItemLaserInitialized=false,bItemLaserHitShown=false,bItemLaserPrimaryHit=true;
    int32 ItemLaserActorSlot=-1,ItemLaserTargetSlot=-1,ItemLaserDisplayDamage=0;
    double ItemLaserHpBefore=0.,ItemLaserHpAfter=0.,ItemLaserTime=0.,ItemLaserEnd=0.;
    double SupportDividerX=0;
    double CastTime=0,CastHitAt=0,CastLastHitAt=0,CastDuration=0,CastEnd=0,CastHpAfter=0;
    FString CastClip;
    bool bInitialized=false,bCacheReset=false,bWarmBattleReentry=false;
    int32 WarmFrames=0,StreamingFrames=0,CacheOriginal=-1;
    int32 OriginalVolumeDownsample=-1;
    int32 Ch30VoidFeathersFound=0;
    bool bCh30VoidFeathersVisible=false;
};

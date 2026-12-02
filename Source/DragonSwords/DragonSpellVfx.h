#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/Scene.h"
#include "DragonPoseEcho.h"
#include "DragonStatusVisual.h"
#include "DragonForbidVisual.h"
#include "DragonParalysisVisual.h"
#include "DragonPoisonVisual.h"
#include "SpellMaterialClock.h"
#include "DragonNiagaraParameters.h"
#include "HolyProjectileGeometry.h"
#include "DragonSpellVfx.generated.h"

class ASkeletalMeshActor;
class ACineCameraActor;
class ALevelSequenceActor;
class ULevelSequencePlayer;
class UStreamableSparseVolumeTexture;
class USceneComponent;
class UHeterogeneousVolumeComponent;
class UMaterialInterface;
class UNiagaraSystem;
struct FDragonSvtQuery;

struct FDragonSpellEnvironmentLight
{
    TWeakObjectPtr<class ULightComponentBase> Component;
    FDragonTeleportNativeCurve Curve;
    float OriginalIntensity=0,OriginalScattering=0,LiveBaseIntensity=0,LastAppliedIntensity=0,SourceIntensity=1,SourceScattering=0;
    bool bFallbackLocal=false,bHasApplied=false;
};
struct FDragonSpellFogVisibility
{
    TWeakObjectPtr<class UExponentialHeightFogComponent> Component;
    bool bVisible=false;
};
struct FDragonSpellDecalReception
{
    TWeakObjectPtr<class UPrimitiveComponent> Component;
    bool bReceivesDecals=false;
};

struct FDragonSpellActor
{
    TSharedPtr<FJsonObject> Definition;
    TWeakObjectPtr<AActor> Actor;
    TWeakObjectPtr<USceneComponent> Anchor;
    TWeakObjectPtr<class UMaterialInstanceDynamic> WorldMaterial;
    FTransform NativePose;
    TArray<FDragonNativeSpellMaterial> NativeMaterialBindings;
    FDragonNativeNiagaraParameters NativeNiagaraParameters;
    FGuid Binding;
    FName Socket;
    TWeakObjectPtr<USceneComponent> EffectParentComponent;
    bool bEffectAttachment=false;
    int32 EffectParent=INDEX_NONE;
    bool bViewTopCaptured=false;
    double ViewTopOffset=0,ViewTopCaptureFrame=0,ViewTopFov=0;
    FVector ViewTopStart=FVector::ZeroVector,ViewTopCamera=FVector::ZeroVector;
    FRotator ViewTopRotation=FRotator::ZeroRotator;
    bool bTarget=false,bAttached=false,bNativeHidden=false;
    bool bHolyAdapted=false;
    FTransform HolyDesired;
    bool bStormAdapted=false;
    FVector StormA,StormB;
};
struct FDragonSpellVolume
{
    TWeakObjectPtr<UStreamableSparseVolumeTexture> Texture;
    TWeakObjectPtr<UHeterogeneousVolumeComponent> Component;
    float FirstFrame=0;
    float PreviousFrame=0;
    float AdmittedFrame=-1;
    float RequestedMip=0,RequestedRate=0;
    uint32 Key=0;
    int32 FirstRequiredFrame=0,LastRequiredFrame=-1;
};
struct FDragonSvtClipPool
{
    TWeakObjectPtr<UStreamableSparseVolumeTexture> Texture;
    int32 FirstFrame=MAX_int32,LastFrame=0,WindowFrames=0,MaximumFrameSpread=0;
    float OriginalFactor=0,RequiredFactor=0;
    int32 OriginalPrefetchFrames=0,ReservationCases=0,MaxSafePendingFrames=8;
    bool bDisjointWindows=false,bNativePriorityPrefetch=false;
    float OriginalPrefetchStep=0,OriginalPrefetchBias=0;
    TSet<int32> PendingFrames;
    uint64 RequiredTiles=0;
    uint64 Bytes=0;
};

struct FDragonHolyFlight
{
    DragonHoly::FArc Arc;
    FVector LaunchOffset,ImpactOffset,Start,End,Control,LaunchOutlet;
    double CaptureFrame=-1,ImpactFrame=-1;
    bool bLaunched=false,bLanded=false;
};

// Visual-only native sequence consumer. It cannot access rules, HP, MP or RNG.
// One accepted sequence/material/volume asset is reused by every caster.
UCLASS()
class UDragonSpellVfx : public UActorComponent
{
    GENERATED_BODY()
public:
    UDragonSpellVfx();
    virtual void TickComponent(float Delta,ELevelTick TickType,FActorComponentTickFunction* ThisTick)override;
    bool Initialize(const TSharedPtr<FJsonObject>& Definition,ASkeletalMeshActor* Caster,ASkeletalMeshActor* Target,
        ACineCameraActor* Camera,const TSharedPtr<FJsonObject>& CasterArt,const TSharedPtr<FJsonObject>& TargetArt,FString& Error);
    bool WarmupReady();
    // The same residency gate and post-volume-tick rate hint also serve
    // character-authored volumes driven directly by action curves.
    bool RegisterVolume(UHeterogeneousVolumeComponent* Volume,FString& Error,int32 LastRequiredFrame=-1,int32 FirstRequiredFrame=0);
    bool HasRegisteredVolumes()const{return !Volumes.IsEmpty();}
    bool PrepareWholeClipResidency(FString& Error);
    void ConfigureVolumeStreaming(const TSharedPtr<FJsonObject>& Definition){Data=Definition;}
    void UpdateVolumeStreaming(double DeltaSeconds);
    bool CanAdvanceSpell(double Seconds,double DeltaSeconds);
    bool CanAdvanceVolumes(const TMap<UHeterogeneousVolumeComponent*,float>& Frames,double DeltaSeconds);
    void SetVolumePlaybackEnabled(bool Enabled){bPlaybackRequested=Enabled;}
    bool Update(double Seconds,bool bHit,FString& Error);
    void SetCasterBodyTime(double Seconds){CasterBodyTime=Seconds;}
    bool UpdateCameraProjection(FString& Error);
    FVector StormTargetOffset(double Seconds,bool bHit)const;
    FVector TargetPresentationOffset(double Seconds,bool bHit)const;
    bool AppendStormFramingPoints(TArray<FVector>& Points,const FQuat& ViewRotation);
    FRotator Shake()const;
    double CameraBob()const;
    double CameraFocalScale()const;
    bool EvaluateAuthoredCamera(FVector& OutLocation,FRotator& OutRotation,float& OutFocalLength)const;
    void Stop();
    TSharedRef<FJsonObject> Diagnostics()const;
    virtual void EndPlay(const EEndPlayReason::Type Reason)override;
    virtual void BeginDestroy()override;
    static bool RequiresRdgSerialGuard(const TSharedPtr<FJsonObject>& Definition);
    static void AcquireScopedRdgSerialGuard(bool& bInOutOwned);
    static void ReleaseScopedRdgSerialGuard(bool& bInOutOwned);
    static int32 ActiveRdgSerialGuardCount();
    bool PrepareEnvironmentForAudit(const TSharedPtr<FJsonObject>& Definition,ASkeletalMeshActor* InCaster,ASkeletalMeshActor* InTarget,
        const TArray<AActor*>& SpellOwnedEffectActors,FString& Error);
    void StepEnvironmentForAudit(double InFrame,double InNativeStartFrame=0.0);
    void RestoreEnvironment();
    TSharedRef<FJsonObject> EnvironmentDiagnostics()const;
private:
    bool PrepareEffectAttachments(FString& Error);
    bool PrepareCasterOutlet(FString& Error);
    TSharedRef<FJsonObject> EffectAttachmentDiagnostics()const;
    TArray<int32> EffectOrder;
    FVector FrozenCasterOrigin=FVector::ZeroVector;
    FVector FrozenTargetOrigin=FVector::ZeroVector;
    bool bFrozenCasterOrigin=false;
    bool bFrozenTargetOrigin=false;
    TSharedPtr<FJsonObject> NativeCasterOutletData;
    bool PrepareHoly(FString& Error);
    bool UpdateHoly(bool bHit,FString& Error);
    FTransform HolyOutlet()const;
    FVector HolyTargetPoint()const;
    TSharedRef<FJsonObject> HolyDiagnostics()const;
    TSharedPtr<FJsonObject> HolyData,HolyOutletData;
    TArray<FDragonHolyFlight> HolyFlights;
    FName HolyTargetBone;
    FVector HolyPreviousOutlet=FVector::ZeroVector;
    double HolyPreviousFrame=-1;
    bool bHolyHit=false;
    bool PrepareStorm(FString& Error);
    void UpdateStorm(bool bHit);
    TSharedRef<FJsonObject> StormDiagnostics()const;
    TSharedPtr<FJsonObject> StormData;
    TMap<FString,FName> StormBones;
    TMap<FString,FVector> StormLiveBones;
    TMap<int32,int32> StormSparkFrames;
    int32 StormHeadFramingVertices=0;
    TMap<int32,FVector> StormSparkOffsets;
    FVector StormHome,StormHand,StormBurstOffset;
    bool bStormHit=false,bStormHandCaptured=false,bStormBurstCaptured=false;
    bool WarmupNativeReady();
    double Curve(const FString& Name,double Default=0)const;
    void Rebase(bool bHit);
    bool CharacterCastOutlet(FTransform& Out)const;
    FTransform CasterOutlet()const;
    bool PrepareEnvironment(FString& Error);
    void UpdateEnvironment();
    TArray<FDragonSpellEnvironmentLight> EnvironmentLights;
    TArray<FDragonSpellFogVisibility> EnvironmentFogs;
    TArray<FDragonSpellDecalReception> BodyDecals;
    FDelegateHandle EnvironmentPostTickHandle;
    bool bEnvironmentPrepared=false;
    TSharedPtr<FJsonObject> Data,CasterDefinition,TargetDefinition;
    TArray<FDragonSpellActor> Effects;
    FDragonNativeSpellClock MaterialClock;
    FDragonNativeSpellMaterial OverlayClock;
    TArray<FDragonNativeSpellMaterial> PostClocks;
    TArray<TPair<TWeakObjectPtr<UMaterialInterface>,float>> BranchPostWeights;
    double NativeStartFrame=0;
    FVector DragonChargeOffset=FVector::ZeroVector;
    bool bDragonChargeCaptured=false;
    FDragonStatusVisual StatusVisual;
    bool bStatusVisual=false,bForbidVisual=false,bParalysisVisual=false,bPoisonVisual=false,bVariantVisible=true,bVariantFamily=false;
    FDragonForbidVisual ForbidVisual;
    FDragonParalysisVisual ParalysisVisual;
    FDragonPoisonVisual PoisonVisual;
    UPROPERTY() TObjectPtr<UDragonSpellVfx> MissVariant;
    FDragonPoseHistory TargetPoseHistory;
    TArray<FDragonSpellVolume> Volumes;
    TArray<FDragonSvtClipPool> ClipPools;
    void RequestClipFrames(int32 Count=MAX_int32);
    void PollVolumeResidency();
    int32 PlaybackWaitTicks=0,PlaybackPredictionErrors=0;
    double PlaybackWaitSeconds=0;
    bool bPlaybackWaiting=false;
    uint64 ClipPoolBytes=0;
    int32 OriginalSvtBandwidthLimit=-1,OwnedSvtPendingCap=0;
    bool bStrictSvtPendingCap=false;
    int32 ClipPreloadCursor=0;
    TMap<FName,TArray<float>> CachedFrameResidency;
    int32 PendingSvtFrames=0,DeferredSvtFrames=0;
    TWeakObjectPtr<ASkeletalMeshActor> Caster,Target;
    TWeakObjectPtr<ACineCameraActor> Camera;
    UPROPERTY() TObjectPtr<ALevelSequenceActor> SequenceActor;
    UPROPERTY() TObjectPtr<ULevelSequencePlayer> Player;
    FPostProcessSettings OriginalPost;
    UPROPERTY() TObjectPtr<UMaterialInterface> OriginalTargetOverlay;
    UPROPERTY() TObjectPtr<UMaterialInterface> TargetOverlay;
    UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> NativeMaterials;
    TSet<UMaterialInterface*> RequestedMaterialShaders;
    TSet<UNiagaraSystem*> AuditCompiledSystems;
    int32 NiagaraReady=0,NiagaraPending=0,PeakNiagaraPending=0,PendingNativePSOs=0,PendingMaterialShaders=0;
    bool bNativeReady=false;
    bool bHasTargetOverlay=false;
    FQuat Rotation=FQuat::Identity;
    FVector SourceCaster,SourceTarget;
    TSharedPtr<FDragonSvtQuery,ESPMode::ThreadSafe> VolumeQuery;
    TSharedPtr<FDragonSvtQuery,ESPMode::ThreadSafe> RuntimeVolumeQuery;
    float RuntimeVolumeResidency=0,RequestedSvtBandwidth=0,SvtBandwidthLimit=0,SvtBandwidthScale=1;
    double Frame=0,CasterBodyTime=0;
    FVector LaunchOffset=FVector::ZeroVector;
    bool bCapturedLaunch=false;
    float VolumeResidency=0;
    int32 VolumeFrames=0;
    TArray<FString> VolumeWaiting;
    bool bVolumeReady=false,bStopped=false,bHasPost=false,bPlaybackRequested=false,bOwnsRdgSerialGuard=false;
};

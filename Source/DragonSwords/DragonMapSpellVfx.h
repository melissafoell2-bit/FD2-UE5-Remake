#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "CastPresentation.h"
#include "Engine/Scene.h"
#include "HealingMapTimeline.h"
#include "RewindMapTimeline.h"
#include "BuffMapTimeline.h"
#include "DragonPoseEcho.h"
#include "DragonStatusVisual.h"
#include "StatusMapTimeline.h"
#include "ForbidMapTimeline.h"
#include "DragonForbidVisual.h"
#include "DragonParalysisVisual.h"
#include "DragonPoisonVisual.h"
#include "SpellMaterialClock.h"
#include "DragonFireMapTimeline.h"
#include "DragonNiagaraParameters.h"
#include "RockMapTimeline.h"
#include "RockPresentation.h"
#include "FissureLayout.h"
#include "BlazeMapTimeline.h"
#include "SonicMapTimeline.h"
#include "SeraphMapTimeline.h"
#include "FairyMapTimeline.h"
#include "OdinMapTimeline.h"
#include "GargoyleMapTimeline.h"
#include "DragonMapSpellVfx.generated.h"

class ULevelSequencePlayer;
class ALevelSequenceActor;
class AStaticMeshActor;
class ANiagaraActor;
class USceneComponent;
class ACineCameraActor;
class USkeletalMeshComponent;
class ULightComponentBase;
class UPointLightComponent;
class UPrimitiveComponent;
class UNiagaraComponent;
class UHeterogeneousVolumeComponent;
class UDragonSpellVfx;
struct FDragonCanvas;

struct FDragonBlazeSceneLight
{
    TWeakObjectPtr<ULightComponentBase> Component;
    float Original=0,Weight=1;
};
struct FDragonBlazeBodyDecal
{
    TWeakObjectPtr<UPrimitiveComponent> Component;
    bool bReceivesDecals=false;
};
struct FDragonBlazePad
{
    TWeakObjectPtr<AStaticMeshActor> Actor;
    FVector Location=FVector::ZeroVector;
    TArray<FVector2D> Keys;
    double OnFrame=0,OffFrame=0;
};
struct FDragonBlazeQuadKey
{
    double Frame=0;
    FVector Position=FVector::ZeroVector;
    double SizeM=0;
};
struct FDragonBlazeQuad
{
    TWeakObjectPtr<AStaticMeshActor> Actor;
    TArray<FDragonBlazeQuadKey> Keys;
};
struct FDragonBlazeStreak
{
    TWeakObjectPtr<AStaticMeshActor> Actor;
    double StartFrame=0;
    int32 LifeFrames=0,TailFrames=2;
    double WidthCm=1.6;
    TArray<FVector> Points;
};
struct FDragonBlazeChipRock
{
    TWeakObjectPtr<AStaticMeshActor> Actor;
    double StartFrame=0,BaseScale=1;
    TArray<FVector> Points;
    FVector R0=FVector::ZeroVector,Av=FVector::ZeroVector;
};
struct FDragonBlazeSwirlRock
{
    TWeakObjectPtr<AStaticMeshActor> Actor;
    FVector Base=FVector::ZeroVector,R0=FVector::ZeroVector;
    int32 StartFrame=0,DurationFrames=18;
    double Theta0=0,Omega=0,Radius0=30,DiamCm=5,PillarHeightCm=260,BaseScale=1;
};
struct FDragonBlazePillar
{
    TWeakObjectPtr<AStaticMeshActor> PillarActor;
    class UMaterialInstanceDynamic* PillarMID=nullptr;
    TWeakObjectPtr<AStaticMeshActor> HelixActors[3];
    class UMaterialInstanceDynamic* HelixMIDs[3]={nullptr,nullptr,nullptr};
    double EruptFrame=0,HelixScale=1;
    int32 Ordinal=0;
};
struct FDragonBlazeVolume
{
    TWeakObjectPtr<UHeterogeneousVolumeComponent> Component;
    double StartFrame=0,EndFrame=0,Scale=.035;
};
struct FDragonBlazeNiagara
{
    TWeakObjectPtr<UNiagaraComponent> Component;
    double StartFrame=0,EndFrame=0;
    bool bActivated=false;
};
struct FDragonBlazePointLight
{
    TWeakObjectPtr<UPointLightComponent> Component;
    TArray<FVector2D> Keys;
};
struct FDragonSonicWindArc
{
    TWeakObjectPtr<AStaticMeshActor> Actor;
    double OnFrame=0,Diam=1;
};
struct FDragonSonicChipRock
{
    TWeakObjectPtr<AStaticMeshActor> Actor;
    double StartFrame=0,FadeStartFrame=0,BaseScale=1,DiamCm=5;
    TArray<FVector> Points;
    TArray<FVector> Rots;
};
struct FDragonSeraphFeather
{
    TWeakObjectPtr<AStaticMeshActor> Actor;
    FVector GroundPos=FVector::ZeroVector;
    int32 FallFrames=40;
    double StartFrame=0,LandFrame=0,H0=300,BurnFrame=-1,FadeFrames=12;
    double Phase=0,Amp=18,Period=30,Yaw0=0,LengthM=1,WidthM=.4;
};
struct FDragonSeraphArc
{
    TWeakObjectPtr<UNiagaraComponent> Component;
    double StartFrame=0,EndFrame=0;
    TArray<FVector2D> Windows;
    bool bActivated=false;
};
struct FDragonFairyNiagara
{
    TWeakObjectPtr<UNiagaraComponent> Component;
    double StartFrame=0,EndFrame=0,HideAtFrame=0;
    bool bActivated=false;
};
struct FDragonFairyAnimState
{
    TWeakObjectPtr<USkeletalMeshComponent> Mesh;
    bool bPauseBefore=false;
};
struct FDragonGargoyleUnitState
{
    int32 Slot=-1;
    TWeakObjectPtr<AActor> Actor;
    TWeakObjectPtr<USkeletalMeshComponent> Mesh;
    FTransform HomeTransform;
    double InitialAnimPos=0.;
    bool bPauseBefore=false;
    int64 FinalHpAfter=1;
};

struct FDragonRewindAscendRing
{
    int32 Slot=-1;
    TWeakObjectPtr<AStaticMeshActor> Actor;
    TWeakObjectPtr<class UMaterialInstanceDynamic> MID;
};
struct FDragonMapSpellActor
{
    TWeakObjectPtr<AActor> Actor;
    TWeakObjectPtr<USceneComponent> Anchor;
    TWeakObjectPtr<class UMaterialInstanceDynamic> WorldMaterial;
    TArray<TWeakObjectPtr<class UMaterialInstanceDynamic>> RewindMaterials;
    TArray<FDragonNativeSpellMaterial> NativeMaterialBindings;
    FDragonNativeNiagaraParameters NativeNiagaraParameters;
    FTransform NativePose;
    FVector Origin;
    TSharedPtr<FJsonObject> Definition;
    bool bAttached=false,bRecipientAbsent=false,bProceduralBuffDart=false,bHiddenForMiss=false;
    int32 RecipientSlot=-1,BuffWeaponIndex=-1,FissureBranch=-1;
    TArray<DragonRock::FSample> RockSamples;
    bool bRockGroundSkipped=false;
    double QuakeStart=-1,QuakeEnd=-1;
    bool bQuakeActivated=false;
    bool bStormAdapted=false;
    FVector StormA,StormB;
    TWeakObjectPtr<USkeletalMeshComponent> SurfaceMesh;
    TWeakObjectPtr<class UMaterialInstanceDynamic> BuffMaterial;
};
struct FDragonMapSpellUnit
{
    FDragonCastTarget Result;
    TWeakObjectPtr<AActor> Actor;
    FVector Home,Ground;
    FTransform HomeTransform;
    FIntPoint Tile;
    double HitFrame=0,NumberFrame=0,DeathFrame=0;
    mutable double LastNumberDrawFrame=-1;
    mutable FVector4 NumberGlyphBounds=FVector4(0,0,0,0);
    double NumberStaggerZ=0,HeadHeight=170;
    int64 DisplayAmount=0;
    FString SourceLabel;
    int32 Player=-1,DeathPlayer=-1;
    bool bNumberSent=false;
    TArray<DragonRock::FSample> RockBodySamples;
    FDragonPoseHistory PoseHistory;
    FDragonStatusVisual StatusVisual;
    FDragonForbidVisual ForbidVisual;
    FDragonParalysisVisual ParalysisVisual;
    FDragonPoisonVisual PoisonVisual;
    TWeakObjectPtr<class UMaterialInterface> OriginalLightningOverlay;
    FDragonNativeSpellMaterial LightningBody;
    bool bLightningOverlayCaptured=false;
    bool bLightningDecalCaptured=false,bOriginalReceivesDecals=false;
    FName StormContactSocket;
    double StormSourceContactHeight=0;
    FVector StormContact=FVector::ZeroVector,StormBodyOffset=FVector::ZeroVector,StormBurstOffset=FVector::ZeroVector;
    bool bStormBurstCaptured=false;
};
struct FDragonMapSpellLight
{
    TWeakObjectPtr<ULightComponentBase> Component;
    TSharedPtr<FJsonObject> Definition;
    float Original=0;
};

// Consumes committed receipts only. It has no combat/core reference and never
// writes HP, MP, RNG, a target list or a source action. Camera rotation and lens
// are not modified. One native hit sequence is shared by every recipient.
UCLASS()
class UDragonMapSpellVfx : public UActorComponent
{
    GENERATED_BODY()
public:
    bool Initialize(const TSharedPtr<FJsonObject>& Definition,const TArray<FDragonCastTarget>& Results,
        const TMap<int32,AActor*>& Actors,USkeletalMeshComponent* CasterMesh,ACineCameraActor* Camera,FVector Center,FVector Caster,FQuat Basis,FIntPoint CenterCell,
        const TMap<FIntPoint,float>& TileGround,FString& Error,FIntPoint CasterCell=FIntPoint(-1,-1),const TArray<FDragonCastPass>* GroupPasses=nullptr);
    bool ConfigureRockViews(const TArray<TArray<int32>>& Pages,FString& Error);
    int32 RockViewIndex()const{return RockPageIndex;}
    bool RockViewHolding()const{return bRockViewHolding;}
    void SetRockViewReady(bool Ready){bRockViewReady=Ready;}
    bool WarmupReady();
    bool Advance(double Seconds,FString& Error);
    void Draw(FDragonCanvas& Canvas)const;
    bool Finished()const{return bFinished;}
    TSharedRef<FJsonObject> Diagnostics()const;
    virtual void EndPlay(const EEndPlayReason::Type Reason)override;
private:
    int32 Create(const TSharedPtr<FJsonObject>& Definition,FVector Target,const TMap<FIntPoint,float>& TileGround,FString& Error,int32 RecipientSlot=-1,int32 FissureBranch=-1);
    bool PrepareDynamicHealing();
    void UpdateDynamicHealing(double Frame);
    bool PrepareRewind(FString& Error);
    bool PrepareBuff(FString& Error);
    bool PrepareStatus(FString& Error);
    void UpdateStatus(double Frame);
    bool PrepareForbid(FString& Error);
    void UpdateForbid(double Frame);
    bool PreparePoison(FString& Error);
    void UpdatePoison(double Frame);
    bool PrepareParalysis(FString& Error);
    void UpdateParalysis(double Frame);
    void UpdateBuff(double Frame);
    void UpdateRewind(double Frame);
    void RestoreRewind();
    void UpdateArea(double Frame);
    bool PrepareDragonFire(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error);
    void UpdateDragonFire(double Frame);
    bool PrepareLightningInputs(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error);
    bool PrepareLightningBodies(FString& Error);
    void UpdateLightning(double Frame);
    bool PrepareRockInputs(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error);
    bool PrepareRockEffects(FString& Error);
    bool PrepareQuakeEffects(FString& Error);
    bool PrepareFissureInputs(TSharedPtr<FJsonObject> Curves,FString& Error);
    bool PrepareFissureEffects(FString& Error);
    void UpdateQuakeParticles(double Frame);
    void UpdateRock(double Frame);
    FVector RockReaction(const FDragonMapSpellUnit& Unit,double Frame)const;
    double RockGroundZ(const FVector& Local);
    TSharedRef<FJsonObject> RockDiagnostics()const;
    void UpdateStormMap(double Frame);
    void UpdateDivineMap(double Frame);
    FVector DivineMapReaction(const FDragonMapSpellUnit& Unit,double Frame)const;
    FVector StormMapReaction(const FDragonMapSpellUnit& Unit,double Frame)const;
    bool PrepareBlaze(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error);
    void CollectBlazeVolumeFrames(double Frame,TMap<UHeterogeneousVolumeComponent*,float>& Out)const;
    void UpdateBlaze(double Frame);
    void RestoreBlaze();
    TSharedRef<FJsonObject> BlazeDiagnostics()const;
    bool PrepareSonic(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,FIntPoint CasterCell,const TMap<FIntPoint,float>& TileGround,FString& Error);
    void UpdateSonic(double Frame);
    void RestoreSonic();
    TSharedRef<FJsonObject> SonicDiagnostics()const;
    bool PrepareSeraph(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error);
    void UpdateSeraph(double Frame);
    void RestoreSeraph();
    TSharedRef<FJsonObject> SeraphDiagnostics()const;
    bool PrepareFairy(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error);
    void UpdateFairy(double Frame);
    void RestoreFairy();
    TSharedRef<FJsonObject> FairyDiagnostics()const;
    bool PrepareOdin(const TArray<FDragonCastTarget>& Results,const TArray<FDragonCastPass>* GroupPasses,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,FIntPoint CasterCell,const TMap<FIntPoint,float>& TileGround,FString& Error);
    void SetOdinSubpassActive(bool bActive,double InitialLocalFrame=0.);
    void StopOdinSubpass();
    bool AdvanceOdinSubpass(double LocalFrame,bool bJump,FString& Error);
    bool UpdateOdin(double GlobalFrame,FString& Error);
    void RestoreOdin();
    TSharedRef<FJsonObject> OdinDiagnostics()const;
    bool PrepareGargoyle(const TArray<FDragonCastTarget>& Results,const TArray<FDragonCastPass>* GroupPasses,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,FIntPoint CasterCell,const TMap<FIntPoint,float>& TileGround,FString& Error);
    void SetGargoyleSubpassActive(bool bActive,double InitialLocalFrame=0.);
    void StopGargoyleSubpass();
    bool AdvanceGargoyleSubpass(double LocalFrame,double PassEndLocal,bool bJump,FString& Error);
    bool UpdateGargoyle(double GlobalFrame,FString& Error);
    void RestoreGargoyle();
    TSharedRef<FJsonObject> GargoyleDiagnostics()const;
    void RestoreScene();
    void UpdateHeavyVolumeQuality(bool bActive);
    int32 OriginalVolumeDownsample=-1;
    TSharedPtr<FJsonObject> Data;
    UPROPERTY() TArray<TObjectPtr<ULevelSequencePlayer>> Players;
    UPROPERTY() TArray<TObjectPtr<ALevelSequenceActor>> SequenceActors;
    TArray<FDragonMapSpellActor> Effects;
    TArray<FDragonMapSpellUnit> Targets;
    TArray<FDragonMapSpellLight> Lights;
    TWeakObjectPtr<USkeletalMeshComponent> CasterMesh;
    TWeakObjectPtr<ACineCameraActor> Camera;
    FPostProcessSettings OriginalPost;
    UPROPERTY() TObjectPtr<UDragonSpellVfx> VolumeStreaming;
    UPROPERTY() TArray<TObjectPtr<class UMaterialInterface>> Materials;
    TSet<class UMaterialInterface*> RequestedShaders;
    int32 PendingShaders=0,SkeletalBindings=0;
    FDragonHealingMapTimeline Healing;
    FDragonFireMapTimeline DragonFire;
    FDragonNativeSpellClock MaterialClock;
    FQuat DragonRigRotation=FQuat::Identity;
    FTransform DragonCasterTransform;
    bool bDragonFire=false;
    double RockViewDelta(double Seconds);
    TArray<TArray<int32>> RockPages;
    int32 RockPageIndex=0;
    double RockViewHoldFrame=0,RockViewDwell=0;
    bool bRockViewsComplete=false,bRockViewReady=false,bRockViewHolding=false;
    bool bRock=false;
    FDragonRockMapTimeline Rock;
    TMap<FIntPoint,float> RockTileGround;
    TMap<FIntPoint,double> RockGroundCache;
    TMap<int32,FVector> RockBursts;
    TArray<FVector> QuakeOccupied;
    std::vector<DragonFissure::FBranch> FissureBranches;
    TSharedPtr<FJsonObject> RockControls;
    int32 RockGroundHits=0,RockGroundFallbacks=0;
    double RockGroundMin=DBL_MAX,RockGroundMax=-DBL_MAX;
    bool bBlaze=false,bBlazeCasterCaptured=false;
    FDragonBlazeMapTimeline Blaze;
    FTransform BlazeCasterTransform;
    UPROPERTY() TArray<TObjectPtr<AActor>> BlazeActors;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> BlazeDustMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> BlazeChipMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> BlazeShockMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> BlazeBladeMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> BlazeCrackScorchMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> BlazeCrackHotMID;
    TWeakObjectPtr<AStaticMeshActor> BlazeBladeActor,BlazeShockActor;
    TArray<FDragonBlazeSceneLight> BlazeSceneLights;
    TArray<FDragonBlazeBodyDecal> BlazeBodyDecals;
    TArray<FDragonBlazePad> BlazePads;
    TArray<FDragonBlazeQuad> BlazeQuads;
    TArray<FDragonBlazeStreak> BlazeStreaks;
    TArray<FDragonBlazeChipRock> BlazeChipRocks;
    TArray<FDragonBlazeSwirlRock> BlazeSwirlRocks;
    TArray<FDragonBlazePillar> BlazePillars;
    TArray<FDragonBlazeVolume> BlazeVolumes;
    TArray<FDragonBlazeNiagara> BlazeNiagaras;
    TArray<FDragonBlazePointLight> BlazePointLights;
    bool bSonic=false,bSonicCasterCaptured=false;
    FDragonSonicMapTimeline Sonic;
    FTransform SonicCasterTransform;
    FVector SonicHandPoint=FVector::ZeroVector;
    FRotator SonicBoomRot=FRotator::ZeroRotator,SonicWaveRot=FRotator::ZeroRotator;
    double SonicWaveScaleBase=1;
    UPROPERTY() TArray<TObjectPtr<AActor>> SonicActors;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> SonicRingMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> SonicShockMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> SonicBoomMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> SonicWaveMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> SonicFurrowSoilMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> SonicFurrowHotMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> SonicDustMID;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> SonicChipMID;
    UPROPERTY() TArray<TObjectPtr<class UMaterialInstanceDynamic>> SonicArcMIDs;
    UPROPERTY() TArray<TObjectPtr<class UMaterialInstanceDynamic>> SonicExtraWaveMIDs;
    UPROPERTY() TArray<TObjectPtr<class UMaterialInstanceDynamic>> SonicExtraBoomMIDs;
    TWeakObjectPtr<AStaticMeshActor> SonicRingActor,SonicShockActor,SonicBoomActor,SonicWaveActor;
    TArray<TWeakObjectPtr<AStaticMeshActor>> SonicExtraWaveActors,SonicExtraBoomActors;
    TWeakObjectPtr<UPointLightComponent> SonicWaveLight;
    TArray<FDragonBlazeSceneLight> SonicSceneLights;
    TArray<FDragonBlazeBodyDecal> SonicBodyDecals;
    TArray<FDragonBlazePad> SonicPads;
    TArray<FDragonSonicWindArc> SonicArcs;
    TArray<FDragonBlazeQuad> SonicQuads;
    TArray<FDragonBlazeStreak> SonicStreaks;
    TArray<FDragonSonicChipRock> SonicChipRocks;
    TArray<FDragonBlazeNiagara> SonicNiagaras;
    TArray<FDragonBlazePointLight> SonicPointLights;
    bool bSeraph=false,bSeraphCasterCaptured=false;
    FDragonSeraphMapTimeline Seraph;
    FTransform SeraphCasterTransform;
    FVector SeraphCircleCenter=FVector::ZeroVector,SeraphSwayRight=FVector(1.,0.,0.);
    UPROPERTY() TArray<TObjectPtr<AActor>> SeraphActors;
    TWeakObjectPtr<AStaticMeshActor> SeraphCircleMain,SeraphCircleRing,SeraphHoopA,SeraphHoopB;
    TArray<FDragonBlazeSceneLight> SeraphSceneLights;
    TArray<FDragonBlazeBodyDecal> SeraphBodyDecals;
    TArray<FDragonBlazePad> SeraphPads;
    TArray<FDragonSeraphFeather> SeraphFeathers;
    TArray<FDragonBlazeQuad> SeraphQuads;
    TArray<FDragonBlazeNiagara> SeraphNiagaras;
    TArray<FDragonSeraphArc> SeraphArcs;
    bool bFairy=false,bFairyCasterCaptured=false;
    FDragonFairyMapTimeline Fairy;
    FTransform FairyCasterTransform;
    UPROPERTY() TArray<TObjectPtr<AActor>> FairyActors;
    TWeakObjectPtr<ANiagaraActor> FairyWingsActor;
    TArray<FDragonBlazeSceneLight> FairySceneLights;
    TArray<FDragonBlazeBodyDecal> FairyBodyDecals;
    TArray<FDragonBlazePad> FairyPads;
    TArray<FDragonBlazeQuad> FairyQuads;
    TArray<FDragonFairyNiagara> FairyNiagaras;
    TArray<FDragonFairyAnimState> FairyAnimStates;
    bool bOdin=false,bOdinSubpass=false,bOdinCasterCaptured=false;
    int32 ActiveOdinPass=-1;
    FDragonOdinMapTimeline Odin;
    FTransform OdinCasterTransform;
    UPROPERTY() TArray<TObjectPtr<AActor>> OdinActors;
    UPROPERTY() TArray<TObjectPtr<UDragonMapSpellVfx>> OdinPasses;
    TArray<FDragonBlazeBodyDecal> OdinBodyDecals;
    TArray<FDragonBlazePad> OdinPads;
    bool bGargoyle=false,bGargoyleSubpass=false,bGargoyleFinalPass=false,bGargoyleCasterCaptured=false;
    int32 ActiveGargoylePass=-1;
    FDragonGargoyleMapTimeline Gargoyle;
    FTransform GargoyleCasterTransform;
    UPROPERTY() TArray<TObjectPtr<AActor>> GargoyleActors;
    UPROPERTY() TArray<TObjectPtr<UDragonMapSpellVfx>> GargoylePasses;
    TArray<FDragonBlazeBodyDecal> GargoyleBodyDecals;
    TArray<FDragonBlazePad> GargoylePads;
    TArray<FDragonGargoyleUnitState> GargoyleUnitStates;
    bool bLightning=false;
    double LightningMissDistance=45.;
    FVector2D LightningStrikeFrames=FVector2D(28,42);
    TSet<int32> LightningMisses;
    UPROPERTY() TArray<TObjectPtr<class UMaterialInterface>> LightningOriginalOverlays;
    FDragonRewindMapTimeline Rewind;
    FDragonBuffMapTimeline Buff;
    bool bBuff=false,bStatus=false,bForbid=false,bParalysis=false,bPoison=false,bTurnPoison=false;
    FDragonForbidMapTimeline Forbid;
    FDragonStatusMapTimeline Status;
    TMap<int32,TWeakObjectPtr<USkeletalMeshComponent>> RecipientMeshes;
    UPROPERTY() TArray<TObjectPtr<AActor>> BuffExtraActors;
    UPROPERTY() TArray<TObjectPtr<AActor>> RewindExtraActors;
    TWeakObjectPtr<AStaticMeshActor> RewindGodRayActor;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> RewindGodRayMID;
    TWeakObjectPtr<UPointLightComponent> RewindClockLight,RewindGroundLight;
    TArray<FDragonBlazeSceneLight> RewindSceneLights;
    TArray<FDragonRewindAscendRing> RewindAscendRings;
    UPROPERTY() TObjectPtr<class UAnimSequence> RewindCastAnimation;
    UPROPERTY() TObjectPtr<class UAnimationAsset> RewindIdleAnimation;
    UPROPERTY() TArray<TObjectPtr<class UMaterialInterface>> RewindOriginalMaterials;
    TArray<float> RewindOriginalPrimitiveData;
    FTransform RewindCasterTransform;
    double RewindIdleSeconds=0;
    bool bRewind=false,bRewindPrepared=false,bRewindOriginalPause=false;
    bool bDynamicHealing=false;
    double DurationFrames=0;
    bool bAuthoredProfile=false,bSupport=false,bTileRecipients=false,bRestored=false,bReady=false;
    TMap<FIntPoint,FVector> RecipientLocations;
    TMap<FIntPoint,int32> RecipientSlots;
    FVector ProjectileStart,ProjectileEnd,SourceStart,SourceEnd;
    FQuat ProjectileRotation;
    FVector Center,Caster;
    FQuat Basis;
    double Time=0;
    bool bStarted=false,bFinished=false;
};
